# 0011 — C++ file-system seam, atomic writes and fallback reads

* Status: proposed
* Date: 2026-12-11
* Owners: coordinator (proposal), `cpp-porter` (implementation review)
* Affects: `CPP/include/binjson2/files/`, `CPP/src/files/`, `PORT-011`
* Answers: `Q-005` (file-system seam)
* Depends on: [ADR 0005](0005-cpp-error-model.md), [ADR 0006](0006-cpp-api-and-ownership.md),
  [ADR 0010](0010-typed-conversion.md)
* Reference: [`CSharp/BinJson2/Runtime/Files/BJFile.cs`](../../CSharp/BinJson2/Runtime/Files/BJFile.cs),
  [`IBJFileSystem.cs`](../../CSharp/BinJson2/Runtime/Files/IBJFileSystem.cs),
  [`BJFileTypes.cs`](../../CSharp/BinJson2/Runtime/Files/BJFileTypes.cs),
  `CSharp/BinJson2.Tests/FileTests.cs`

## Context

`BJFile` adds durable storage around the container: detect, read, read-with-fallback and
atomic write with two backup generations. Its contract is not just "read bytes":

* A write goes to `x.tmp`, is optionally flushed and verified, and only then replaces `x`.
  The old `x` rotates to `x.bak1`, and the old `x.bak1` to `x.bak2`. At every interruption
  point at least one good copy remains among `x`, `x.bak1`, `x.bak2` and `x.tmp`.
* `ReadWithFallback` tries `x`, `x.bak1`, `x.bak2`, `x.tmp` in that order, records why each
  earlier copy failed, and returns the first good document.
* The header is checked before the whole file is loaded, so a damaged or foreign file cannot
  cause a large allocation.
* Tests replace the file system with an in-memory one that can fail at any step; that is how
  the interruption matrix is proved.

C# expresses I/O failures with exceptions (`IOException`, `FileNotFoundException`, ...) and
format failures with `BJFormatException`. ADR 0005 forbids an exception channel at the C++
boundary, and `ErrorCode` mirrors the C# format codes exactly, so I/O needs its own value type.
`Q-005` asks what the seam should be.

## Decision

### 1. An injectable `FileSystem` interface, no global state

`files/file_system.hpp` defines an abstract `FileSystem` with the operations the atomic write
and fallback read need:

```cpp
class FileSystem {
public:
    virtual ~FileSystem() = default;
    virtual bool exists(const std::filesystem::path&) const = 0;
    virtual FileResult<UInt64> size(const std::filesystem::path&) const = 0;
    // Exactly destination.size() bytes at offset; a short read is an error.
    virtual FileStatus readAt(const std::filesystem::path&, UInt64 offset,
                              std::span<Byte> destination) const = 0;
    virtual FileStatus writeAll(const std::filesystem::path&, Bytes data) = 0;
    virtual FileStatus flushToDisk(const std::filesystem::path&) = 0;
    virtual FileStatus replace(const std::filesystem::path& source,
                               const std::filesystem::path& destination,
                               const std::filesystem::path* backup) = 0;
    virtual FileStatus move(const std::filesystem::path&, const std::filesystem::path&) = 0;
    virtual FileStatus remove(const std::filesystem::path&) = 0;
    virtual FileStatus copy(const std::filesystem::path&, const std::filesystem::path&,
                            bool overwrite) = 0;
};
```

* The physical implementation is `PhysicalFileSystem`. The public entry points take an
  optional `const FileSystem*` (default: a process-wide immutable physical instance) instead
  of a mutable global like the C# internal `BJFile.FileSystem`. Tests pass a
  `MemoryFileSystem` explicitly; there is no test hook that changes global state.
* Paths are `std::filesystem::path`. Public helpers `tempPath`, `backup1Path` and `backup2Path`
  append the same `.tmp`/`.bak1`/`.bak2` suffixes as C#.
* `readAt` (not a stream) lets the read path fetch the header, check it, and only then size the
  allocation. A stream abstraction would add virtual `read`/`seek`/`length` calls for no
  behavioural gain.

### 2. I/O errors are values, separate from format errors

```cpp
struct FileError {
    enum class Kind : UInt8 { NotFound, AccessDenied, Io, TooLarge, VerifyFailed, Unsupported, Other };
    Kind kind = Kind::Other;
    Int64 nativeCode = 0;      // errno / GetLastError where available
    String message{};
};

template <class T> using FileResult = std::expected<T, FileError>;
using FileStatus = std::expected<void, FileError>;
```

`ErrorCode` is not extended: it mirrors `BJErrorCode` and is asserted by the format vectors.
A read that can fail with either a data error or an I/O error returns
`std::expected<Document, std::variant<Error, FileError>>`, so callers can branch on the
category without parsing messages. `ReadWithFallback` never returns that variant: it always
produces a `FileReadResult` whose attempts record a data code or an I/O message, exactly like
`BJFileReadResult`.

### 3. The atomic write algorithm is the reference algorithm

`writeAtomic(path, data, policy, fs)`:

1. `writeAll(tmp)` where `tmp = path + ".tmp"`.
2. If `policy.flushToDisk`, `flushToDisk(tmp)`.
3. If `policy.verifyAfterWrite`, read `tmp` back in bounded chunks and compare with `data`;
   a mismatch removes `tmp` and returns `FileError{VerifyFailed}` without touching `path`.
4. Commit:
   * if `path` does not exist, `move(tmp, path)`;
   * otherwise, when two generations are requested and `bak1` exists, remove `bak2` and move
     `bak1` to `bak2`;
   * `replace(tmp, path, bak1)` when a backup is requested, else `replace(tmp, path, nullptr)`.
5. If `replace` reports `Unsupported` (a file system without an atomic replace), use the
   reference `ReplaceWithMoves` fallback: if `tmp` is gone and `path` exists the replace
   already happened; otherwise remove the backup, move `path` to the backup (or remove `path`),
   then move `tmp` to `path`.

Every step reports `FileStatus`; the caller sees the first failing step. A failure never
deletes the last good copy: the fallback read accepts `path`, `bak1`, `bak2` or `tmp`.

`BackupPolicy` is `{ generations: 0..2, verifyAfterWrite: true, flushToDisk: true }` with a
`fast()` preset (0/false/false). An out-of-range generation count is a caller error
(`BINJSON2_ASSERT`), mirroring the C# `ArgumentOutOfRangeException`.

The physical `replace` uses the platform's atomic replace where it exists (Windows
`ReplaceFileW`, POSIX `rename`) and reports `Unsupported` so the portable two-move fallback
runs otherwise. `flushToDisk` is the only platform-specific detail (`_commit`/`fsync`); it
lives in `src/files/physical_file_system.cpp` behind a small internal helper. No third-party
dependency.

### 4. Reads check the header before allocating

`read(path, limits, key, expectedKind, validateValues, types, fs)`:

1. `size(path)`; a value that cannot fit `limits.maxDecodedBytes`/`Size` is
   `FileError{TooLarge}` before any large allocation.
2. `readAt` the header bytes and `container::checkHeader` them (the existing function and its
   exact error codes/limits/offsets).
3. Allocate the full file only after the header passed, `readAt` the remainder, and call the
   existing `decodeContainer`/`Document` path.

`detect(path)` reads at most four bytes and returns the `FormatKind`; a missing file is
`FileError{NotFound}`. `readAny(path, limits, fs)` is the "v2 or legacy" convenience; the
legacy branch arrives with `PORT-014`, so `PORT-011` may implement the v2 branch and return a
documented `LegacyFormat`/`Unsupported` result for a v1 file until then.

### 5. Fallback and attempts

`FileReadResult` is a move-only value (no `Dispose` needed; `Document` owns its bytes):

```cpp
struct FileAttempt {
    FileSource source;              // Main, Backup1, Backup2, Temp
    std::filesystem::path path;
    bool exists = false;
    std::optional<ErrorCode> dataCode; // a format failure, if any
    String message;                  // I/O reason or empty
    bool succeeded() const noexcept;
};

class FileReadResult {
public:
    [[nodiscard]] bool found() const noexcept;
    [[nodiscard]] bool usedFallback() const noexcept;
    [[nodiscard]] bool noneExists() const noexcept;
    [[nodiscard]] std::optional<Document>& document() noexcept; // or Result-like access
    [[nodiscard]] FileSource source() const noexcept;
    [[nodiscard]] std::span<const FileAttempt> attempts() const noexcept;
};
```

The order, the "file not found" attempt, the data-code recording and the `None` source match
C#. `Document` is returned only on success.

### 6. No asynchronous API in the port

C++ has no standard asynchronous file I/O. `PORT-011` provides the synchronous functions;
callers that need the C# `ReadAsync`/`WriteAtomicAsync` shape can run them on their own thread
pool. This is a documented API-shape difference (ADR 0004), not a behaviour change: the byte
and fallback contracts are identical. A future `std::execution` adapter can wrap the same
`FileSystem` interface without changing it.

### 7. Test memory file system

`tests/support/memory_file_system.*` implements `FileSystem` over an ordered map of paths and
supports failing the Nth call of any operation and simulating "replace unsupported". This
drives the C# `FileTests` interruption matrix: every interruption point must leave a readable
copy among the four names, with the expected `FileSource` and attempt reasons.

## Consequences

* The file layer is testable without touching the disk and without global mutable state.
* Data errors keep their exact `Error` (code, limit, offset, path); I/O errors are a separate
  value with a native code and a message. No new `ErrorCode`.
* The portable two-move commit is not atomic at every instant, but the invariant "a good copy
  survives" holds, which is what `ReadWithFallback` guarantees. A platform atomic replace is
  used when available.
* The physical backend needs a few lines of platform code for `fsync`; this is the only
  platform-specific part of the port and belongs to the file backend, not the format.
* One file must have one writer at a time, exactly like C#; the library does not lock.
* `ReadAny`'s legacy branch waits for `PORT-014`.

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| Direct `std::filesystem` calls in `BJFile` with no interface | Tests could not inject failures; the interruption matrix and "verify catches bad writes" are the core of the C# file tests. |
| A global `setFileSystem` test hook like C# | Hidden mutable state, not thread-safe, and unnecessary in C++ where a parameter is free. |
| A stream abstraction (`open`/`read`/`seek`/`close`) | More virtual calls and lifetime rules; `size` + `readAt` covers header-first loading and verification with less surface. |
| I/O errors as `ErrorCode::Io` | Extends the format enum the vectors and C# mirror; mixes recoverable disk state with data validation. |
| Exceptions for I/O | ADR 0005 forbids it at the boundary and would make the C++ API unusable in `noexcept` callers. |
| Asynchronous public API | No standard portable async file I/O; a thread-pool adapter is straightforward and keeps the seam small. |

## Verification

Planned for `PORT-011` (not yet implemented):

* `binjson2.files` with `MemoryFileSystem`: the C# `FileTests` equivalents.
* Interruption matrix: every step of `writeAtomic` failed in turn, with 0/1/2 generations and
  replace supported/unsupported, must leave `ReadWithFallback` able to return a good document.
* Header-first: a huge declared length is rejected before the body is allocated.
* A real temporary-directory smoke test of the physical backend.
* C#/C++ differential: the same memory-script and bytes produce the same `FileSource`,
  attempts, data codes and documents.

## Review note

Proposed by the coordinator on 2026-12-11 to unblock `PORT-011`. `cpp-porter` should confirm or
adjust the exact signatures during implementation; `Q-005` is resolved only when the ADR is
accepted after that review.

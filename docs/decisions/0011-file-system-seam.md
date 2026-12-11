# 0011 — C++ file-system seam, atomic writes and fallback reads

* Status: accepted
* Date: 2026-12-11
* Approved: 2026-12-11 (coordinator), after the `cpp-porter` implementation review and the
  boundary-exception follow-up fix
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
and fallback read need. **Review adjustment:** every operation is `const`, because the object
is a handle to storage that is logically mutable (the same design as
`std::pmr::memory_resource::do_allocate`). That is what lets the entry points take a
`const FileSystem*` and lets the process-wide physical instance be a `const` object that no
caller can replace:

```cpp
class FileSystem {
public:
    FileSystem(const FileSystem&) = delete;
    FileSystem& operator=(const FileSystem&) = delete;
    virtual ~FileSystem() = default;

    [[nodiscard]] virtual bool exists(const std::filesystem::path&) const = 0;
    [[nodiscard]] virtual FileResult<UInt64> size(const std::filesystem::path&) const = 0;
    // Exactly destination.size() bytes at offset; a short read is an error.
    [[nodiscard]] virtual FileStatus readAt(const std::filesystem::path&, UInt64 offset,
                                            MutableBytes destination) const = 0;
    virtual FileStatus writeAll(const std::filesystem::path&, Bytes data) const = 0;
    virtual FileStatus flushToDisk(const std::filesystem::path&) const = 0;
    virtual FileStatus replace(const std::filesystem::path& source,
                               const std::filesystem::path& destination,
                               const std::filesystem::path* backup) const = 0;
    virtual FileStatus move(const std::filesystem::path&, const std::filesystem::path&) const = 0;
    virtual FileStatus remove(const std::filesystem::path&) const = 0;
    virtual FileStatus copy(const std::filesystem::path&, const std::filesystem::path&,
                            bool overwrite) const = 0;
};
```

* The physical implementation is `PhysicalFileSystem`; `physicalFileSystem()` returns the
  process-wide instance as a `const FileSystem&`. The public entry points take an optional
  `const FileSystem*` (default: that instance) instead of a mutable global like the C#
  internal `BJFile.FileSystem`. Tests pass a `MemoryFileSystem` explicitly; there is no test
  hook that changes global state. A test double overrides the operations as `const` too;
  `MemoryFileSystem` keeps its storage and counters `mutable`, which is the honest
  representation of a handle to mutable storage and is confined to `tests/support/`.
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
`FileReadExpected<T> = std::expected<T, std::variant<Error, FileError>>`, so callers can
branch on the category with `std::get_if` without parsing messages. `read` returns
`FileReadOutcome = FileReadExpected<FileDocument>` and `readAny` returns
`FileValueOutcome = FileReadExpected<Value>`; both aliases live in `files/file.hpp`.
`ReadWithFallback` never returns that variant: it always produces a `FileReadResult` whose
attempts record a data code or an I/O message, exactly like `BJFileReadResult`. For a data
error the recorded message is `Error::to_string()`, which has the same shape as the C#
`BJFormatException.Message`; for a missing copy it is the reference's `"File not found."`.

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
5. If `replace` fails the way the C# `catch` filter does — `Unsupported` (no atomic replace
   here), `Io` or `AccessDenied` (a locked or unavailable destination) — use the reference
   `ReplaceWithMoves` fallback: if `tmp` is gone and `path` exists the replace already
   happened; otherwise remove the backup, move `path` to the backup (or remove `path`), then
   move `tmp` to `path`. Every other failure kind is reported as it is.

**Review adjustment:** the filter is the C# catch filter `{PlatformNotSupportedException,
IOException, UnauthorizedAccessException}` mapped to `{Unsupported, Io, AccessDenied}`, not
only `Unsupported`. It matters for behaviour: the C# reference does fall back when
`File.Replace` fails with an I/O error. A cut injected by a test file system is
`FileError::Kind::Other` precisely so it is *not* in the filter: in C# a simulated crash does
not match the `catch` filter either, so the process stops inside `Replace` instead of
continuing into the two-move path. That is how the interruption matrix keeps the reference's
step semantics.

Every step reports `FileStatus`; the caller sees the first failing step. A failure never
deletes the last good copy: the fallback read accepts `path`, `bak1`, `bak2` or `tmp`.
Verification compares in 64 KiB chunks (the C# buffer size), and a mismatch reports
`VerifyFailed` only after the removal of `tmp` succeeded: if the removal itself fails, that
failure is reported instead, exactly where C# would throw from `Delete`.

`BackupPolicy` is `{ generations: 0..2, verifyAfterWrite: true, flushToDisk: true }` with
`Default` and `Fast` (0/false/false) instances, like the `ReadLimits` presets. An
out-of-range generation count is a caller error (`BINJSON2_ASSERT`), mirroring the C#
`ArgumentOutOfRangeException`; `BackupPolicy::isValidGenerations` lets a caller validate
untrusted configuration without tripping the assert.

The physical `replace` uses the platform's atomic replace where it exists: Windows
`ReplaceFileW` with the backup path; on POSIX, `rename` after copying the old destination to
the backup, so the main file is never missing (the pair is not atomic, which the fallback read
covers). A file system with no such operation reports `Unsupported`, which runs the portable
two-move fallback. `flushToDisk` is the other platform-specific detail (`_commit`/`fsync`);
both live in `src/files/physical_file_system.cpp` behind small internal helpers. No
third-party dependency.

### 4. Reads check the header before allocating

`read(path, limits, key, expectedKind, validateValues, types, fs)`:

1. `size(path)`; a size larger than `Size` can address is `FileError{TooLarge}` (a
   compile-time-disabled check on a 64-bit build).
2. `readAt` at most the first 32 bytes and check them with `checkFileHeader`, the extracted
   C# `BJContainer.CheckHeader(head, fileLength, limits, expectedKind)`; it is shared with
   `container.cpp` as one implementation (private `src/container/header_check.hpp`) and keeps
   its exact error codes, offsets and messages. The declared lengths are checked against the
   read limits *and* against the actual file length there.
3. Allocate the full file only after the header passed, `readAt` the remainder, and call the
   existing `decodeContainer`/`Document` path.

**Review note on "reject over `limits.maxDecodedBytes` before allocation":** there is
deliberately no separate `size > maxDecodedBytes` rejection, because it would change the
observable result. A file larger than the limit either declares that length in its header
(rejected by step 2 with `LimitExceeded`) or does not (rejected by step 2 with
`LengthMismatch`/`BadMagic`). Adding an early size check would turn a C# `BadMagic` on a huge
foreign file into `FileError{TooLarge}`, i.e. a different accept/reject result for the same
bytes. The safety goal is met by the header-first order and is asserted by a test that counts
`readAt` calls: a rejected file costs exactly one 32-byte read.

`detect(path)` reads at most four bytes and returns the `FormatKind`
(`core/format_kind.hpp`: `Unknown`, `LegacyV1`, `Container`); the rule itself is
`container::detectFormat` (the C# `BJContainer.Detect`), so the legacy first-byte test lives
with the container, not in the file layer. A missing file is `FileError{NotFound}`.

`readAny(path, limits, fs)` is the "v2 or legacy" convenience. A container is decoded with
`validateValues = false` and returns `readRoot()`. The legacy import arrives with `PORT-014`;
until then a v1 file is still checked against the size limits (the C# `LimitExceeded` case)
and then returns `FileError{Unsupported}` naming `PORT-014`, and anything else is the
reference's `BadMagic`. A sectioned container has no single root, which is the C#
`InvalidOperationException`: a documented precondition, asserted in debug builds.

### 5. Fallback and attempts

`FileReadResult` is a move-only value (no `Dispose` needed; the `FileDocument` owns the
bytes its `Document` views):

```cpp
struct FileAttempt {
    FileSource source = FileSource::None;  // None, Main, Backup1, Backup2, Temp
    std::filesystem::path path{};
    bool exists = false;
    std::optional<ErrorCode> dataCode{};   // a format failure, if any
    String message{};                      // I/O reason, "File not found.", or empty
    [[nodiscard]] bool succeeded() const noexcept;  // exists && message.empty()
    [[nodiscard]] String to_string() const;         // the C# ToString shape
};

class FileReadResult {
public:
    [[nodiscard]] bool found() const noexcept;
    [[nodiscard]] bool usedFallback() const noexcept;
    [[nodiscard]] bool noneExists() const noexcept;
    [[nodiscard]] const FileDocument* document() const noexcept;  // nullptr when nothing read
    [[nodiscard]] FileSource source() const noexcept;
    [[nodiscard]] std::span<const FileAttempt> attempts() const noexcept;
};
```

**Review adjustment:** the result holds `std::optional<FileDocument>`, not
`std::optional<Document>`. A `Document` with a verbatim body *views* the caller's bytes
(`container/document.hpp`), while the C# `BJDocument` owns its pooled array. The file layer
therefore returns `FileDocument { ByteVector file; Document document; }`, a move-only pair
whose buffer owns the bytes the Document views. Moving a `std::vector` transfers its
allocation, so the view stays valid; `fileBytes()` is empty when the body is decompressed and
the Document owns its own bytes.

The order, the "file not found" attempt, the data-code recording and the `None` source match
C#. `document()` is non-null only on success.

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

**Review adjustment:** there is no exception type like the C# `SimulatedCrash`; a cut is the
`Kind::Other` result of the operation at that step (see §3). Reads consume no steps, matching
the C# double, and `writeAll` stores the file in two halves with a step between them, so a cut
leaves a torn file the way the C# `WriteStream` does. `steps()`, `flushes()`, `readCalls()`,
`setReplaceUnsupported()` and `setCorruptWrites()` are the controls the tests use.

### 8. Path text and what counts as a file

Two rules keep the layer total: every public operation reports its outcome as a value, so no
operation may run a conversion that can throw.

* **Path text is UTF-8 and cannot fail.** Every message and `FileAttempt::to_string` renders a
  path with `detail::pathText(path)` (private `src/files/path_text.hpp`). It does not use
  `path::string()`: on Windows that converts to the active code page and throws
  `std::filesystem::filesystem_error` for a character the code page cannot represent (measured
  on MSVC 14.52 with a path containing U+1F44B), which would turn an I/O failure into an
  exception at the boundary. It does not use `path::u8string()` either: MSVC throws
  `filesystem_error` for an unpaired surrogate (measured on the same toolchain), so that is not
  a total function. `pathText` decodes UTF-16 to UTF-8 by hand on Windows (an unpaired
  surrogate becomes U+FFFD) and returns the native bytes elsewhere. ASCII paths produce exactly
  the bytes `path::string()` produced, so messages stay byte-identical for the paths the C#/C++
  differential compares.
* **"Exists" means "is a regular file".** `PhysicalFileSystem::exists` follows the C#
  `File.Exists` contract: `std::filesystem::is_regular_file` (symlinks followed), so a
  directory, a special file or any error is false. `readWithFallback` therefore reports a
  directory as a missing copy (`exists=false`, "File not found.") and `noneExists=true`, like
  the reference. `size` checks the type with `std::filesystem::status` before asking for the
  length, because MSVC reports `file_size` of a directory as 0 with no error; a directory (or
  any other non-regular file) is `FileError{AccessDenied}`, the C# `UnauthorizedAccessException`
  family, so `read` and `detect` on a directory report `AccessDenied` instead of reading it as
  an empty file or reporting `Io`. `remove` follows the same rule (`File.Delete` on a directory
  is `AccessDenied`; it is never removed), while a missing file is a no-op. The `std::errc`
  mapping is
  `no_such_file_or_directory` → `NotFound`; `permission_denied`, `operation_not_permitted`,
  `is_a_directory` and `not_a_directory` → `AccessDenied`; everything else → `Io`. Data errors
  versus I/O errors keep the split of §2.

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
* `ReadAny`'s legacy branch waits for `PORT-014`; until then a v1 file reports
  `FileError{Unsupported}` after the size limits.
* A file read owns its bytes in `FileDocument` instead of a pooled array; the memory cost is
  one copy of the file, the same as the reference's rented buffer.
* A path no code page can represent is a normal path: it can be written, read and reported in a
  message, and a directory is reported as a missing copy, not as a readable file.

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| Direct `std::filesystem` calls in `BJFile` with no interface | Tests could not inject failures; the interruption matrix and "verify catches bad writes" are the core of the C# file tests. |
| A global `setFileSystem` test hook like C# | Hidden mutable state, not thread-safe, and unnecessary in C++ where a parameter is free. |
| A stream abstraction (`open`/`read`/`seek`/`close`) | More virtual calls and lifetime rules; `size` + `readAt` covers header-first loading and verification with less surface. |
| I/O errors as `ErrorCode::Io` | Extends the format enum the vectors and C# mirror; mixes recoverable disk state with data validation. |
| Exceptions for I/O | ADR 0005 forbids it at the boundary and would make the C++ API unusable in `noexcept` callers. |
| Asynchronous public API | No standard portable async file I/O; a thread-pool adapter is straightforward and keeps the seam small. |
| An early `size > maxDecodedBytes` rejection | It would report `FileError{TooLarge}` where the reference reports the data error of the header check (`BadMagic`, `LengthMismatch`, `LimitExceeded`). Header-first loading already bounds the allocation with the reference's own errors. |
| Non-const `FileSystem` operations | The seam is a handle to mutable storage; `const` operations (like `std::pmr::memory_resource`) keep the entry points `const FileSystem*` and the physical instance immutable. |
| `std::optional<Document>` in the read result | A verbatim `Document` views the file bytes, so the result must own them: `FileDocument` owns the buffer and the document together. |
| `path::string()` or `path::u8string()` in messages | Both throw `filesystem_error` on MSVC (active code page and unpaired surrogate respectively), which would put an exception back in the I/O channel. A hand-written `pathText` cannot fail. |
| `std::filesystem::exists` as `FileSystem::exists` | It is true for a directory, so the fallback would present a directory as a copy and `read` would report `Io`/`Unknown` for it. `File.Exists` semantics (regular file only) match the reference. |

## Verification

Implemented as `PORT-011` (`cpp-porter`, 2026-12-11), with the boundary-exception follow-up
(`pathText`, the regular-file rule and the completed interruption matrix):

* `binjson2.files`, one CTest target with 27 registered tests, all passing:
  `writesRotateTwoBackups`, `generationsAndFastPolicy`, `replaceFallbackWithTwoMoves`,
  `verificationCatchesBadWrites`, `fallbackReportsEveryAttempt`, `kindAndKeyApplyToFallback`,
  six `everyInterruptionLeavesAGoodCopy_*` runs, `twoMoveCommitSurvivesACutAfterRemovingTheMainFile`,
  `readAnyOpensBothFormats`, `hugeDeclaredLengthIsRejectedBeforeLoading`,
  `detectReportsV2AndForeign`, `detectMissingFileIsNotFound`, `readTruncatedFileIsTruncated`,
  `readRejectsBadHeader`, `readRejectsBadMac`, `readSectionedDocument`,
  `readRecoversFromTempFile`, `readRecoversFromBackup1`, `readRecoversFromBackup2`,
  `nonAcpPathsRenderWithoutThrowing`, `directoryIsNotARegularFile` and
  `physicalFileSystemSmoke`.
* Interruption matrix, the full cross-product of replace {supported, unsupported} × generations
  {2, 1, 0}: every step of `writeAtomic` cut in turn leaves `readWithFallback` able to return a
  good document (the old version or the new one, never a wrong one), and the next save
  succeeds. The `generations = 0` no-replace branch, where the commit removes the main file and
  then moves `.tmp` into place, has its own regression test: for every cut that leaves no main
  file, `.tmp` must hold the new version, be the copy the fallback returns (`FileSource::Temp`)
  and be repaired by the next save.
* Header-first: a file longer than its header declares is rejected after exactly one 32-byte
  read (asserted by counting `readAt` calls); a declared body over the limit is
  `LimitExceeded/DecodedBytes`.
* Path text: `pathText` returns the expected UTF-8 bytes, substitutes U+FFFD for an unpaired
  surrogate without throwing, and every message path is exercised with a name containing
  U+1F44B, CJK and an accented character: a missing name is `NotFound`, a v1 file with that
  name is `Unsupported`, and a normal write/read/fallback cycle on the real disk works.
* Directory: `exists` is false, `size`/`read`/`detect` are `AccessDenied`, and
  `readWithFallback` reports four missing attempts (`"File not found."`) with
  `noneExists = true`.
* A real temporary-directory smoke test of `PhysicalFileSystem` (write/read/fallback/rotate,
  copy/move/remove/replace/flush, clean-up), plus direct `readAt` short-read and `size` checks.
* C#/C++ differential on real temp files (42 observations, 0 differences), with both the GCC
  and the MSVC C++ halves: the same encoded bytes and on-disk `main`/`bak1`/`bak2`/`tmp`, the
  two- and one-generation and fast policies, fallback from `.bak1`/`.bak2`/`.tmp`/nothing, a
  damaged main file, the header-first `LengthMismatch@16` / `LimitExceeded@20` results, the
  non-ASCII name outcomes and the directory behaviour (`file-exists=0`, `read`/`detect`
  `AccessDenied`, four missing attempts), comparing `FileSource`, the full attempt list (source,
  exists, code, message) and the document version. The C# half uses the public `BJFile` on the
  same files (its internal file system is not public).
* Builds: GCC 15.2 and MSVC 14.52, Debug and Release, 22/22 CTest and 0 warnings; MSVC ASan
  Debug 22/22; GCC `-fno-rtti` 22/22; C# suite 556 passed, 2 skipped, 0 failed.

```powershell
cmake -S CPP -B CPP/build/port011-gcc-debug -G Ninja -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Debug
cmake --build CPP/build/port011-gcc-debug
ctest --test-dir CPP/build/port011-gcc-debug --output-on-failure
# 22/22 CTest targets passed (binjson2.files: 27 tests)
```

## Review note

Proposed by the coordinator on 2026-12-11 to unblock `PORT-011`. `cpp-porter` reviewed it
during the implementation on 2026-12-11 and confirmed the seam, the error split, the atomic
write order and the fallback contract. The adjustments recorded above are: `const` operations
(so the entry points take `const FileSystem*`), `FileDocument` instead of
`std::optional<Document>`, the `FileReadExpected` aliases, the C# catch filter for the
two-move fallback, no separate size-vs-limit rejection, `FormatKind`/`detectFormat` living in
`core/`/`container/`, `BackupPolicy::Default`/`Fast` as presets, and cuts modelled as
`Kind::Other` results.

Accepted by the coordinator on 2026-12-11 after the independent verification and this
follow-up fix: path text is now the total `pathText` conversion (no `path::string()` or
`path::u8string()` in the layer), `exists` follows `File.Exists`, the directory mapping and the
two missing interruption-matrix combinations (unsupported × 1 and unsupported × 0) are covered,
and the `generations = 0` two-move commit has its own cut-after-remove regression test. `Q-005`
is resolved by this ADR. The final commit is left to the coordinator.

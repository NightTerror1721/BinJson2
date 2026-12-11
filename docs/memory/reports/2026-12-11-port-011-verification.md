# Verification report — PORT-011 file layer (atomic writes, backups, fallback reads)

Date: 2026-12-11
Verifier: qa-parity (independent)
Task: `PORT-011` — file layer (`BJFile` parity) and ADR 0011 (`Q-005`)

## Environment

| Tool | Version |
|------|---------|
| OS | Windows 11 (win32), active code page 1252 |
| .NET SDK | 11.0.101 (library `netstandard2.1`, tests `net8.0`) |
| CMake | 4.2.1 |
| GCC | 15.2.0 (MinGW-w64, `C:/msys64/mingw64/bin/g++.exe`), Ninja 1.13.2 |
| MSVC | 14.52.37025 (Visual Studio 18 Insiders, Ninja generator) |
| Python | 3.14.4 |

Fresh build trees, deleted afterwards: `CPP/build/qa-verify-p011-{gcc-debug,gcc-release,
gcc-nortti,msvc-debug,msvc-release,msvc-asan}`. Scratch drivers lived outside the repository
(`%TEMP%\opencode\p011diff`) and were deleted; `git status` for `spec/`, `tools/` and
`CSharp/` is clean.

Code under review did not change during verification (SHA-256 of `src/files/file.cpp`,
`physical_file_system.cpp`, `include/binjson2/files/file.hpp`,
`tests/support/memory_file_system.cpp`, `tests/test_files.cpp` identical before and after).
`docs/` was being edited concurrently by another agent; see finding 4.

## Suites

| Check | Result |
|-------|--------|
| `dotnet build CSharp/BinJson2.sln` | 0 warnings, 0 errors |
| `dotnet test CSharp/BinJson2.sln` | **556 passed, 2 skipped, 0 failed** (558 total) |
| Skips | `EncoderReproducesVector("deflate")`, `EncoderReproducesVector("all_flags")` — `Assert.Ignore("Deflate output is not canonical ...")`, documented |
| `VectorTests` | 274 passed, 0 skipped |
| `SelfTestTests` (including `EmbeddedVectorsMatchTheFiles`) | 2 passed, 0 failed |
| GCC 15.2 Debug, Ninja | `ctest` **22/22**, 0 compiler warnings (clean rebuild) |
| GCC 15.2 Release, Ninja | `ctest` **22/22**, 0 compiler warnings (clean rebuild) |
| MSVC 14.52 Debug, Ninja | `ctest` **22/22**, 0 compiler warnings (clean rebuild) |
| MSVC 14.52 Release, Ninja | `ctest` **22/22**, 0 compiler warnings (clean rebuild) |
| MSVC `-fsanitize=address` Debug | `ctest` **22/22** (needs the MSVC bin dir on `PATH`; a first run without it fails `0xc0000135`, environment only) |
| GCC 15.2 `-fno-rtti` Debug | `ctest` **22/22** |
| `binjson2.files` direct | `22 tests, 0 failed, 0 failed checks`, no skip |
| `binjson2.container` direct | 13 tests; `containers.json decode: 6/6`, `encode: 4/4 canonical byte-exact`, `invalid container roots: 23/23 (code, limit, offset)` |
| `binjson2.vectors` direct | 5 tests; `55 values, 6 containers, 50 invalid` |
| `python tools/bj2ref.py` | 55 values, 6 containers, 50 invalid — `spec/` unchanged (git clean) |
| `python tools/gen_selftest.py` | 55 values, 27 invalid, 6 containers, 23 invalid containers — `BJSelfTestVectors.cs` unchanged (git clean) |

No leftover `binjson2-files-*` / `bj2-files-*` directories after the suites.

## Independent differential (real files, C# public `BJFile` vs C++ `files::`)

Scratch C# console app (public `BJFile` only, `BinJson2.dll` from the build) and a C++ driver
(public `files/` API, physical backend) ran the same scenario on real directories and produced
key/value reports that were compared mechanically.

* **124 observations, 123 identical, 1 expected difference** (`readAny` of a v1 file: C#
  returns the imported value, C++ returns `FileError{Unsupported}` naming `PORT-014`, the
  documented `PORT-014` gap).
* Identical: the on-disk `main`/`.bak1`/`.bak2`/`.tmp` bytes after 2/1/0-generation and `Fast`
  policies; `FileSource`; the full attempt list (`source`, `exists`, `code`, message) including
  `HashMismatch@24`, `BadMagic@0`, `Truncated@20`, `LengthMismatch@16`, `LimitExceeded@20`,
  `HmacKeyRequired@32/5`, `HmacMismatch@32`, `KindMismatch@8` and the reference messages
  verbatim; the recovered document version; fallback from `.bak1`/`.bak2`/`.tmp`; a missing
  save; `detect` (v2/foreign/legacy 2-byte/empty/missing); `readAny` v2 (plain + Deflate) and
  v1 over the limit (`LimitExceeded/DecodedBytes@0`); header-first `LengthMismatch@16` and
  `LimitExceeded@20`; a path with spaces and non-ASCII characters.
* Wrong key / wrong expected kind through `readWithFallback`: all four copies carry the same
  data code and message, no document is returned (`found=false`), both implementations agree.

## Interruption matrix

35 cut states produced by the C++ `MemoryFileSystem` (replace supported/unsupported, 0/1/2
generations, 0 and 2 existing versions, every step) were materialised on disk and read by
both implementations: identical `FileSource`, attempt list and version, and the next save
produced identical `main`/`.bak1`/`.bak2` bytes on both sides.

Because the suite (like the C# `FileTests`) only enumerates (supported,2), (unsupported,2),
(supported,1), (supported,0), the remaining combinations were completed independently:
**replace supported/unsupported × 0/1/2 generations × 1–2 existing versions × every cut = 81
states, 0 failures** — every cut leaves a readable old or new document (or nothing when
nothing existed before), and the next save succeeds with no `.tmp` left. The zero-generation
two-move fallback (`file.cpp:181-184`, the only branch that deletes the main file) was
exercised, including the cut right after `remove(path)`: the verified `.tmp` survived and was
recovered.

## Lifetime, header-first, short read, physical backend

* `FileReadOutcome` / `FileReadResult` moved after decoding, then a section/value read and a
  re-encode: bytes match, views valid; **MSVC ASan clean, no leaks** (also for the full
  124-observation run and the physical-backend run).
* A declared decoded body of 2 147 483 392 bytes is rejected as
  `LimitExceeded/DecodedBytes@20` after **exactly one 32-byte `readAt`** (counted), no large
  allocation; a header/body short read is `FileError{Io}` with no partial document (header
  read = 1, body read = 2); a declared length longer than the file is `LengthMismatch` after
  one `readAt`.
* Physical backend: `writeAll`, `size`, `readAt` (full and short), `flushToDisk` (`_commit`),
  `copy` (no-overwrite/overwrite), `move` (and onto an existing file), `remove` (and missing),
  `replace` with and without backup (`ReplaceFileW`), path with spaces and non-ASCII
  characters, directory cleaned up — 30/30 checks, clean under MSVC ASan.

## Findings

1. **[major] `CPP/src/files/physical_file_system.cpp:114,116,123,141,164,193,206,213,220,227,243,258,264,278,284,300,317`;
   `CPP/src/files/file.cpp:146,165,453`; `CPP/src/files/file_types.cpp:47`** — an I/O failure
   throws instead of returning `FileError` when the path has a character the active code page
   cannot represent. MSVC's `std::filesystem::path::string()` throws
   `std::filesystem::filesystem_error` ("no mapping for the Unicode character ...", ACP 1252)
   for such a path, and every error message is built with `path.string()`.
   *Expected* (ADR 0005 §9, ADR 0011 §2, handoff "`FileError` instead of I/O exceptions"):
   `FileError{NotFound}` / `FileError{Unsupported}`. *Actual*: `binjson2::read()` on a missing
   `👋 save.bj2` and `binjson2::readAny()` on a v1 file with that name throw through the
   library boundary; the happy path (write/read of an emoji, CJK or accented name) works.
   Smallest repro: `CL /MD` against `binjson2.lib` and `binjson2::read(L"...\U0001F44B save.bj2")`
   on a missing file (or `std::filesystem::path{L"\U0001F44B"}.string()` alone).
   Suggested direction: format messages with `u8string()`/`to_u8string()` (or a `try`-free
   conversion) instead of `string()`.

2. **[minor] `CPP/src/files/physical_file_system.cpp:128-133`** — `exists()` uses
   `std::filesystem::exists`, which is true for a directory, while the reference uses
   `File.Exists` (false for a directory). With a *directory* named like the save,
   `readWithFallback` reports `exists=1, "…: Is a directory"` and `noneExists=false`, where C#
   reports `exists=0, "File not found."` and `noneExists=true`; `detect` returns
   `FileError{Io}` where C# throws `UnauthorizedAccessException` (both are I/O, so only the
   classification/attempt list diverges). Repro: a directory `save.rqsav`, then
   `readWithFallback` in both implementations. Not covered by the C# tests or the ADR.

3. **[minor] `docs/decisions/0011-file-system-seam.md:293-295`** — the ADR says the
   interruption matrix covers "0/1/2 generations and replace supported/unsupported", but the
   four suites (correctly listed at lines 287-288 and matching the C# `FileTests`) are
   (supported,2), (unsupported,2), (supported,1), (supported,0). The behaviour is right (see
   the 81-state completion above); only the sentence overstates the test coverage. The
   two-move fallback with `generations == 0` (`file.cpp:181-184`) has no regression test in
   either implementation — the only branch that deletes the main file.

4. **[minor] `docs/decisions/0011-file-system-seam.md:3`** — still "Status: proposed … the
   coordinator accepts or rejects it", while
   `docs/memory/handoffs/2026-12-11-port-011.md:28` says "accepted" and `questions.md` records
   Q-005 as answered. One of the two is stale (`docs-memory`/coordinator call).

5. **[informational] `CPP/tests/test_files.cpp` does not read `spec/vectors`.** The file layer
   has no byte oracle of its own; its byte-level evidence is `binjson2.container` (6/6, 4/4,
   23/23, green) plus the differential above, and the parity-matrix rows do not claim vector
   coverage, so the rows are accurate. Also, the C++ `MemoryFileSystem` has no "tmp created but
   empty" step (C# `OpenWrite` has one), so the C++ cut enumeration cannot produce that state;
   it is harmless (the other copies are untouched and an empty `.tmp` is `Truncated`).

**Not verifiable here:** the POSIX branch of `physical_file_system.cpp` (`open`/`fsync`,
`copy_file` + `rename`) — no Linux/macOS toolchain or cross-compiler is available on this
machine; it was reviewed by reading only. Everything else was executed.

## Parity matrix rows checked

`Files / fallback` (`parity`: accurate for v2 files; the 22 tests, the attempt/source/version
contract and the differential hold; the async shape difference is documented), `File kinds /
ReadAny` (`in progress`: `FormatKind`/`detect`, `FileSource`/`FileAttempt` and v2 `readAny` are
done; v1 is `PORT-014` and returns `Unsupported` after the size check — confirmed),
`Container header`, `Container open/encode` (unchanged 6/6, 4/4, 23/23).

## Unity / hygiene

`BinJson2.asmdef` independent (`noEngineReferences: true`), test asmdef Editor-only and
referencing `BinJson2`; no tracked or on-disk `.meta`; no `bin/`/`obj/` inside the package
folders; no package/dependency added (only sources in `CMakeLists.txt`); public `files/`
headers compile standalone with `-Wall -Wextra -Wpedantic`; no absolute temporary path in
test code; `spec/` and `tools/` untouched.

## Verdict

Pass with findings: the file layer matches the reference in bytes, sources, attempts, error
fields, offsets and the interruption invariant. One **major** defect breaks ADR 0005's
"no exception at the boundary" promise on Windows for paths outside the active code page
(finding 1); findings 2–4 are minor. The coordinator decides whether finding 1 gates
acceptance of `PORT-011`/ADR 0011.

## Can this disturb an open Visual Studio session?

Yes, mildly, and only through shared output paths:

* `dotnet build`/`dotnet test` rewrote `artifacts/bin/BinJson2` and
  `artifacts/bin/BinJson2.Tests`, the paths VS also uses; a session that has those assemblies
  loaded or is debugging them could hit a file-in-use error or an assembly reload. It built
  cleanly here, so nothing was locked.
* `python tools/gen_selftest.py` rewrote `CSharp/BinJson2/Runtime/Diagnostics/BJSelfTestVectors.cs`
  and `bj2ref.py` rewrote `spec/vectors/*.json` with identical bytes (git clean); VS may still
  notice the file writes if either is open.
* All CMake work went to new git-ignored directories under `CPP/build/` (deleted afterwards).
  No repository source file was edited.

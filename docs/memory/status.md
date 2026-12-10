# Status

Last updated: 2026-12-10

## Phase

Repository foundation, the C++ decisions, the conformance harness, every pure primitive
(numeric `Byte`, varint/zigzag, strict UTF-8, hex, xxHash64, SHA-256/HMAC-SHA256) and the
canonical writer are complete. `values.json` encodes 55/55 byte-for-byte. The next phase is
the reader core and limits, which gives accept/reject parity and unblocks the executable
conformance runner.

## Verified state

| Area | State | Evidence |
|------|-------|----------|
| Repository layout | Done | `spec/`, `tools/`, `CSharp/` solution, `CPP/`, `docs/` |
| C# library | Green | `dotnet test CSharp/BinJson2.sln`: **533 passed, 2 skipped, 0 failed** |
| C# Unity assembly | Preserved | `BinJson2.asmdef` unchanged; no Unity `.meta` files are tracked |
| Shared vectors | Regenerated | `python tools/bj2ref.py`: 55 values, 6 containers, 49 invalid |
| Embedded C# vectors | Regenerated | `python tools/gen_selftest.py`: 55 values, 27 invalid, 6 containers, 22 invalid containers |
| C++ error model | Done | ADR 0005; `include/binjson2/core/errors.hpp`; `binjson2.errors` |
| C++ API and ownership | Done | ADR 0006; numeric `Byte` landed as `PORT-000` |
| C++ conformance harness | Green | `binjson2.json` + `binjson2.vectors` load 55/6/49; `binjson2.typed` builds the typed case model |
| C++ primitives | Done | `src/internal/varint.hpp`, `utf8.hpp`, `hex.hpp`, `xxhash64.hpp`, `sha256.hpp`, `hmac.hpp` |
| C++ writer | Done | `include/binjson2/io/writer.hpp`, `src/io/writer.cpp`; `binjson2.writer` encodes all 55 `values.json` cases |
| C++ conformance cases | Done (test side) | `tests/support/typed_value.*`, `conformance_cases.*`; 55/6/49 parse and round-trip (`QA-002a`) |
| C++ port | Writer complete; reader pending | No reader/container codec yet; CTest 13/13 Debug+Release on GCC 15.2 and MSVC |
| C++ architecture principle | Done | `docs/decisions/0004-cpp-architecture.md`: behavioural parity, independent design, performance-first |
| C++ coding standard | Done | `docs/architecture/cpp-style.md`; common types in `CPP/include/binjson2/core/types.hpp` |
| Build artifacts | Redirected | `CSharp/Directory.Build.props` -> repository `artifacts/` |

The two skipped C# tests are the decode-only `deflate` and `all_flags` container vectors.
Their compressed bytes depend on the compressor; the decompressed document is still
covered.

## What changed in this session

* Accepted ADR 0005 (error model) and ADR 0006 (API/ownership).
* Added `errors.hpp`/`errors.cpp`: 32 `ErrorCode` and 10 `LimitKind` values, `Error`,
  `Result<T>`/`Status`, and the C#-shaped `to_string()`.
* Added the test-only harness: dependency-free test registry, strict JSON reader with exact
  64-bit integers and surrogate pairs, the `spec/vectors` locator, and the typed notation.
* `PORT-000`: `Byte` is `std::uint8_t`; no `std::byte`/`std::to_integer` remains.
* `PORT-001`: LEB128 varint/zigzag with boundary, non-minimal, truncation and overflow tests.
* `PORT-002`: strict UTF-8, hex, incremental XXH64; 4.6M UTF-8 and 147k xxHash64 differential
  cases, 0 mismatches.
* `PORT-003`: incremental SHA-256 and HMAC-SHA256; RFC 4231 cases 1-7 and the `hmac`/`all_flags`
  container MACs over header 0..31 plus the stored body.
* `PORT-004`: the canonical `Writer` (options, key table, string interning, typed arrays, raw
  struct/block/extension, guid/timestamp, unknown-count patching). `binjson2.writer` encodes
  **55/55** `values.json` cases byte-for-byte. The per-object duplicate-key guard is
  `detail::KeySetStack`, mirroring `BJKeySetStack`; the nested-first duplicate is a permanent
  regression test.
* `QA-002a`: the typed-notation case model; 55/6/49 parse and round-trip.
* CTest baseline is 13/13 in Debug and Release, warning-clean on GCC 15.2 and MSVC.
* Review caught a Release-only `-Wunused-variable` in `writeVarint` (fixed), a vacuous UTF-8
  vector test (fixed: the FixStr tag was being validated instead of the payload), and a
  duplicate-key hole when a nested object used the key first (fixed with `KeySetStack`).
  The guid and UTF-8 vector tests derive their payloads from `spec/vectors`, and struct/block
  float fields are bit-exact for NaN/±inf.

## Current focus

1. Port the reader core and limits (`PORT-005`).
2. Wire the value execution half of the conformance runner (`QA-002b`).
3. Cover read limits and error codes (`PORT-006`).
4. Keep the parity matrix and porting log updated per module.

## Next actions

| Order | Task | Owner | Why now |
|-------|------|-------|---------|
| 1 | `PORT-005` reader core + limits | `cpp-porter` | First accept/reject parity; unblocks `QA-002b` |
| 2 | `QA-002b` value conformance execution | `cpp-porter` + `qa-parity` | Runs `values.json` decode and the value-root invalid cases |
| 3 | `PORT-006` read limits and error codes | `cpp-porter` | Every `invalid.json` limit case |
| 4 | `QA-002c` container/invalid execution | `cpp-porter` + `qa-parity` | Runs `containers.json` and the container-root invalid cases after `PORT-010` |
| 5 | `DOC-003` Deflate ADR | `cpp-porter` | Needed before container encode/decode |
| 6 | `PERF-001` benchmark corpus and budget | coordinator + `qa-parity` | Makes the performance goal measurable |

## Blockers / decisions needed

* DOM node storage representation (tagged value + arena vs `std::variant`); ownership rules
  are fixed in ADR 0006 (`Q-003`).
* Deflate backend/dependency (`Q-004`).
* C++ file-system seam (`Q-005`).
* Unity distribution: copy into `Assets` vs local UPM package (`Q-006`).
* Compiler/CI matrix and sanitizers (`Q-007`). Local MinGW GCC 15.2 ships no
  `libubsan`/`libasan`, so sanitizer runs need MSVC or Clang; do not claim sanitizer coverage
  from a MinGW `ctest` run.
* Benchmark corpus and performance budget (`Q-008`).

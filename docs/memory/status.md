# Status

Last updated: 2026-12-11

## Phase

Repository foundation, the C++ decisions, the conformance harness, every pure primitive
(numeric `Byte`, varint/zigzag, strict UTF-8, hex, xxHash64, SHA-256/HMAC-SHA256), the
canonical writer and the streaming reader are complete. `values.json` encodes 55/55 and
decodes 55/55; the reader matches C# code/limit/offset on 151k malformed differential cases.
The next phase is read-limit/error coverage, containers (with the Deflate decision) and the
registered-type layer.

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
| C++ conformance harness | Green | `binjson2.typed`; value execution (`QA-002b`) done: writer 55/55, reader 55/55 + 25/25 invalid |
| C++ primitives | Done | `src/internal/varint.hpp`, `utf8.hpp`, `hex.hpp`, `xxhash64.hpp`, `sha256.hpp`, `hmac.hpp` |
| C++ writer | Done | `include/binjson2/io/writer.hpp`, `src/io/writer.cpp`; `binjson2.writer` 55/55 |
| C++ reader and limits | Done | `io/reader.hpp`, `io/read_limits.hpp`, `src/io/reader.cpp`; `binjson2.reader` 55/55 + 25/25; limits presets exact |
| C++ port | Value codec complete; containers pending | No container/DOM/registry codec yet; CTest 14/14 Debug+Release on GCC 15.2 and MSVC |
| C++ architecture principle | Done | `docs/decisions/0004-cpp-architecture.md`: behavioural parity, independent design, performance-first |
| C++ coding standard | Done | `docs/architecture/cpp-style.md`; common types in `CPP/include/binjson2/core/types.hpp` |
| Build artifacts | Redirected | `CSharp/Directory.Build.props` -> repository `artifacts/` |

The two skipped C# tests are the decode-only `deflate` and `all_flags` container vectors.
Their compressed bytes depend on the compressor; the decompressed document is still
covered.

## What changed in this session

* Accepted ADR 0005 (error model) and ADR 0006 (API/ownership).
* Added `errors.hpp`/`errors.cpp`, the test-only harness, the typed-notation case model and the
  value execution tests.
* `PORT-000`: `Byte` is `std::uint8_t`; no `std::byte`/`std::to_integer` remains.
* `PORT-001`: LEB128 varint/zigzag; boundaries, non-minimal forms, truncation, overflow.
* `PORT-002`: strict UTF-8, hex, incremental XXH64; 4.6M UTF-8 and 147k xxHash64 differential
  cases, 0 mismatches.
* `PORT-003`: incremental SHA-256/HMAC-SHA256; RFC 4231 cases and the `hmac`/`all_flags`
  container MACs over header 0..31 plus the stored body.
* `PORT-004`: the canonical writer; 55/55 `values.json`, key/string tables, typed arrays, raw
  struct/block/extension, unknown-count patching, `KeySetStack` duplicate guard.
* `PORT-005`: `ReadLimits` (Save/Pack/Trusted), the streaming `Reader` with sticky errors,
  zero-copy views, key/string tables, typed arrays, raw struct/block/extension and the exact
  C# check order. 55/55 decode; 25/25 covered value-root invalid cases; 1,055 valid / 151,109
  malformed / 341 limit-override differential cases against C# with 0 differences.
* CTest baseline is 14/14 in Debug and Release, warning-clean on GCC 15.2 and MSVC.
* Review caught and fixed: a Release-only unused variable in `writeVarint`; a vacuous UTF-8
  vector test; a duplicate-key hole when a nested object used the key first; and stale
  parity rows.

## Current focus

1. `PORT-006`: complete read-limit and error-code coverage as a dedicated matrix.
2. `DOC-003`: Deflate backend ADR, then `PORT-010` containers, which unblocks `QA-002c`.
3. `PORT-012`: typed registry wrappers to close the 2 pending registry invalid cases.
4. DOM and text JSON after the value/container codec.

## Next actions

| Order | Task | Owner | Why now |
|-------|------|-------|---------|
| 1 | `PORT-006` read limits and error codes | `cpp-porter` | Close the limit matrix explicitly |
| 2 | `DOC-003` Deflate ADR | `cpp-porter` | Required before container encode/decode |
| 3 | `PORT-010` containers | `cpp-porter` | Unblocks `QA-002c` and the container vectors |
| 4 | `PORT-012` typed registry wrappers | `cpp-porter` | Closes the 2 registry invalid cases |
| 5 | `PORT-008`/`PORT-009` DOM and text JSON | `cpp-porter` | Public tree layer and JSON mapping |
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
* Validation-disabled invalid UTF-8 semantics (`Q-009`): C# replaces with U+FFFD and can
  therefore reject a duplicate key that C++ accepts as raw bytes. Trusted data only; record
  and decide.

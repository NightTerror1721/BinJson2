# Status

Last updated: 2026-12-11

## Phase

The C++ port has the complete value codec, Deflate/container layer and the core registered-type
layer (field types, struct layouts, registry, size checks). All 55 values, the 6 containers,
27 value-root invalid cases and 23 container-root invalid cases pass. The next phase is the DOM
and text JSON, then typed converters and file I/O.

## Verified state

| Area | State | Evidence |
|------|-------|----------|
| Repository layout | Done | `spec/`, `tools/`, `CSharp/` solution, `CPP/`, `docs/` |
| C# library | Green | `dotnet test CSharp/BinJson2.sln`: **556 passed, 2 skipped, 0 failed** |
| C# Unity assembly | Preserved | `BinJson2.asmdef` unchanged; no Unity `.meta` files are tracked |
| Shared vectors | Regenerated | `python tools/bj2ref.py`: 55 values, 6 containers, 50 invalid |
| Embedded C# vectors | Regenerated | `python tools/gen_selftest.py`: 55 values, 27 invalid, 6 containers, 23 invalid containers |
| C++ error model | Done | ADR 0005; `core/errors.hpp`; `binjson2.errors` |
| C++ API and ownership | Done | ADR 0006; numeric `Byte` landed as `PORT-000` |
| C++ value codec | Done | Writer 55/55; reader 55/55; limits presets exact |
| C++ Deflate/container | Done | ADR 0007; `binjson2.deflate`; container 6/6 decode, 4/4 canonical encode, 23/23 invalid |
| C++ registry core | Done | `types/field_type.hpp`, `struct_layout.*`, `registry.*`; `binjson2.registry`; reader 27/27 |
| C++ conformance harness | Green | All 50 invalid vectors; values and containers; 2 registry cases now covered |
| C++ port | Value/container/registry core complete | No DOM/text JSON/converters/files yet; CTest 17/17 Debug+Release on GCC 15.2 and MSVC |
| C++ architecture principle | Done | ADR 0004: behavioural parity, independent design, performance-first |
| C++ coding standard | Done | `docs/architecture/cpp-style.md`; common types in `CPP/include/binjson2/core/types.hpp` |
| Build artifacts | Redirected | `CSharp/Directory.Build.props` -> repository `artifacts/` |

The two skipped C# tests are the decode-only `deflate` and `all_flags` container vectors.
Their compressed bytes depend on the compressor; the decompressed document is still covered.

## What changed in this session

* Accepted ADR 0005 (error model), ADR 0006 (API/ownership) and ADR 0007 (Deflate backend).
* Added the error model, test harness, typed-notation cases and the value execution tests.
* `PORT-000`..`PORT-002`: numeric `Byte`, varint/zigzag, UTF-8, hex, xxHash64.
* `PORT-003`: SHA-256/HMAC-SHA256 and the container MAC contract.
* `PORT-004`/`PORT-005`: canonical writer and streaming reader; 55/55 values both ways,
  27/27 value-root invalid cases; 151k differential cases.
* `DOC-003`: vendored miniz 2.2.0 and the bounded raw-Deflate backend.
* `PORT-010`: container header, hash, MAC, Deflate, sections, `Document`, verify/decode;
  6/6, 4/4, 23/23.
* `SPEC-001`: missing-final-block Deflate vector and C# `BJDeflateValidator`; C# 556/2.
* `PORT-012` core: `FieldType`, `StructLayout` with little-endian field access, `FieldValue`,
  sealed `TypeRegistry`, registry-aware writer/reader/container size checks; reader 27/27,
  `binjson2.registry` 7 tests.
* CTest baseline is 17/17 in Debug and Release, warning-clean on GCC 15.2 and MSVC (miniz
  is third-party with its own flags, ADR 0007).
* Review caught and fixed: a Release-only unused variable; a vacuous UTF-8 vector test; a
  nested duplicate-key hole; OOB reads on short keys/FourCCs; and the C# Deflate final-block
  bug.

## Current focus

1. `PORT-008` DOM (ADR for the node storage).
2. `PORT-009` text JSON.
3. `PORT-012b` typed converters and DOM/JSON wrappers.
4. `PORT-011` files and fallback (`Q-005`).

## Next actions

| Order | Task | Owner | Why now |
|-------|------|-------|---------|
| 1 | `PORT-008` DOM | `cpp-porter` | Public tree layer; needed by text JSON and converters |
| 2 | `PORT-009` text JSON | `cpp-porter` | Spec section 13 mapping |
| 3 | `PORT-012b` typed converters/JSON wrappers | `cpp-porter` | Completes registered types |
| 4 | `PORT-011` files and fallback | `cpp-porter` | `BJFile` parity; needs `DOC-004` |
| 5 | `PORT-013`/`PORT-014` diagnostics and legacy | `cpp-porter` | Self-test/dump and v1 migration |
| 6 | `PERF-001` benchmark corpus and budget | coordinator + `qa-parity` | Makes the performance goal measurable |

## Blockers / decisions needed

* DOM node storage representation (tagged value + arena vs `std::variant`); ownership rules
  are fixed in ADR 0006 (`Q-003`).
* C++ file-system seam (`Q-005`).
* Unity distribution: copy into `Assets` vs local UPM package (`Q-006`).
* Compiler/CI matrix and sanitizers (`Q-007`). Local MinGW GCC 15.2 ships no
  `libubsan`/`libasan`; sanitizer runs need MSVC or Clang.
* Benchmark corpus and performance budget (`Q-008`).
* Validation-disabled invalid UTF-8 semantics (`Q-009`); `Auto` policy sentence (`Q-010`).

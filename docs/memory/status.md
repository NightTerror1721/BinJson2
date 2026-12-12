# Status

Last updated: 2026-12-12

## Phase

The C++ port is functionally complete: value codec, containers/Deflate, registered types,
DOM, text JSON, typed I/O and converters, files, diagnostics, legacy v1 and the embedded
self-test. CTest is 26/26 and the C# reference is 557 passed / 2 skipped. The shared benchmark
(ADR 0017) records a baseline; the stabilized budget has no open core row (Deflate is an
informational miniz-vs-zlib backend difference). The remaining items are decisions, not port
tasks: Unity distribution (`Q-006`), CI/sanitizers (`Q-007`), validation-off UTF-8 semantics
(`Q-009`), the `Auto` policy sentence (`Q-010`) and the `$time` grammar (`Q-013`).

## Verified state

| Area | State | Evidence |
|------|-------|----------|
| Repository layout | Done | `spec/`, `tools/`, `CSharp/` solution, `CPP/`, `docs/` |
| C# library | Green | `dotnet test CSharp/BinJson2.sln`: **557 passed, 2 skipped, 0 failed** |
| C# Unity assembly | Preserved | `BinJson2.asmdef` unchanged; no Unity `.meta` files are tracked |
| Shared vectors | Regenerated | `python tools/bj2ref.py`: 55 values, 6 containers, 50 invalid |
| Embedded C# vectors | Regenerated | `python tools/gen_selftest.py`: 55 values, 27 invalid, 6 containers, 23 invalid containers |
| C++ error model | Done | ADR 0005; `core/errors.hpp`; `binjson2.errors` |
| C++ API and ownership | Done | ADR 0006; numeric `Byte` landed as `PORT-000` |
| C++ value codec | Done | Writer 55/55; reader 55/55; limits presets exact |
| C++ Deflate/container | Done | ADR 0007; `binjson2.deflate`; container 6/6 decode, 4/4 canonical encode, 23/23 invalid |
| C++ registry core | Done | `types/field_type.hpp`, `struct_layout.*`, `registry.*`; `binjson2.registry`; reader 27/27 |
| C++ DOM | Done | ADR 0008; `dom/`; `binjson2.dom` 15 tests; 55/55 values, 27/27 invalid, 4+4 container roots/sections |
| C++ text JSON | Done | ADR 0009; `json/`; `binjson2.text_json` 21 tests; 54/55 lossless (NaN lossy), 4+4 containers; 607k-line differential |
| C++ typed conversion | Done | ADR 0010; `conversion/converter.hpp`, type-keyed registry, typed DOM access, chrono; `binjson2.typed_converters` 17 tests; 14,394-line differential |
| C++ typed I/O | Done | ADR 0012; typed `Writer`/`Reader`, tolerant struct reads, JSON converter forms; `binjson2.typed_io` 10 tests; 29/29 differential |
| C++ files | Done (v1+v2) | ADR 0011; `files/`; `binjson2.files` 28 tests; atomic writes/backups/fallback/header-first; 42-observation differential; v1 `readAny` via `PORT-014` |
| C++ typed arrays | Done | ADR 0013; 7 `writeArray` overloads, `writeTypedArray`, typed/normal `read*Array` and `Into`; `binjson2.typed_arrays` 9 tests; 37/37 differential |
| C++ diagnostics | Done (dump/canonical) | ADR 0014; `diagnostics/`; `binjson2.diagnostics` 17 tests; 1,213-input differential; self-test is `PORT-013b` |
| C++ legacy v1 | Done | ADR 0015; `legacy/`; `binjson2.legacy` 21 tests; import/export, `readAny`; 10,655 import / 530 export / 24 `readAny` differential |
| C++ self-test | Done | ADR 0016; embedded generated vectors (55/27/6/23); `binjson2.self_test` 7 tests; 394/394 checks |
| Benchmark baseline | Done | ADR 0017; shared corpus (8 docs), C++/C# harnesses, `docs/project/benchmarks.md`; all core rows pass the stabilized gate; Deflate is informational (miniz vs zlib) |
| C++ conformance harness | Green | All 50 invalid vectors; values and containers; 2 registry cases now covered |
| C++ port | Functional port complete; performance budget met | CTest 26/26 Debug+Release on GCC 15.2 and MSVC; no open core benchmark row |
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
* `SPEC-002`: §8 timestamp wording changed from "truncate" to floor towards the past; both
  implementations already floored; vectors byte-identical.
* `PORT-012` core: `FieldType`, `StructLayout` with little-endian field access, `FieldValue`,
  sealed `TypeRegistry`, registry-aware writer/reader/container size checks; reader 27/27,
  `binjson2.registry` 7 tests.
* `PORT-008`: ADR 0008 accepted; tagged 32-byte DOM `Value`, shared mutable `Array`/`Object`,
  immutable payloads, typed arrays, struct/block/extension wrappers, `DomReader`/`DomWriter`,
  `Document::readRoot`/`readSection`; `binjson2.dom` 15 tests; 55/55 values and 27/27 invalid
  value roots; 1000-tree differential with aliasing/freeze/equality/clone.
* `PORT-009`: ADR 0009 accepted; UTF-8 `serializeJson`/`parseJson`/`tryParseJson`, `JsonOptions`,
  the full §13 mapping (tagged forms, typed arrays, registered types, floats, GUID/time/base64),
  UTF-16 line/column, limits; `binjson2.text_json` 21 tests; 54/55 lossless (NaN lossy by §13),
  4+4 containers; 607k-line differential. QA rounds fixed fraction rounding, time-field digits,
  offsets, and GUID X/B/P forms; `Q-013` holds the documented narrower input subset.
* `PORT-012b`: ADR 0010 accepted; non-owning `Converter<T>`, type-keyed registry, typed
  struct/block/extension DOM access, `TimePoint = sys_time<milliseconds>` chrono adapter;
  `binjson2.typed_converters` 17 tests; 14,394-line differential, 0 mismatches; MSVC ASan and
  GCC `-fno-rtti` 20/20.
* `PORT-012c`: ADR 0012 accepted; typed `Writer`/`Reader` overloads, tolerant object/array
  struct reads, `Value::asStruct<T>`/`fromStruct/fromBlock/fromExtension<T>`, writable/
  conditional concepts, JSON converter payloads and the extension-depth guard;
  `binjson2.typed_io` 10 tests; 29/29 differential; MSVC ASan and GCC `-fno-rtti` 21/21.
* `PORT-011`: ADR 0011 accepted; `FileSystem` seam, atomic writes with backups/verification,
  fallback reads and header-first loading, `MemoryFileSystem` interruption matrix;
  `binjson2.files` 28 tests; 42-observation C# differential; v1 `readAny` via `PORT-014`.
* `PORT-012d`: ADR 0013 accepted; 7 `writeArray` overloads, `writeTypedArray`, typed/normal
  `read*Array`/`Into`; `binjson2.typed_arrays` 9 tests; 37/37 differential; the duplicate DOM
  packer is gone.
* CTest baseline is 26/26 in Debug and Release, warning-clean on GCC 15.2 and MSVC (miniz
  is third-party with its own flags, ADR 0007).
* Review caught and fixed: a Release-only unused variable; a vacuous UTF-8 vector test; a
  nested duplicate-key hole; OOB reads on short keys/FourCCs; the C# Deflate final-block
  bug; and the C# `BJDump.Measure` truncated-object guard (`BUG-001`).

## Current focus

No port or performance task remains. The open items are decisions: Unity distribution
(`Q-006`), CI/sanitizers (`Q-007`), validation-off UTF-8 (`Q-009`), the `Auto` sentence
(`Q-010`) and the `$time` grammar (`Q-013`).

## Next actions

| Order | Task | Owner | Why now |
|-------|------|-------|---------|
| 1 | Decide Unity distribution (`Q-006`) and CI/sanitizers (`Q-007`) | user + coordinator | Release/distribution and a CI matrix |
| 2 | Decide `Q-009`/`Q-010`/`Q-013` | `spec-vectors` | Normative wording/vectors for the documented boundaries |

## Blockers / decisions needed

* Unity distribution: copy into `Assets` vs local UPM package (`Q-006`).
* Compiler/CI matrix and sanitizers (`Q-007`). Local MinGW GCC 15.2 ships no
  `libubsan`/`libasan`; sanitizer runs need MSVC or Clang.
* Benchmark corpus and performance budget (`Q-008`): resolved by ADR 0017 and the baseline;
  the remaining gaps are `PERF-002`/`PERF-003` work, not an open question.
* Validation-disabled invalid UTF-8 semantics (`Q-009`); `Auto` policy sentence (`Q-010`).
* `$time` accepted text grammar (`Q-013`): the documented ISO subset vs C# `DateTime.TryParse`,
  Unicode surrounding whitespace and the .NET year-1 underflow wrap.

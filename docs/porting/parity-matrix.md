# C# / C++ parity matrix

Status legend:

| Status | Meaning |
|--------|---------|
| `reference` | C# implementation complete and covered by the C# suite/vectors |
| `skeleton` | Build/API stub exists, no format behaviour yet |
| `not started` | No C++ implementation |
| `in progress` | C++ implementation exists but is not vector-complete |
| `parity` | C++ passes the same vectors and edge cases as C# |

Last updated: 2026-12-12 (after ADR 0005..0016, the harness, `PORT-000`..`PORT-014` and `PORT-013b`, `SPEC-001`/`SPEC-002` and `QA-002a`..`QA-002c`).

The C# source and C++ target columns are for orientation only. C++ is not required to copy
the C# layout; parity means the same format behaviour and the same feature coverage
([ADR 0004](../decisions/0004-cpp-architecture.md)).

| Area | C# source | C++ target | C# | C++ | Evidence / notes |
|------|-----------|------------|----|-----|------------------|
| Version/build skeleton | `CSharp/BinJson2/BinJson2.csproj` | `CPP/CMakeLists.txt`, `version.hpp` | `reference` | `skeleton` | CTest 26/26 Debug+Release on GCC 15.2 and MSVC; warning policy in `binjson2_warnings` (miniz follows ADR 0007) |
| Common types | n/a | `include/binjson2/core/types.hpp` | n/a | `skeleton` | CTest `binjson2.types`; numeric `Byte = std::uint8_t` (`PORT-000`); naming/class rules in `docs/architecture/cpp-style.md` |
| Conformance harness | n/a | `CPP/tests/support/` | n/a | `parity` | Values (55/55 both ways), 27/27 value-root invalid and 23/23 container-root invalid; all 50 invalid vectors covered |
| Error model | `Runtime/Errors/` | `include/binjson2/core/errors.hpp` | `reference` | `in progress` | ADR 0005; 32 `ErrorCode` + 10 `LimitKind` + `Error`/`Result`; `binjson2.errors`; reader/writer check order pending |
| Performance benchmark | n/a | `CPP/bench/`, `CSharp/BinJson2.Benchmarks/`, `spec/benchmarks/corpus.json` | n/a | `parity` | ADR 0017; 38 rows; baseline `docs/project/benchmarks.md`; all core rows pass the stabilized gate; Deflate informational |
| Varint / zigzag | `Runtime/Internal/BJVarint.cs` | `src/internal/varint.hpp` | `reference` | `parity` | `binjson2.varint`: spec §2 table, boundaries, non-minimal forms, truncation, overflow, zigzag; end-to-end coverage arrives with `values.json` |
| UTF-8 / hex | `Runtime/Internal/BJUtf8.cs`, `BJHex.cs` | `src/internal/utf8.hpp`, `hex.hpp` | `reference` | `parity` | `binjson2.utf8/hex`; .NET strict semantics, 4.6M differential cases, 0 mismatches; lowercase hex |
| Buffers / buffer stream | `Runtime/Internal/BJBuffer.cs`, `BJBufferStream.cs` | `src/internal/buffer.hpp` (planned) | `reference` | `not started` | Growable/rented buffer; add when the writer/reader needs it |
| xxHash64 | `Runtime/Internal/XxHash64.cs` | `src/internal/xxhash64.hpp` | `reference` | `parity` | `binjson2.xxhash64`; 147k differential cases; header checksum wired with containers |
| HMAC-SHA256 | `Runtime/Internal/BJHmac.cs` | `src/internal/sha256.hpp`, `hmac.hpp` | `reference` | `parity` | `binjson2.sha256/hmac`: RFC 4231 cases 1-7, constant-time compare, `hmac`/`all_flags` container MACs; wired into `verifyContainer`/`decodeContainer` |
| Deflate boundary | `Runtime/Container/BJContainer.cs` | `src/internal/deflate.*`, `third_party/miniz` | `reference` | `parity` | ADR 0007; raw Deflate + levels; both implementations reject a missing final block (`SPEC-001` fixed) |
| Tags / types / time | `Runtime/Core/` | `include/binjson2/core/`; one tag table in `src/internal/tags.hpp` | `reference` | `in progress` | Tags and timestamp values round-trip; public `BJType`/`BJTime` helpers are not ported yet |
| Writer F1 | `Runtime/Writing/BJWriter.cs` | `include/binjson2/io/writer.hpp`, `writer_types.hpp`, `src/io/writer.cpp` | `reference` | `parity` | `binjson2.writer`: 55/55 `values.json`; raw and typed struct/block/ext, converter/writable overloads, registry size checks |
| Reader F1 | `Runtime/Reading/BJReader.cs` | `include/binjson2/io/reader.hpp`, `src/io/reader.cpp` | `reference` | `parity` | `binjson2.reader`: 55/55 values decoded, 27/27 value-root invalid cases; 151k malformed differential cases, 0 code/limit/offset differences |
| Read limits | `Runtime/Limits/BJReadLimits.cs` | `include/binjson2/io/read_limits.hpp`, `src/io/read_limits.cpp` | `reference` | `parity` | Save/Pack/Trusted field-for-field; 341 limit-override differential cases, 0 differences |
| Errors / check order | `Runtime/Errors/` | `include/binjson2/core/errors.hpp` | `reference` | `parity` | Spec sections 9.4 and 12; 151k malformed-input differential cases match code/limit/offset; `validateUtf8=false` has a documented invalid-data boundary (`Q-009`) |
| Key table / key map | `Runtime/Reading/BJKeyMap.cs` | `src/io/writer.cpp`, `src/io/reader.cpp` | `reference` | `parity` | Both sides: ordered tables, `index<<1` / `(bytes<<1)|1`, duplicate definition and per-object `DuplicateKey` |
| String table / interning | `Runtime/Internal/BJBuffer.cs`, writer/reader | `src/io/writer.cpp`, `src/io/reader.cpp` | `reference` | `parity` | Writer interning and reader resolution (`0A`/`09`), limits and typed-array non-interning |
| DOM | `Runtime/Dom/` | `include/binjson2/dom/`, `src/dom/` | `reference` | `parity` | ADR 0008; `binjson2.dom` 15 tests; 55/55 values and 27/27 invalid value roots; 4 roots + 4 sections re-encode; 1000-tree differential (aliasing/freeze/equality/clone) |
| Text JSON | `Runtime/Json/` | `include/binjson2/json/`, `src/json/` | `reference` | `parity` | ADR 0009; `binjson2.text_json` 21 tests; 54/55 values lossless (NaN lossy by §13), 4+4 containers; 607k-line differential; only the documented `Q-013` input subset differs |
| Typed arrays | `Runtime/Dom/BJTypedArray.cs`, reader/writer | `src/io/writer.cpp`, `src/io/reader.cpp`, `dom/typed_array.*` | `reference` | `parity` | Raw encode/decode for all 6 element types, the 7 `writeArray` overloads, `writeTypedArray`, the typed/normal `read*Array` family and `Into`; `binjson2.typed_arrays` 9 tests; 37/37 differential |
| Struct layouts | `Runtime/Types/BJStructLayout.cs` | `include/binjson2/types/field_type.hpp`, `struct_layout.*` | `reference` | `parity` | Field types/sizes, packing, name rules, get/set values; `binjson2.registry` |
| Registered structs | `Runtime/Types/BJTypeRegistry.cs`, DOM | `include/binjson2/types/registry.*`, `dom/struct_value.*` | `reference` | `parity` | Sealed registry, ids/names, stable lookup, struct/extension kind, size checks, type-keyed registration, typed I/O and tolerant object/array reads |
| Blocks | `Runtime/Dom/BJBlock.cs`, reader/writer | `src/io/writer.cpp`, `src/io/reader.cpp`, `dom/block.*`, `io/*_types.hpp` | `reference` | `parity` | Raw and typed encode/decode, registry record-size checks, DOM `get`/`toArray`/`copyTo`/`toObjects`, `readBlockInto` position guarantee |
| Extensions / converters | `Runtime/Conversion/BJConverter.cs`, reader/writer/JSON | `conversion/converter.hpp`, `types/registry.*`, `dom/extension.*`, `io/*_types.hpp`, `src/json/*` | `reference` | `parity` | Converter seam, type-keyed registration, typed I/O, `payloadAsValue`, JSON `{"$name":…}`/`$bin`/`$ext` forms and the nesting depth cost |
| Typed I/O | `Runtime/Types/BJRegisteredType.cs`, `BJReader.Types.cs`, `BJWriter.Types.cs` | `io/{writer,reader}_types.hpp`, `dom/{typed_dom,struct_conversion}.hpp` | `reference` | `parity` | `binjson2.typed_io` 10 tests; typed structs/blocks/extensions, tolerant reads, writable/conditional, 29/29 differential |
| Container header | `Runtime/Container/BJHeader.cs` | `include/binjson2/container/header.hpp`, `src/container/header.cpp` | `reference` | `parity` | `binjson2.container`; header fields, lengths, hash/MAC order |
| Container open/encode | `Runtime/Container/BJContainer.cs` | `include/binjson2/container/container.hpp`, `src/container/container.cpp` | `reference` | `parity` | 6/6 decode, 4/4 canonical encode, 23/23 invalid; missing-final-block Deflate covered by both implementations |
| Sections | `Runtime/Container/BJSectionsWriter.cs` | `container/container.hpp`, `src/container/document.cpp` | `reference` | `parity` | Section list encode/index rules and independent roots |
| Files / fallback | `Runtime/Files/BJFile.cs`, `IBJFileSystem.cs` | `include/binjson2/files/*`, `src/files/*` | `reference` | `parity` | ADR 0011; `binjson2.files` 28 tests; atomic write/rotation, fallback attempts, header-first load; 42-observation C# differential; no async (documented shape) |
| File kinds / ReadAny | `Runtime/Files/BJFileTypes.cs` | `include/binjson2/files/file_types.hpp`, `core/format_kind.hpp`, `legacy/v1.hpp` | `reference` | `parity` | `FormatKind`/`detect`, `FileSource`/`FileAttempt`, v2 `readAny` and the v1 import branch; sectioned-v2 precondition |
| Dump / stats | `Runtime/Diagnostics/BJDump.cs` | `include/binjson2/diagnostics/dump.hpp`, `src/diagnostics/dump.cpp` | `reference` | `parity` | ADR 0014; `binjson2.diagnostics` 17 tests; exact annotate/measure text and `Stats`; 1,213-input differential except the documented non-ASCII error-path text |
| Canonical / transcode | `Runtime/Diagnostics/BJCanonical.cs` | `include/binjson2/diagnostics/canonical.hpp`, `src/diagnostics/canonical.cpp` | `reference` | `parity` | 55/55 values, 4+4 container bodies/sections, 12/12 typed/registered, 55/55 transcode; canonical text matches C# |
| Self-test | `Runtime/Diagnostics/BJSelfTest.cs` | `include/binjson2/diagnostics/self_test.hpp`, `src/diagnostics/self_test.cpp`, generated `self_test_vectors.*` | `reference` | `parity` | ADR 0016; `binjson2.self_test` 7 tests; 394/394 checks (396 with a game registry); generated 55/27/6/23, `--check` fresh |
| Legacy v1 | `Runtime/Legacy/BJLegacyV1.cs` | `include/binjson2/legacy/v1.hpp`, `src/legacy/v1.cpp` | `reference` | `parity` | ADR 0015; `binjson2.legacy` 21 tests; import/export, duplicate keys, limits, `readAny`; 10,655 import / 530 export / 24 `readAny` differential |
| Differential harness | `CSharp/BinJson2.Tests/Support/RandomDom.cs` | `CPP/tests/differential/` | `reference` | `in progress` | Ad-hoc C#/C++ differentials: 151k malformed value cases, 17k layout/registry cases, 1000 DOM trees, 416 invalid documents; not yet a committed target |
| Fuzz / malformed input | `CSharp/BinJson2.Tests/FuzzQuickTests.cs` | `CPP/tests/fuzz/` | `reference` | `not started` | Must not crash or allocate before limits |

## Updating this matrix

Update a row in the same handoff that completes the work, not in a later "cleanup" task.
For `in progress`, add the exact gap in the notes column (for example, "reader values
covered; containers missing"). For `parity`, link the vector test or test name that proves
it.

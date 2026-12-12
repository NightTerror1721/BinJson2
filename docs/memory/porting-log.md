# Porting log

Chronological progress of the C++ port. The feature-level status is in
[`../porting/parity-matrix.md`](../porting/parity-matrix.md); this file records what each
session actually did.

## 2026-12-10 — foundation

**Outcome:** C++ project skeleton builds; no format module ported yet.

| Module | C# source | C++ target | Status | Notes |
|--------|-----------|------------|--------|-------|
| Build/version | `BinJson2.csproj` | `CPP/CMakeLists.txt`, `version.hpp` | done | CMake + CTest; 2/2 tests |
| Common types | n/a | `include/binjson2/core/types.hpp` | done | `Byte`, spans, `Size`, `Offset`, fixed-width aliases; `binjson2.types` |
| Varint/zigzag | `BJVarint.cs` | `src/internal/varint.*` | not started | First target after the API/error ADRs |
| UTF-8/hex/buffers | `Internal/` | `src/internal/` | not started | |
| xxHash64 | `XxHash64.cs` | `src/internal/xxhash64.*` | not started | Cross-check with `tools/xxh64.py` |
| HMAC/Deflate | `BJHmac.cs`, container | `src/internal/hmac.*`, `src/container/` | not started | Deflate backend undecided (Q-004) |
| Writer/reader core | `Writing/`, `Reading/` | `include/binjson2/io/` | not started | Depends on error model (Q-001) |
| DOM | `Dom/BJValue.cs`, `BJArray.cs`, `BJObject.cs`, `BJTypedArray.cs`, `BJStruct.cs`, `BJBlock.cs`, `BJExtension.cs`, `BJDomReader.cs` | `dom/*`, `src/dom/*` | done | ADR 0008; 15 tests; 55/55 values, 27/27 invalid, 4+4 container roots/sections; aliasing/freeze/equality differential |
| Text JSON | `Json/BJJson.cs`, `BJJsonParser.cs`, `BJJsonWriter.cs` | `json/*`, `src/json/*` | done | ADR 0009; 21 tests; 54/55 lossless, 4+4 containers; 607k-line differential; `Q-013` subset |
| Container/files | `Container/`, `Files/` | `include/binjson2/container/`, `files/` | done (v2) | Container complete; files complete for v2; legacy `readAny` is `PORT-014` |
| Types | `Types/`, `Conversion/` | `include/binjson2/types/` | not started | |
| Diagnostics/legacy | `Diagnostics/`, `Legacy/` | `include/binjson2/diagnostics/`, `legacy/` | done | Dump/stats/canonical, self-test with embedded vectors and v1 import/export done |

**Next:** ADR 0004 is the architecture principle (behavioural parity, independent C++
design). Then ADR 0005 (error model), ADR 0006 (API shape), `PORT-001` (varint/zigzag) and
`QA-001` (test JSON reader).

## 2026-12-10 — C++ decisions, harness, primitives and typed cases

**Outcome:** the error model and API shape are decided; the C++ tests can load the shared
vectors; `Byte` is numeric and the pure primitives (varint/zigzag, UTF-8, hex, xxHash64) are
ported and tested. The typed-notation case model is ready for the runner. No value or
container codec yet.

| Module | C# source | C++ target | Status | Notes |
|--------|-----------|------------|--------|-------|
| Error model | `Errors/BJErrorCode.cs`, `BJFormatException.cs` | `include/binjson2/core/errors.hpp`, `src/core/errors.cpp` | done | 32 `ErrorCode`, 10 `LimitKind`, `Error`, `Result<T>`; `binjson2.errors` |
| API shape and ownership | `Dom/BJValue.cs`, `Reading/`, `Writing/` | ADR 0006 | done | Compiled library, views vs owning DOM, ordered flat tables, `Number(NumberKind, UInt64)` |
| Byte alias | `Internal/` | `include/binjson2/core/types.hpp` | done | `PORT-000`: `Byte = std::uint8_t`; no `std::byte`/`std::to_integer` remains |
| Test JSON reader | n/a (Python vectors) | `tests/support/json.*` | done | Exact integers to 2^64−1, surrogate pairs, order-preserving objects |
| Vector locator | n/a | `tests/support/vectors.*` | done | `BINJSON2_VECTORS` then `BINJSON2_REPO_ROOT` |
| Conformance harness | n/a | `tests/support/test_support.hpp` | done | 26/26 CTest Debug+Release on GCC 15.2 and MSVC (VS 18 2026); values, containers, DOM, text JSON, typed surface, files, diagnostics, legacy v1, self-test and all 50 invalid cases |
| Varint/zigzag | `BJVarint.cs` | `src/internal/varint.hpp` | done | `PORT-001`: spec §2 table, boundaries, non-minimal forms, truncation, overflow, zigzag; `binjson2.varint` |
| UTF-8 validation | `BJUtf8.cs` | `src/internal/utf8.hpp` | done | `PORT-002`: .NET strict semantics; `binjson2.utf8`; 4.6M differential cases, 0 mismatches |
| Hex | `BJHex.cs` | `src/internal/hex.hpp` | done | Lowercase encode, optional decode; shared with the test support; `binjson2.hex` |
| xxHash64 | `XxHash64.cs` | `src/internal/xxhash64.hpp` | done | Incremental, seed 0, header checksum; `binjson2.xxhash64`; 147k differential cases |
| SHA-256 / HMAC | `BJHmac.cs` | `src/internal/sha256.hpp`, `hmac.hpp` | done | `PORT-003`: RFC 4231 cases 1-7; const repeatable; constant-time compare; container `hmac`/`all_flags` MACs verified |
| Writer F1 | `Writing/BJWriter.cs`, `BJWriter.Types.cs` | `include/binjson2/io/writer.hpp`, `src/io/writer.cpp` | done | `PORT-004`: 55/55 `values.json`; key/string tables, typed arrays, raw struct/block/ext, unknown-count patching |
| Reader F1 | `Reading/BJReader.cs` | `include/binjson2/io/reader.hpp`, `src/io/reader.cpp` | done | `PORT-005`: 55/55 decode, 27/27 value-root invalid; 151k differential cases with code/limit/offset parity |
| Read limits | `Limits/BJReadLimits.cs` | `include/binjson2/io/read_limits.hpp`, `src/io/read_limits.cpp` | done | Save/Pack/Trusted exact; 341 limit-override differential cases, 0 differences |
| Reader tables | `Reading/BJKeyMap.cs`, `BJReadContext.cs` | `src/io/reader.cpp` | done | Key/string tables, duplicate definition/key, `StringRef`/`KeyIndexOutOfRange` |
| Deflate backend | Container `DeflateStream` | `src/internal/deflate.*`, `third_party/miniz` | done | ADR 0007; miniz 2.2.0; raw Deflate; `binjson2.deflate` inflates `deflate`/`all_flags` |
| Container header | `Container/BJHeader.cs` | `include/binjson2/container/header.hpp`, `src/container/header.cpp` | done | `PORT-010`: magic/version/flags/reserved, lengths, hash/MAC order |
| Container document | `Container/BJDocument.cs` | `container/document.hpp`, `src/container/document.cpp` | done | Section index, value validation with base offsets, zero-copy document |
| Container encode/decode | `Container/BJContainer.cs`, `BJEncodeOptions.cs`, `BJSectionsWriter.cs` | `container/container.hpp`, `src/container/container.cpp` | done | 6/6 decode, 4/4 canonical encode, 23/23 invalid; Deflate/HMAC/sections |
| Struct layouts | `Types/BJFieldType.cs`, `BJStructLayout.cs` | `types/field_type.hpp`, `struct_layout.*` | done | Field types/sizes, layout validation, little-endian get/set, `FieldValue` |
| Type registry | `Types/BJTypeRegistry.cs`, `BJRegisteredType.cs` | `types/registry.*` | done (core) | Sealed registry, ids/names, stable lookup, struct/extension kind; typed registration in `PORT-012b` |
| Typed conversion | `Conversion/BJConverter.cs`, `BJRegisteredType.cs` | `conversion/converter.hpp`, `types/registry.*`, `dom/{struct_value,block,extension}.*` | done | Converter seam, type-keyed registration, typed DOM access, chrono; DIFF 14,394 lines |
| Typed I/O | `BJReader.Types.cs`, `BJWriter.Types.cs`, `BJStructLayout.FromValue` | `io/{writer,reader}_types.hpp`, `dom/{typed_dom,struct_conversion}.hpp` | done | Typed Writer/Reader, tolerant struct reads, writable/conditional, JSON converter payloads; `binjson2.typed_io` |
| Typed arrays | `BJTypedArray.cs`, `BJWriter.Types.cs`, `BJReader.Types.cs` | `io/{writer,reader}.hpp`, `src/io/*.cpp` | done | 7 writer overloads, `writeTypedArray`, typed/normal `read*Array`/`Into`; `binjson2.typed_arrays` |
| Typed case model | n/a | `tests/support/typed_value.*`, `conformance_cases.*` | done | `QA-002a`: 55/6/50 parse and round-trip; guid order and NaN/±inf struct fields are bit-exact; `QA-002b`/`QA-002c` done |

**Next:** `PORT-013` (diagnostics/dump/canonical/self-test), then `PORT-014` (legacy v1). A
Release build exposed an unused local hidden by `NDEBUG`; the fix makes `BINJSON2_ASSERT` the
only consumer of `varintSize` in the writer, so the release fast path is a single pass.

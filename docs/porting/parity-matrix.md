# C# / C++ parity matrix

Status legend:

| Status | Meaning |
|--------|---------|
| `reference` | C# implementation complete and covered by the C# suite/vectors |
| `skeleton` | Build/API stub exists, no format behaviour yet |
| `not started` | No C++ implementation |
| `in progress` | C++ implementation exists but is not vector-complete |
| `parity` | C++ passes the same vectors and edge cases as C# |

Last updated: 2026-12-10 (after repository reorganization).

The C# source and C++ target columns are for orientation only. C++ is not required to copy
the C# layout; parity means the same format behaviour and the same feature coverage
([ADR 0004](../decisions/0004-cpp-architecture.md)).

| Area | C# source | C++ target | C# | C++ | Evidence / notes |
|------|-----------|------------|----|-----|------------------|
| Version/build skeleton | `CSharp/BinJson2/BinJson2.csproj` | `CPP/CMakeLists.txt`, `version.hpp` | `reference` | `skeleton` | CTest `binjson2.version` passes |
| Common types | n/a | `include/binjson2/core/types.hpp` | n/a | `skeleton` | CTest `binjson2.types`; naming/class rules in `docs/architecture/cpp-style.md` |
| Performance benchmark | n/a | `CPP/tests/bench/` (planned) | n/a | `not started` | `PERF-001` corpus/budget; `PERF-002` harness |
| Varint / zigzag | `Runtime/Internal/BJVarint.cs` | `src/internal/varint.*` | `reference` | `not started` | Spec section 2; `VarintTests` |
| UTF-8 / hex / buffers | `Runtime/Internal/` | `src/internal/` | `reference` | `not started` | `BJUtf8`, `BJHex`, `BJBuffer` |
| xxHash64 | `Runtime/Internal/XxHash64.cs` | `src/internal/xxhash64.*` | `reference` | `not started` | Header checksum; Python `xxh64.py` cross-check |
| HMAC-SHA256 | `Runtime/Internal/BJHmac.cs` | `src/internal/hmac.*` | `reference` | `not started` | Container vectors with `hmacKey` |
| Deflate boundary | `Runtime/Container/BJContainer.cs` | `src/container/deflate.*` | `reference` | `not started` | Decode-only vectors; compressed bytes may differ |
| Tags / types / time | `Runtime/Core/` | `include/binjson2/core/` | `reference` | `not started` | Spec sections 3, 6, 8 |
| Writer F1 | `Runtime/Writing/BJWriter.cs` | `include/binjson2/io/writer.hpp` | `reference` | `not started` | `values.json`, `WriterContractTests` |
| Reader F1 | `Runtime/Reading/BJReader.cs` | `include/binjson2/io/reader.hpp` | `reference` | `not started` | `values.json`, `ReaderValidationTests` |
| Read limits | `Runtime/Limits/BJReadLimits.cs` | `include/binjson2/io/limits.hpp` | `reference` | `not started` | Spec section 11; `LimitExceeded` vectors |
| Errors / check order | `Runtime/Errors/` | `include/binjson2/errors.hpp` | `reference` | `not started` | Spec sections 9.4 and 12 |
| Key table / key map | `Runtime/Reading/BJKeyMap.cs` | `src/io/key_table.*` | `reference` | `not started` | Spec section 4; `KeyMapTests` |
| String table / interning | `Runtime/Internal/BJBuffer.cs`, writer/reader | `src/io/string_table.*` | `reference` | `not started` | Spec section 5; interning vectors |
| DOM | `Runtime/Dom/` | `include/binjson2/dom/` | `reference` | `not started` | `DomTests`, `DomBinaryTests` |
| Text JSON | `Runtime/Json/` | `include/binjson2/json/` | `reference` | `not started` | Spec section 13; `JsonTests` |
| Typed arrays | `Runtime/Dom/BJTypedArray.cs`, reader/writer | `include/binjson2/types/typed_array.hpp` | `reference` | `not started` | Spec section 6; `TypedArrayTests` |
| Struct layouts | `Runtime/Types/BJStructLayout.cs` | `include/binjson2/types/layout.hpp` | `reference` | `not started` | Spec section 7.1; registry vectors |
| Registered structs | `Runtime/Types/BJTypeRegistry.cs`, DOM | `include/binjson2/types/registry.hpp` | `reference` | `not started` | `TypeRegistryTests` |
| Blocks | `Runtime/Dom/BJBlock.cs`, reader/writer | `src/types/block.*` | `reference` | `not started` | `TypeRegistryTests` |
| Extensions / converters | `Runtime/Conversion/BJConverter.cs`, reader/writer | `include/binjson2/types/converter.hpp` | `reference` | `not started` | `TypeRegistryTests` |
| Container header | `Runtime/Container/BJHeader.cs` | `include/binjson2/container/header.hpp` | `reference` | `not started` | Spec section 9.1; `containers.json` |
| Container open/encode | `Runtime/Container/BJContainer.cs` | `include/binjson2/container/container.hpp` | `reference` | `not started` | Spec sections 9.2-9.4 |
| Sections | `Runtime/Container/BJSectionsWriter.cs` | `include/binjson2/container/sections.hpp` | `reference` | `not started` | Spec section 9.3; container vectors |
| Files / fallback | `Runtime/Files/BJFile.cs` | `include/binjson2/files/file.hpp` | `reference` | `not started` | `FileTests`, `IBJFileSystem` |
| File kinds / ReadAny | `Runtime/Files/BJFileTypes.cs` | `include/binjson2/files/file_types.hpp` | `reference` | `not started` | `FileTests` |
| Dump / stats | `Runtime/Diagnostics/BJDump.cs` | `include/binjson2/diagnostics/dump.hpp` | `reference` | `not started` | Useful for debugging parity |
| Self-test / canonical | `Runtime/Diagnostics/BJSelfTest.cs` | `include/binjson2/diagnostics/self_test.hpp` | `reference` | `not started` | Embedded vectors + `SelfTestTests` |
| Legacy v1 | `Runtime/Legacy/BJLegacyV1.cs` | `include/binjson2/legacy/v1.hpp` | `reference` | `not started` | Spec section 14; `LegacyV1Tests` |
| Differential harness | `CSharp/BinJson2.Tests/Support/RandomDom.cs` | `CPP/tests/differential/` | `reference` | `not started` | Needed once both writers run |
| Fuzz / malformed input | `CSharp/BinJson2.Tests/FuzzQuickTests.cs` | `CPP/tests/fuzz/` | `reference` | `not started` | Must not crash or allocate before limits |

## Updating this matrix

Update a row in the same handoff that completes the work, not in a later "cleanup" task.
For `in progress`, add the exact gap in the notes column (for example, "reader values
covered; containers missing"). For `parity`, link the vector test or test name that proves
it.

# C# to C++ responsibility checklist

This is a **coverage checklist, not a target architecture**. The C++ column suggests an
area, not a required file, class or module. C++ may use a completely different
decomposition, data structures and public API as long as it preserves the behaviour and
every feature ([ADR 0004](../decisions/0004-cpp-architecture.md)).

Every capability must end up covered by a vector-backed test before the parity matrix marks
it `parity`. A row is about the responsibility, not about copying a C# file.

## Core

| C# file | C++ area (suggested) | Notes |
|---------|---------------------|-------|
| `Runtime/Core/BJTag.cs` | `include/binjson2/core/tag.hpp` | Tag bytes and typed-array element tags |
| `Runtime/Core/BJType.cs` | `include/binjson2/core/type.hpp` | Logical type identifiers |
| `Runtime/Core/BJFormatKind.cs` | `include/binjson2/core/format_kind.hpp` | Bare value / container / legacy |
| `Runtime/Core/BJVersion.cs` | `include/binjson2/core/version.hpp` | Container format version |
| `Runtime/Core/BJTime.cs` | `include/binjson2/core/time.hpp` | Timestamp constants |

## Internal

| C# file | C++ area (suggested) | Notes |
|---------|---------------------|-------|
| `Runtime/Internal/BJVarint.cs` | `src/internal/varint.hpp` | LEB128 + zigzag, header-only; test boundary, non-minimal, truncation and overflow |
| `Runtime/Internal/BJUtf8.cs` | `src/internal/utf8.hpp` | Strict validation without allocating; `binjson2.utf8` |
| `Runtime/Internal/BJHex.cs` | `src/internal/hex.hpp` | Lowercase encode, optional decode; diagnostics and test support |
| `Runtime/Internal/BJBuffer.cs` | `src/internal/buffer.hpp` | Growable/rented byte buffer |
| `Runtime/Internal/BJBufferStream.cs` | `src/internal/buffer_stream.hpp` | Stream adapter; may be unnecessary in C++ |
| `Runtime/Internal/BJHmac.cs` | `src/internal/sha256.hpp`, `hmac.hpp` | Incremental SHA-256 + HMAC; no backend dependency |
| `Runtime/Internal/XxHash64.cs` | `src/internal/xxhash64.hpp` | Incremental, seed 0, header checksum; `binjson2.xxhash64` |
| `Runtime/Internal/BJKeySetStack.cs` | `src/io/key_set_stack.hpp` | Duplicate-key detection during reads |
| `Runtime/Internal/BJThrow.cs` | `include/binjson2/core/errors.hpp` | ADR 0005: `Result<T>` for data errors, `BINJSON2_ASSERT` for misuse |
| `Runtime/Internal/AssemblyInfo.cs` | n/a | .NET-specific |

## Reading

| C# file | C++ area (suggested) | Notes |
|---------|---------------------|-------|
| `Runtime/Reading/BJReader.cs` | `include/binjson2/io/reader.hpp`, `src/io/reader.cpp` | Main streaming reader |
| `Runtime/Reading/BJReader.Dom.cs` | `src/io/reader_dom.cpp` | DOM building |
| `Runtime/Reading/BJReader.Types.cs` | merged into `src/io/reader.cpp` | Raw typed arrays, structs, blocks, extensions; typed registry wrappers are `PORT-012` |
| `Runtime/Reading/BJReadContext.cs` | state in `src/io/reader.cpp`; limits in `io/read_limits.hpp` | Path, tables, counters; registry is `PORT-012` |
| `Runtime/Reading/BJKeyMap.cs` | key table in `src/io/reader.cpp` / `writer.cpp` | Ordered table plus private slot index |

## Writing

| C# file | C++ area (suggested) | Notes |
|---------|---------------------|-------|
| `Runtime/Writing/BJWriter.cs` | `include/binjson2/io/writer.hpp`, `src/io/writer.cpp` | Main streaming writer |
| `Runtime/Writing/BJWriter.Types.cs` | merged into `src/io/writer.cpp` | Typed arrays, raw structs/blocks/extensions; typed registry wrappers are `PORT-012` |
| `Runtime/Writing/BJWriterOptions.cs` | `include/binjson2/io/writer_options.hpp` | Interning and canonical choices |
| `Runtime/Writing/BJTableWriter.cs` | key/string tables in `src/io/writer.cpp` | Ordered tables and unknown-count patching |

## DOM

| C# file | C++ area (suggested) | Notes |
|---------|---------------------|-------|
| `Runtime/Dom/BJValue.cs` | `include/binjson2/dom/value.hpp`, `src/dom/value.cpp` | Base value, equality, freeze, clone |
| `Runtime/Dom/BJObject.cs` | `include/binjson2/dom/object.hpp` | Ordered keys |
| `Runtime/Dom/BJArray.cs` | `include/binjson2/dom/array.hpp` | Ordered items |
| `Runtime/Dom/BJTypedArray.cs` | `include/binjson2/dom/typed_array.hpp` | Compact element array |
| `Runtime/Dom/BJStruct.cs` | `include/binjson2/dom/struct.hpp` | Registered struct value |
| `Runtime/Dom/BJBlock.cs` | `include/binjson2/dom/block.hpp` | Block of structs |
| `Runtime/Dom/BJExtension.cs` | `include/binjson2/dom/extension.hpp` | Extension payload |
| `Runtime/Dom/BJValueComparer.cs` | `src/dom/value_comparer.cpp` | Deep equality/ordering |
| `Runtime/Dom/BJDomReader.cs` | `src/dom/dom_reader.cpp` | Reader -> DOM builder |

## JSON text

| C# file | C++ area (suggested) | Notes |
|---------|---------------------|-------|
| `Runtime/Json/BJJson.cs` | `include/binjson2/json/json.hpp` | Parse/serialize entry points |
| `Runtime/Json/BJJsonParser.cs` | `src/json/parser.cpp` | Limits and type-aware forms |
| `Runtime/Json/BJJsonWriter.cs` | `src/json/writer.cpp` | Deterministic output |
| `Runtime/Json/BJJsonOptions.cs` | `include/binjson2/json/options.hpp` | Indent, type names, registry |

## Types

| C# file | C++ area (suggested) | Notes |
|---------|---------------------|-------|
| `Runtime/Types/BJFieldType.cs` | `include/binjson2/types/field_type.hpp` | Fixed-size field types |
| `Runtime/Types/BJStructLayout.cs` | `include/binjson2/types/struct_layout.hpp` | Ordered, packed layout |
| `Runtime/Types/BJRegisteredType.cs` | `include/binjson2/types/registry.hpp` | `RegisteredType` (struct/extension definition) |
| `Runtime/Types/BJTypeRegistry.cs` | `include/binjson2/types/registry.hpp` | Register/seal/lookup |
| `Runtime/Conversion/BJConverter.cs` | `include/binjson2/types/converter.hpp` | Extension converter contract |

## Container

| C# file | C++ area (suggested) | Notes |
|---------|---------------------|-------|
| `Runtime/Container/BJHeader.cs` | `include/binjson2/container/header.hpp`, `src/container/header.cpp` | 32-byte header, flags |
| `Runtime/Container/BJContainer.cs` | `include/binjson2/container/container.hpp`, `src/container/container.cpp` | Encode/open, verification order |
| `Runtime/Container/BJDocument.cs` | `include/binjson2/container/document.hpp`, `src/container/document.cpp` | Root, sections, raw access |
| `Runtime/Container/BJEncodeOptions.cs` | `include/binjson2/container/encode_options.hpp` | Kind, version, compression, key |
| `Runtime/Container/BJSectionsWriter.cs` | `container/container.hpp`, `src/container/document.cpp` | Named sections |
| `Runtime/Container/BJFourCC.cs` | `include/binjson2/core/fourcc.hpp` | Four-character kind |
| `Runtime/Container/BJHash.cs` | `src/container/hash.hpp` | Header hash helpers |
| `Runtime/Container/BJIntegrityKey.cs` | `include/binjson2/container/integrity_key.hpp` | HMAC key policy |

## Files

| C# file | C++ area (suggested) | Notes |
|---------|---------------------|-------|
| `Runtime/Files/BJFile.cs` | `include/binjson2/files/file.hpp`, `src/files/file.cpp` | Atomic write, backups, fallback |
| `Runtime/Files/BJFileTypes.cs` | `include/binjson2/files/file_types.hpp` | Kinds and read results |
| `Runtime/Files/IBJFileSystem.cs` | `include/binjson2/files/file_system.hpp` | Injectable file-system seam |

## Diagnostics and legacy

| C# file | C++ area (suggested) | Notes |
|---------|---------------------|-------|
| `Runtime/Diagnostics/BJSelfTest.cs` | `include/binjson2/diagnostics/self_test.hpp` | Embedded vectors + optional registry |
| `Runtime/Diagnostics/BJSelfTestVectors.cs` | generated C++ data | Generated from `spec/vectors` by a future tool |
| `Runtime/Diagnostics/BJDump.cs` | `include/binjson2/diagnostics/dump.hpp` | Hex dump and stats |
| `Runtime/Diagnostics/BJCanonical.cs` | `src/diagnostics/canonical.cpp` | Canonical text for comparisons |
| `Runtime/Legacy/BJLegacyV1.cs` | `include/binjson2/legacy/v1.hpp`, `src/legacy/v1.cpp` | Import/export v1 |

## Cross-cutting

| C# file | C++ area (suggested) | Notes |
|---------|---------------------|-------|
| `Runtime/Errors/BJErrorCode.cs` | `include/binjson2/errors.hpp` | Stable numeric codes |
| `Runtime/Errors/BJFormatException.cs` | `include/binjson2/errors.hpp` | Error payload; depends on error-model ADR |
| `Runtime/Limits/BJReadLimits.cs` | `include/binjson2/io/read_limits.hpp`, `src/io/read_limits.cpp` | Save/Pack/Trusted presets and limit checks |

## Tests

| C# test | C++ area (suggested) | Notes |
|---------|---------------------|-------|
| `VectorTests.cs` | `CPP/tests/vectors/` | Consume `spec/vectors/*.json` |
| `ReaderValidationTests.cs` | `CPP/tests/test_reader.cpp` | Error codes, limits and the invalid vectors |
| `RoundTripTests.cs` | `CPP/tests/round_trip.cpp` | Value -> bytes -> value |
| `WriterContractTests.cs` | `CPP/tests/test_writer.cpp` | Canonical choices and the 55 `values.json` cases |
| `ContainerTests.cs` | `CPP/tests/container.cpp` | Header, MAC, sections, damage |
| `FileTests.cs` | `CPP/tests/files.cpp` | Memory file system, backups |
| `DomTests.cs`, `DomBinaryTests.cs` | `CPP/tests/dom.cpp` | Tree and equality |
| `JsonTests.cs` | `CPP/tests/json.cpp` | Section 13 mapping |
| `TypedArrayTests.cs`, `TypeRegistryTests.cs` | `CPP/tests/types.cpp` | Layouts, blocks, extensions |
| `VarintTests.cs`, `KeyMapTests.cs` | `CPP/tests/primitives.cpp` | Low-level |
| `LegacyV1Tests.cs` | `CPP/tests/legacy_v1.cpp` | v1 import/export |
| `FuzzQuickTests.cs` | `CPP/tests/fuzz/` | Malformed input |
| `SelfTestTests.cs` | `CPP/tests/self_test.cpp` | Generated vectors |
| `Support/RandomDom.cs` | `CPP/tests/support/random_dom.*` | Differential harness |
| `Support/MemoryFileSystem.cs` | `CPP/tests/support/memory_file_system.*` | File tests |
| `Support/Vectors.cs` | `CPP/tests/support/vectors.*` | Vector JSON reader |

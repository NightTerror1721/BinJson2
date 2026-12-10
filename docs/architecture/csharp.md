# C# architecture

The C# library is the reference implementation. It lives in `CSharp/BinJson2/Runtime/` and
keeps a strict Unity-compatible constraint set: .NET Standard 2.1, C# 9, no unsafe code,
no package references, no engine references.

The C++ naming rules in [`cpp-style.md`](cpp-style.md) do **not** apply to the C# reference.
C# keeps its existing C#/Unity conventions: PascalCase types, methods and constants,
camelCase local variables and parameters, `_camelCase` private fields, and file names that
match the public type. The C# reference is frozen for style purposes: do not rename,
reformat or restyle it to match the C++ standard.

## Layers

```text
Errors, Limits, Core          stable vocabulary and safety limits
        |
Internal                      byte-level primitives (varint, UTF-8, HMAC, xxHash64)
        |
Reading / Writing             streaming binary reader and writer
        |
Dom / Json                    in-memory tree and text JSON
        |
Types                         registered structs, blocks, extensions
        |
Container / Files             header, checksum, MAC, sections, files
        |
Diagnostics / Legacy / Conversion
```

Dependencies point downward. `Dom` and `Json` do not depend on `Files`; `Files` uses
containers; diagnostics may use everything. `Types` is consumed by both readers and writers.

## Folder map

### `Core/`

| File | Responsibility |
|------|----------------|
| `BJTag.cs` | Tag bytes and typed-array element and type tags (spec sections 3 and 6) |
| `BJType.cs` | Logical type identifiers |
| `BJFormatKind.cs` | Distinguishes bare values, containers, legacy files |
| `BJVersion.cs` | Container format version byte |
| `BJTime.cs` | Timestamp encoding constants (spec section 8) |

### `Internal/`

| File | Responsibility |
|------|----------------|
| `BJVarint.cs` | LEB128 unsigned varints and zigzag (spec section 2) |
| `BJUtf8.cs` | UTF-8 validation and encoding helpers |
| `BJHex.cs` | Hex conversion for dumps, diagnostics and tests |
| `BJBuffer.cs`, `BJBufferStream.cs` | Rented buffer and stream adapters |
| `BJHmac.cs` | HMAC-SHA256 over the container body |
| `XxHash64.cs` | xxHash64, seed 0, used by the header |
| `BJKeySetStack.cs` | Duplicate-key detection stack |
| `BJThrow.cs` | Internal throw helpers |
| `AssemblyInfo.cs` | Assembly attributes; keep the library free of Unity references |

### `Reading/`

| File | Responsibility |
|------|----------------|
| `BJReader.cs` | Main streaming reader: values, objects, arrays, strings, binary, GUIDs, timestamps |
| `BJReader.Dom.cs` | Reads directly into DOM nodes |
| `BJReader.Types.cs` | Typed arrays, registered structs, blocks, extensions, converters |
| `BJReadContext.cs` | Per-read state: limits, path, key table, string table, registry |
| `BJKeyMap.cs` | Maps object keys to the per-document key table and back |

`BJReader` is a `ref struct`; pass it by `ref` to helper methods. It returns pooled state on
`Dispose` and enforces limits before allocation.

### `Writing/`

| File | Responsibility |
|------|----------------|
| `BJWriter.cs` | Main streaming writer for bare values |
| `BJWriter.Types.cs` | Typed arrays, structs, blocks, extensions and converters |
| `BJWriterOptions.cs` | Key interning, string interning and other writer choices |
| `BJTableWriter.cs` | Table/count patching for unknown counts |

Writers rent buffers from `ArrayPool`; `Dispose` returns them. Canonical choices are part
of the format, not an implementation detail.

### `Dom/`

| File | Responsibility |
|------|----------------|
| `BJValue.cs` | Base DOM value; equality, freezing, cloning, encode/decode |
| `BJObject.cs`, `BJArray.cs` | Mutable containers with ordered keys/items |
| `BJTypedArray.cs` | Compact typed array view |
| `BJStruct.cs`, `BJBlock.cs` | Registered struct values and blocks |
| `BJExtension.cs` | Opaque/extension payload |
| `BJValueComparer.cs` | Deep equality and comparison rules |
| `BJDomReader.cs` | Builder from the streaming reader |

### `Json/`

| File | Responsibility |
|------|----------------|
| `BJJson.cs` | Parse/serialize entry points |
| `BJJsonParser.cs` | Text JSON parser with read limits and type-aware forms |
| `BJJsonWriter.cs` | Deterministic text JSON writer |
| `BJJsonOptions.cs` | Indentation, type names, registry-aware output |

Section 13 of the format defines the mapping; JSON is not allowed to lose integer width,
float width or registered-type identity.

### `Types/`

| File | Responsibility |
|------|----------------|
| `BJFieldType.cs` | Field types and fixed sizes for registered structs |
| `BJStructLayout.cs` | Ordered, packed, little-endian field layout |
| `BJRegisteredType.cs` | A registered struct or extension definition |
| `BJTypeRegistry.cs` | Registration, sealing, lookup; immutable after `Seal()` |

The registry is application-supplied. A sealed registry is safe to share between threads.

### `Container/`

| File | Responsibility |
|------|----------------|
| `BJHeader.cs` | 32-byte header, flags and parsing (spec section 9.1) |
| `BJContainer.cs` | Encode/open a container, checksum/MAC verification order |
| `BJDocument.cs` | Opened container: root, sections, raw access |
| `BJEncodeOptions.cs` | Kind, content version, compression, integrity key |
| `BJSectionsWriter.cs` | Named sections, each an independent root |
| `BJFourCC.cs` | Four-character container kind |
| `BJHash.cs` | Header hash helpers |
| `BJIntegrityKey.cs` | 32-byte HMAC key and key-required policy |

### `Files/`

| File | Responsibility |
|------|----------------|
| `BJFile.cs` | Atomic writes, rotating backups, fallback reads, `ReadAny` |
| `BJFileTypes.cs` | File kinds and read results |
| `IBJFileSystem.cs` | Testable file-system abstraction |

`BJFile` does not serialize writers: one file, one writer at a time.

### `Diagnostics/`

| File | Responsibility |
|------|----------------|
| `BJSelfTest.cs` | Runs the embedded vectors and optional application registry |
| `BJSelfTestVectors.cs` | Generated from `spec/vectors/` by `tools/gen_selftest.py` |
| `BJDump.cs` | Annotated hex dump and statistics |
| `BJCanonical.cs` | Canonical text used by self-test comparisons |

Never hand-edit `BJSelfTestVectors.cs` or `BJCanonical`'s notation contract.

### `Legacy/`

`BJLegacyV1.cs` imports the old BinJson v1 format and exports for the transition period
(spec section 14). It does not use the old game classes.

### `Conversion/`

`BJConverter.cs` and the generic converter contract turn an application type into an
independent BinJson root and back.

### `Errors/` and `Limits/`

* `BJErrorCode.cs` — stable error codes (spec section 12).
* `BJFormatException.cs` — one exception type with code, limit, offset and path.
* `BJReadLimits.cs` — every reader limit (spec section 11), with presets.

Wrong call order in the streaming API throws `InvalidOperationException`; malformed data
throws `BJFormatException`.

## Test architecture

`CSharp/BinJson2.Tests/` is a sibling NUnit project:

* one test file per concern (`VectorTests`, `RoundTripTests`, `ReaderValidationTests`,
  `ContainerTests`, `TypeRegistryTests`, `TypedArrayTests`, `FileTests`, `JsonTests`,
  `DomTests`, `LegacyV1Tests`, `KeyMapTests`, `VarintTests`, `PoolBalanceTests`,
  `WriterContractTests`, `IndependenceTests`, `FuzzQuickTests`, `SelfTestTests`);
* `Support/` contains a memory file system, a random DOM generator, a small JSON reader for
  the vectors, and the vector loader.

The vector loader finds `spec/vectors` in this order: `BINJSON2_VECTORS`, a `vectors/`
folder copied next to the test assembly, then ancestors of the test directory. Unity tests
fall through to the repository layout.

## Invariants to preserve

* No allocation based on an unverified length or count.
* No `unsafe`.
* No engine or package reference in the library assembly.
* Canonical writer output is deterministic and matches the vectors.
* Reader check order and error codes are observable behaviour.
* Generated files are never edited by hand.
* Unity `.meta` files are not tracked; Unity generates them on import.

# 0015 — Legacy BinJson v1 import and transition export

* Status: accepted
* Date: 2026-12-12
* Owners: `cpp-porter` (proposal), coordinator (approval)
* Affects: C++ API (`binjson2::legacy`), `container::detectFormat`, `files::readAny`
* Answers: nothing open; implements `spec/FORMAT.md` section 14 in C++
* Depends on: [0005](0005-cpp-error-model.md), [0006](0006-cpp-api-and-ownership.md),
  [0008](0008-dom-storage.md), [0009](0009-text-json-api.md), [0011](0011-file-system-seam.md)
* Implementation: [`CPP/include/binjson2/legacy/v1.hpp`](../../CPP/include/binjson2/legacy/v1.hpp),
  [`CPP/src/legacy/v1.cpp`](../../CPP/src/legacy/v1.cpp),
  [`CPP/tests/test_legacy.cpp`](../../CPP/tests/test_legacy.cpp)

## Context

BinJson v1 is the format shipped before BinJson 2. `spec/FORMAT.md` section 14 makes it a
normative, read-only compatibility contract: a byte sequence whose first byte is in `00`…`10`
is a v1 document. `BJLegacyV1` reads it with the BinJson 2 read limits and writes it for the
transition period (save conversion). `BJContainer.Detect` uses `BJLegacyV1.IsLegacy` and
`BJFile.ReadAny` dispatches to `BJLegacyV1.Import`, so a caller can open either format without
knowing which one it holds.

The C++ port already detects v1 (`FormatKind::LegacyV1`, `container::detectFormat`) and rejects
a v1 file in `files::readAny` with `FileError::Kind::Unsupported` until `PORT-014`. There are no
v1 vectors in `spec/vectors/` (the format is frozen and its oracle is the C# implementation plus
`LegacyV1Tests`), so the C++ implementation must be a direct behavioural port and is verified by
the `LegacyV1Tests` equivalents, a local differential against the C# reference and the C# suite.

Section 14 fixes the mapping but not the API shape, the C++ error surface or how the DOM
temporarily exposes guid text and tree depth. Those are the decisions this ADR records.

## Decision

### 1. Module, namespace and API

* Header `CPP/include/binjson2/legacy/v1.hpp`, implementation `CPP/src/legacy/v1.cpp`.
* Namespace `binjson2::legacy` (a module namespace, as the style guide allows), so generic names
  such as `import` do not enter `binjson2`:

```cpp
[[nodiscard]] bool isLegacy(Bytes data) noexcept;
[[nodiscard]] Result<Value> import(Bytes data, ReadLimits limits = {},
                                   Int32* duplicateKeys = nullptr);
[[nodiscard]] Result<ByteVector> exportValue(const Value& value);
```

* `isLegacy` is `!data.empty() && data[0] <= 0x10` (the C# `BJLegacyV1.IsLegacy`).
  `container::detectFormat` calls it instead of keeping a second copy of the `0x10` rule.
* The importer is a private `Importer` class in `src/legacy/v1.cpp` with the ADR 0005 sticky
  `std::optional<Error>` and `bool` internals, so the C++ statement sequence is the C# sequence
  and the first failing check wins with its own offset.
* `duplicateKeys` is an out pointer, the C++ shape of the C# `out int`; it is written only on
  success. `nullptr` skips nothing internally (the counter is one increment per duplicate).

### 2. Detection and the `ReadAny` branch

* `detectFormat` returns `FormatKind::Container` for a `BJ2\0` magic, `FormatKind::LegacyV1`
  when `legacy::isLegacy(head)`, otherwise `FormatKind::Unknown` — the C# `Detect` order.
* `files::readAny` keeps its C# pre-check for a v1 file: the file size against
  `MaxDecodedBytes` and against `Int32::Max - 64`, reported as `LimitExceeded`/`DecodedBytes`
  at 0 with path `$` and the message "Legacy file of N bytes over the limit of M." **before**
  the file is loaded. It then reads the whole file and returns `legacy::import(bytes, limits)`.
  The `FileError::Kind::Unsupported` branch and its message are removed.
* A container that carries the `Sections` flag stays a documented precondition of `readAny`
  (the C# `ReadRoot` on a sectioned document is an `InvalidOperationException`): the C++ assert
  is unchanged. There is no async variant (ADR 0011).

### 3. Import mapping (`spec/FORMAT.md` section 14, `BJLegacyV1.Importer`)

| Type byte | v1 payload | DOM result |
|-----------|------------|------------|
| `00` / `01` / `02` | — | null / false / true |
| `03`..`06` | Int8/16/32/64, little-endian | integer, Int64 kind |
| `07`..`09` | UInt8/16/32, little-endian | integer, Int64 kind |
| `0A` | UInt64 | `Value::uint64` |
| `0B` / `0C` | f32 / f64 bits | `Value::float32Bits` / `Value::float64Bits` (width kept) |
| `0D` | Int32 length + UTF-8 | string |
| `0E` | Int32 count + values | array |
| `0F` | Int32 count + (key text, value) | object |
| `10` | Int32 length + bytes | binary |

* A length or count `<= 0` means empty (v1 wrote negative counts). The Int32 is still consumed
  first; the value is then empty without reading further bytes.
* Object keys are the v1 string payload without a type byte (Int32 length + UTF-8). They are
  read into a `StringView` over the input and copied once into the object field.
* Duplicate keys: `tryAdd`; on failure `set` replaces the value in place, so the last value wins
  at the position of the first, and one counter increments (the C# `Dictionary` behaviour).
* The root is read at depth 1 and must consume the input exactly (`TrailingBytes`).
* Limits, exactly as C#:

| Limit | Applies to | Limit kind |
|-------|-----------|------------|
| `MaxDecodedBytes` | the whole input, before parsing | `DecodedBytes` |
| `MaxDepth` | array/object nesting, checked at the container's tag | `Depth` |
| `MaxStringBytes` | strings and object keys | `StringBytes` |
| `MaxBinaryBytes` | binary payloads | `BinaryBytes` |
| `MaxContainerCount` | array/object counts | `ContainerCount` |
| `MaxNodes` | every value, including the root | `Nodes` |

  `MaxKeys`, `MaxStrings` and `MaxSections` do not apply: v1 has no key/string tables and no
  sections. Every length and count is checked against the bytes left **before** allocation:
  arrays require at least one byte per element and objects at least five (4-byte key length +
  type byte), so a forged count is `Truncated`, never a large allocation.
* UTF-8: strings and keys are validated when `ReadLimits::validateUtf8()` is on and invalid
  bytes are `InvalidUtf8`; with validation off the port keeps the raw bytes, the documented
  `Q-009` divergence (C# decodes with U+FFFD replacement).

### 4. Import errors: codes, offsets and messages

The C# messages are reproduced verbatim so a differential can compare them; the offset is the
value's start for every check except the ones noted.

| Check | Code | Limit | Offset | Message |
|-------|------|-------|--------|---------|
| empty input | `Truncated` | — | 0 | `Empty legacy document.` |
| first byte over `0x10` | `LegacyFormat` | — | 0 | `First byte 0xXX is not a legacy BinJson type.` |
| input over `MaxDecodedBytes` | `LimitExceeded` | `DecodedBytes` | 0 | `Legacy document of N bytes over the limit.` |
| over `MaxNodes` | `LimitExceeded` | `Nodes` | value start | `More than N values.` |
| type byte outside the table | `BadTag` | — | value start | `Unknown legacy type 0xXX.` |
| depth over `MaxDepth` | `LimitExceeded` | `Depth` | container start | `Nesting deeper than N.` |
| string/key over `MaxStringBytes` | `LimitExceeded` | `StringBytes` | length start | `String of N bytes, the limit is M.` |
| binary over `MaxBinaryBytes` | `LimitExceeded` | `BinaryBytes` | value start | `Binary of N bytes, the limit is M.` |
| count over `MaxContainerCount` | `LimitExceeded` | `ContainerCount` | container start | `N entries, the limit is M.` |
| length beyond the bytes left | `Truncated` | — | length start | `String of N bytes, only K left.` |
| count beyond the minimum bytes | `Truncated` | — | container start | `N entries declared, only K bytes left.` |
| fixed payload cut | `Truncated` | — | value start | `Legacy value cut by the end of the data.` |
| invalid UTF-8 | `InvalidUtf8` | — | first string byte | `Invalid UTF-8 in a legacy string.` |
| bytes after the root | `TrailingBytes` | — | root end | `K bytes after the root value.` |

`0xXX` is the upper-case two-digit hex of the byte (the C# `ToString("X2")`). The empty and
non-legacy errors have no path (the C# constructor default) and the `DecodedBytes` limit error
has an empty path; `readAny` uses `$` for its own pre-check, exactly like the C# `BJFile.ReadAny`.

### 5. Export mapping (`BJLegacyV1.ExportValue`, transition only)

| DOM value | v1 bytes |
|-----------|----------|
| null / bool | `00` / `01` or `02` |
| integer, Int64 kind, in `[Int32::min, Int32::max]` | `05` + Int32 |
| integer, Int64 kind, outside that range | `06` + Int64 |
| integer, UInt64 kind | `0A` + UInt64 |
| float32 / float64 | `0B` + 4 bytes / `0C` + 8 bytes |
| timestamp | `06` + Int64 milliseconds |
| string | `0D` + Int32 length + UTF-8 |
| guid | `0D` + Int32 length + the .NET `D` text |
| binary | `10` + Int32 length + bytes |
| array / object | `0E`/`0F` + Int32 count + values (keys written in full) |
| typed array | its normal array (`0E` …), same depth |
| known struct | its object (`0F` …), same depth |
| known block | its array of objects (`0E` …), same depth |
| opaque struct / block | its binary payload (`10` …) |
| extension with a converter | its payload value at `depth + ExtensionDepthCost`, or its binary payload when the payload does not decode |
| any other extension | its binary payload |

* Lengths and counts are Int32. A DOM container larger than `Int32::max` elements cannot exist
  in memory in practice; it is a precondition (`BINJSON2_ASSERT`), not a data error.
* Guid text is the .NET `D` form. The formatter moves from the JSON module to the shared
  internal `src/internal/guid_text.*` so both callers use one implementation; the text JSON
  behaviour is unchanged.
* `exportValue` takes no limits: the reference exporter has none, and v1 is a transition tool.
* The depth rule is the C# `BJValueComparer.CheckDepth`: no tree deeper than
  `MaxTreeDepth = 1000`, and each nested extension payload costs `ExtensionDepthCost = 31`
  levels, checked at the extension before recursion. A deeper, cyclic or self-containing tree
  is the C# `InvalidOperationException` family and is a documented precondition: assert in
  debug builds, undefined in release (ADR 0005 section 7). The traversal recurses on the C
  stack, exactly like `deepClone`, `encodeValue` and `serializeJson` (ADR 0008): the limit is
  the contract, not a stack guarantee, and trees read through `ReadLimits` stay far below it in
  practice (Pack and Save are 64 levels).
* `exportValue` returns `Result<ByteVector>` for the uniform boundary. Its only failure is a
  registered struct or block whose type cannot be expanded (the C# exporter throws a
  `BJFormatException` there); a well-formed DOM always exports. The payload-decode failure of
  an extension is **not** an error: the exporter falls back to binary exactly where C# catches
  the exception.

## Consequences

* `readAny` opens both file formats and no longer reports `Unsupported`; the parity matrix can
  mark legacy v1 as ported (`qa-parity` owns the update).
* v1 exposes no new public type beyond three functions; the importer and exporter are private.
* A legacy save of 80 712 bytes (the reference corpus maximum, section 11) imports with the
  same limits as a v2 document; v1 object keys use full-string reads and a linear duplicate scan,
  which is enough for the corpus (largest object 672 entries) and keeps the DOM's no-index
  decision (ADR 0008).
* `Q-009` (validation off) applies to v1 strings too; no new decision.
* No v2 byte, validation order, limit or error code changes. `spec/FORMAT.md` section 14 was
  already normative; this ADR adds no format rule.

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| Put `import`/`exportValue` in `binjson2` | Generic names (`import`) would join the core namespace although v1 is a transition-only module; `binjson2::legacy` keeps the boundary visible. |
| Return the duplicate count by value (`struct ImportResult`) | A pointer is the direct shape of the C# `out` parameter and keeps the common call (`import(data)`) free of an unused aggregate. |
| Keep the `0x10` legacy rule in `detectFormat` | A second copy of the v1 type table is a divergence waiting to happen; C# calls `IsLegacy` for the same reason. |
| Make the exporter `void` | Expanding a registered type returns a `Result` in the DOM API; a `Result` boundary reports it without an exception and matches ADR 0005. Proof that it always succeeds would need a second check of `type()` before every call. |
| Throw or assert on a payload that does not decode | C# catches and writes the binary payload; changing the bytes to gain symmetry would be a format divergence. |
| A separate guid-text formatter in the legacy module | The .NET `D` spelling already exists for text JSON; one internal formatter keeps it single-sourced. |
| Import lazily / stream v1 values | The DOM is the only consumer (`readAny` returns a tree) and v1 is a transition tool; a streaming importer would add a second traversal for no current use. |

## Verification

* `binjson2.legacy` (25th CTest target): every v1 type, duplicate keys, non-positive lengths,
  every error code/limit/offset of the message table above, malformed and fuzzed input that only
  ever reports a format error, export → import through `Lossy`, the Int32-when-it-fits rule, the
  extended-type mappings, the depth constants, `readAny` on both formats, `detect` on v1, v2 and
  foreign files and the sectioned precondition.
* `binjson2.files` is updated: the v1 `Unsupported` assertions become imported-value assertions
  (including the non-ASCII path case).
* A temporary C# ↔ C++ differential (crafted byte corpora, random DOM exports in both
  directions and `readAny` on the same files) is run from the git-ignored `CPP/build/` tree and
  deleted afterwards; it is not part of the suite.
* Full CTest (25/25) on GCC 15.2 and MSVC in Debug and Release, warning-clean; MSVC ASan and
  GCC `-fno-rtti` where cheap. C# stays 557 passed, 2 skipped.

## Review note

Proposed by `cpp-porter` on 2026-12-12 and accepted by the coordinator the same day after the
independent `qa-parity` verification (10,655 import, 530 export and 24 `readAny` cases, 0
mismatches; MSVC ASan and GCC `-fno-rtti` 25/25). The review added the instrumented
`readAny` size-before-body test and updated the evidence counts; no implementation change was
needed. `Q-009` remains the only documented DOM divergence (raw bytes vs U+FFFD when UTF-8
validation is off).

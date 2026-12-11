# 0014 — Diagnostics: canonical text, transcode and the annotated dump

* Status: accepted
* Date: 2026-12-11
* Owners: `cpp-porter` (proposal), coordinator (approval)
* Affects: C++ API (`CPP/include/binjson2/diagnostics/`, `src/diagnostics/`, the
  `binjson2.diagnostics` CTest target); no format change
* Answers: the diagnostics surface of `PORT-013a` (the C# `BJCanonical` and `BJDump`)
* Depends on: [ADR 0004](0004-cpp-architecture.md), [ADR 0005](0005-cpp-error-model.md),
  [ADR 0006](0006-cpp-api-and-ownership.md), [ADR 0008](0008-dom-storage.md),
  [ADR 0009](0009-text-json-api.md)
* Implementation: [`CPP/include/binjson2/diagnostics/canonical.hpp`](../../CPP/include/binjson2/diagnostics/canonical.hpp),
  [`CPP/include/binjson2/diagnostics/dump.hpp`](../../CPP/include/binjson2/diagnostics/dump.hpp),
  [`CPP/src/diagnostics/canonical.cpp`](../../CPP/src/diagnostics/canonical.cpp),
  [`CPP/src/diagnostics/dump.cpp`](../../CPP/src/diagnostics/dump.cpp),
  [`CPP/tests/test_diagnostics.cpp`](../../CPP/tests/test_diagnostics.cpp)

## Context

The C# reference ships a diagnostics layer that the tools, the self-test and the tests use:

* `BJCanonical.Dump` — the canonical text of one value (the notation of
  `tools/gen_selftest.py`), used to compare a decoder or an encoder byte for byte.
* `BJCanonical.Transcode` — a value-by-value copy from a `BJReader` to a `BJWriter`, used to
  prove the reader and the writer agree.
* `BJDump.Annotate` — a commented hex dump, one line per value and key, with the JSON path.
* `BJDump.Measure` / `BJStats` — byte counts per category and a fixed-width summary.

These are read-only views: they add no byte, no validation order, no limit and no error code.
The canonical text and the dump text are nevertheless compared verbatim between the two
implementations (the C# tests, `qa-parity` and the self-test do it), so the spelling is part of
the observable behaviour even though it is not part of the wire format.

The C++ port already has everything they need: the streaming `Reader`/`Writer`, the `Value` DOM
with `readValue`/`writeValue`, `serializeJson`, and the internal hex, varint and path helpers.
`PORT-013b` adds the self-test that embeds the generated vectors; this ADR covers only the text
layer.

One C# detail cannot be copied literally, and the other must be guarded in both languages:

1. `BJDump` asks the reader for `CurrentPath`. The C++ reader does not expose its open frames,
   and it must not grow a diagnostics-only accessor on the hot path. The dump therefore tracks
   the path in its own recursion.
2. `BJDump.Measure` reads the key-definition bit at `data[keyStart]` before `ReadKey` for every
   object field. A count that overruns the data leaves no key byte, so the index must be guarded
   or a truncated document faults instead of reporting the reader's `Truncated` error. The C#
   reference was fixed with the same guard (`BJDump.MeasureValue` plus
   `DumpTests.MeasureReportsATruncatedKeyInsteadOfIndexOutOfRange`); both implementations now
   report the reader's `Truncated` for that input.

`spec/FORMAT.md` sections 3–8 and 10–13 define the values; the diagnostics add no rule.

## Decision

### 1. Canonical text

`canonicalDump` writes exactly the notation of `tools/gen_selftest.py` and `BJCanonical.Dump`:

| Value | Text |
|-------|------|
| null | `null` |
| bool | `true` / `false` |
| integer | `i:<decimal>` (`<decimal>` is the unsigned value for tag `04`) |
| float32 | `f:<8 hex>` — the 4 IEEE bits, little-endian |
| float64 | `d:<16 hex>` — the 8 IEEE bits, little-endian |
| string | `s:<utf8 hex>` (definitions and references resolved) |
| binary | `b:<hex>` |
| guid | `g:<guid D lowercase>` |
| timestamp | `t:<milliseconds>` |
| array | `[v,v,...]` |
| object | `{<key utf8 hex>=v,...}` in encoded order |
| typed array | `ta:<element type>[e,...]` with `true`/`false`, `i:`, `f:`, `d:`, `s:`, `g:` elements |
| struct | `st:<id>:<record hex>` (raw, whether or not the type is known) |
| block | `bl:<id>:<record size>:<count>:<record hex>` (raw) |
| extension | `ex:<id>:<payload hex>` (raw) |

No separator or newline is written, and `TrailingBytes` after the root is an error, like
`BJCanonical.Dump`. The element type names are the section 6 spellings from
`elementTypeName`. A float32 read through tag `07` prints its converted 32-bit bits, so the same
float has the same text whichever valid encoding it came from.

API:

```cpp
[[nodiscard]] Result<String> canonicalDump(Bytes data, ReadLimits limits = {},
                                           const TypeRegistry* types = nullptr);
```

The dump is a data read, so it returns `Result<String>` with the reader's first error
(ADR 0005), including the code, the limit kind and the offset. `types` only tightens raw
struct/block size checks and never changes the text.

### 2. Transcode

```cpp
[[nodiscard]] Status transcode(Reader& reader, Writer& writer, bool unknownCounts = false);
```

Copies the next value through the public entry points, so no canonical choice is duplicated:

* null, bool, integers (tag `04` uses `readUInt64`/`writeUInt64`), floats
  (`readFloat32Bits`/`readFloat64Bits` then `writeFloat32`/`writeFloat64`), strings
  (`readStringView`/`writeString`, so definitions and references resolve), binary, guid and
  timestamp;
* arrays and objects: `beginArray`/`beginObject` give the count, and `unknownCounts` chooses
  `writer.beginArray()`/`beginObject()` (the unknown-count header, section 12.1) instead;
* typed arrays, structs, blocks and extensions: `readValue` then `writeValue`, which keeps the
  raw payload and the DOM writer's exact registry checks. The C# reference does the same
  (`w.WriteValue(r.ReadValue())`), so no typed-array or registered-type rule is restated.

It returns the reader's error, or success; the writer never reports a data error (ADR 0005
section 8). `finish()` stays the caller's step, exactly like the C# call site.

### 3. Annotated dump

`annotate(data, maxBytes, limits, types)` never fails: a data error is appended as a final
`ERROR <Error::to_string()>` line, and the caller can log the text as-is.

Line shape, byte for byte the C# `BJDump.Line`:

```text
<offset x6><2 spaces><up to 16 bytes, two lower-case hex digits and a space each, then U+2026
when cut><padding to 50 columns><2 spaces per depth, capped at 20><description>[   <path>]\n
```

* `offset` is the value's start; the byte column is `min(end - start, 16)` bytes, U+2026
  (`e2 80 a6`) when more bytes follow, and the whole column is padded to 50 **characters** (the
  ellipsis counts as one, not as its three UTF-8 bytes).
* `depth` is the number of enclosing containers (a root scalar is 0) for a value line and one
  more for a key line, exactly `BJReader.Depth`.
* descriptions: `array[N]`, `object{N}`, `key def "<key>"` / `key ref "<key>"` (the key escaped
  like the C# `Quote`), and `<kind> <summary>` for every other value.
* `<kind>` is `string def`, `string ref`, `float32` (tags `05` and `07`), `float64`, otherwise
  the logical type in lower case (`null`, `bool`, `integer`, `float`, `string`, `binary`,
  `typedarray`, `struct`, `block`, `extension`, `guid`, `timestamp`).
* `<summary>` is `name[count]` for a typed array, `type N, C records of S bytes` for a block,
  `N bytes` for binary, and otherwise the compact JSON of `serializeJson` with
  `NonFinite::AsString`. A summary longer than 60 UTF-16 code units is cut to 57 and `...`
  appended; a cut through a surrogate pair leaves the replacement character, like .NET encoding
  a lone surrogate.
* `<path>` is `$`, `$.name`, `$[3]`, `$["key with spaces"]`; ASCII identifier keys are bare and
  every other key is quoted with the same escaping. The path is omitted for key lines.

`maxBytes` stops before a value whose start is at or past it, appending
`U+2026 <N> more bytes\n` (N is the bytes left). After the root, bytes that follow produce
`ERROR TrailingBytes: <N> bytes after the root value\n`, like the C# reader's `Finish`.

The path is tracked by the dump recursion (`std::vector` of index/key segments) and formatted by
the same `detail::appendPathKey` the reader uses for `Error::path`, so the two spellings cannot
drift. The reader's path classification is ASCII-only (documented in `io/reader.hpp`); a key
whose first character is a non-ASCII letter is quoted instead of dotted, which is the only
possible difference from `char.IsLetter` in the C# path text. It affects the `(path)` part of an
error message only, never a code, limit, offset or canonical byte.

### 4. Statistics

`Stats` mirrors the C# `BJStats` public surface: `totalBytes`, `values`, `maxDepth`, `keyBytes`,
`keyDefinitions`, `keyReferences`, `stringBytes`, `stringDefinitions`, `stringReferences`,
`numberBytes`, `containerBytes`, `binaryBytes`, `typedArrayBytes`, `registeredBytes`,
`otherBytes`, and `count(Value::Kind)` for the 14 logical types. The per-kind counters stay
private, like the C# `_counts` array.

`measure(data, limits, types)` returns `Result<Stats>`; a bad input is the reader's error.
`totalBytes` is the whole input, like `BJStats { TotalBytes = data.Length }`, and the eight byte
categories sum to it for any accepted value (every byte belongs to exactly one category:
container header, key, string, number, binary, typed array, registered or other).

`to_string()` is the exact C# layout:

```text
<N> bytes, <V> values, depth <D>\n
  keys         <bytes> B <share>% (<definitions> defined, <references> referenced)\n
  strings      <bytes> B <share>% (<strings>, <definitions> interned, <references> references)\n
  numbers      <bytes> B <share>% (<integers> integers, <floats> floats)\n
  containers   <bytes> B <share>% (<arrays> arrays, <objects> objects)\n
  binary       <bytes> B <share>%\n
  typed arrays <bytes> B <share>% (<typed arrays>)\n
  registered   <bytes> B <share>% (<structs> structs, <blocks> blocks, <extensions> extensions)\n
  other        <bytes> B <share>% (null, bool, guid, timestamp)
```

The category name is padded right to 13 columns, the byte count left to 10, the share is
`100.0 * bytes / total` with one fraction digit and left-padded to 5, and there is no trailing
newline after the last line. Key and string definitions/references are counted by tag
(`& 1` for keys, `StringDef`/`StringRef` for strings), exactly like C#.

The share rounds like .NET's `ToString("0.0", InvariantCulture)`, which rounds a midpoint away
from zero, not to even: one byte of sixteen is exactly 6.25 and prints `6.3`, 10 of 32 is 31.25
and prints `31.3`, while an exact half such as 20 of 32 (62.5) stays `62.5`. C++ reads twenty
fraction digits of the exact double and rounds on the second fraction digit; the resolution is
well below the ulp of the smallest midpoint that can occur (0.05, ulp 7e-18), so the result is
the reference's. Both midpoints are regressions in `binjson2.diagnostics`.

### 5. A truncated key byte

Before reading the key-definition bit, both walks check `keyStart < data.Length` /
`keyStart < data.size()`. A count that overruns the data therefore reports the reader's
`Truncated` error (the same error `annotate` already produces) instead of reading past the
buffer; the reference has the same guard and the `DumpTests` regression. No accepted input is
affected, and the two implementations agree on malformed input as well.

### 6. Placement

`include/binjson2/diagnostics/{canonical,dump}.hpp` declare the API; `src/diagnostics/` holds
the implementations and is compiled into the `binjson2` target. The path helper moves to
`src/internal/json_path.hpp` (shared with `src/io/reader.cpp`) and the tag/token classification
moves to `src/internal/tags.hpp` (shared with the reader's `TypeMismatch` detail), so neither is
restated. The CTest target is `binjson2.diagnostics` (`tests/test_diagnostics.cpp`).

## Consequences

* Canonical text, dump text and statistics are available in C++ with no exception channel and no
  new error code; every malformed input reports the reader's own code, limit and offset.
* The dump tracks its own path, so no diagnostics-only accessor is added to `Reader` and the
  zero-copy hot path stays untouched.
* `measure` never reads outside the buffer, and this is no longer a divergence: the reference
  has the same guard and a test, so both report `Truncated` for a count that overruns the data.
* The canonical text is the shared oracle for `PORT-013b`'s embedded self-test and for future
  differentials; it is not a format and is never parsed by the library.
* The parity matrix needs a `diagnostics/` row and a `binjson2.diagnostics` row (owned by
  `qa-parity`).
* Diagnostics allocate the output string and, for the dump, the DOM of each annotated value.
  Both are debugging/tooling paths (ADR 0006/0008); no format hot path changes.

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| Add `Reader::currentPath()` and copy the C# dump literally | It exposes the open-frame stack (a diagnostics concern) on the zero-copy reader and would be maintained by every future reader change. Tracking the path in the dump recursion is local, allocation-light and uses the same key formatter, so the text cannot drift. |
| Return `Result<String>` from `annotate` | The C# contract is "never throws, an error ends the dump with an ERROR line"; tools that print a dump want the text either way. `measure` keeps the `Result` because its result is data, not text. |
| Re-encode typed arrays, structs and blocks from their bytes in `transcode` | It would restate the section 6/7.1 encoding rules. `readValue` + `writeValue` already preserve them through the public writer, exactly like the C# fallback. |
| Read the value into a DOM and format the canonical text from it | The streaming canonical text must report the reader's own first error at its exact offset; a DOM read plus a second traversal would duplicate the walk and still need the tag. The direct `Reader` calls keep one pass and one error source. |
| Count UTF-8 bytes instead of UTF-16 units for the 60-column summary | The C# column budget is `string.Length`; on a non-ASCII summary the cut would differ. Counting units (with the replacement character for a split surrogate) keeps the text identical. |
| Keep the unguarded `data[keyStart]` in `measure` | It reads outside a valid but truncated buffer. The port must never do that; the C# reference adopted the same guard, so both report the reader's `Truncated` error. |
| Pad the hex column by its UTF-8 byte length | The ellipsis is three UTF-8 bytes but one column; padding by length puts the description one column too far left whenever a value is cut. The differential caught exactly this before review. |

## Verification

`binjson2.diagnostics` is the twenty-fourth CTest target. It checks, without pasting format
bytes into the source:

* all 55 `values.json` canonical texts, with and without the vector registry, against an
  independent canonical-text oracle built from the typed notation (the same function
  `tools/gen_selftest.py` implements);
* all six `containers.json` documents: four bodies and four sections;
* all 27 value-root `invalid.json` cases: `canonicalDump` reports the same code, limit and
  offset as the reader's `skipValue` path;
* the transcode of every value vector with known and unknown counts (byte-identical, including
  the interned `intern` vector re-encoded with and without interning), typed arrays and
  registered types through the DOM fallback, and trailing bytes;
* exact `annotate` text for small constructed values (object, key definitions and references,
  floats, strings, typed array, struct, block, extension, guid, timestamp, binary), the
  `maxBytes` cut, the `ERROR` line for truncated and reserved input and the trailing-bytes line;
* exact `Stats::to_string()` text and column/shares for known values, including the two
  share-rounding midpoints (6.25 -> `6.3` for 1 of 16 bytes, 31.25 -> `31.3` for 10 of 32, with
  62.5 staying `62.5`), plus the `totalBytes` = sum-of-categories invariant over all 55 values
  and the reader error over all 27 invalid cases;
* a scratch C#/C++ differential (not committed) — the independent verification's final run
  covers **1,213 inputs × 10 observations and is identical except the documented non-ASCII
  error-path text (4 fields in 2 documents); no crashes**. The observations are the canonical
  text (plain and with the vector registry), the annotated dump (default `maxBytes`,
  `maxBytes = 5` and with the vector registry), `Stats::to_string()` (plain and with the vector
  registry) and the transcode bytes (known counts, unknown counts and interning). The C++ port's
  own re-run after the rounding fix (1,277 inputs × 10 observations, ASCII-only keys, so no
  non-ASCII path text) is identical in all 12,770 observations. The differential found the
  hex-column padding defect (the ellipsis is three UTF-8 bytes but one column) and the
  share-rounding midpoint before review; both are fixed and covered by the tests above.

Results: the C++ suite is **24/24** in Debug and Release on GCC 15.2 and MSVC 19.5x,
warning-free, and 24/24 under MSVC AddressSanitizer and a GCC `-fno-rtti` build. The C# suite is
unchanged at **557 passed, 2 skipped**. No format byte, validation order, limit or error code
changed (sections 3–8, 10–13); the diagnostics are read-side text only.

## Review note

Proposed by `cpp-porter` on 2026-12-11 and accepted by the coordinator on 2026-12-12 after the
independent `qa-parity` verification and one focused re-check. The review caught and fixed the
`Stats` share rounding (half away from zero, not half to even) and the C# `BJDump.Measure`
truncated-key crash (`BUG-001`); the diagnostics text is now identical except the documented
non-ASCII error-path spelling. The `Self-test` row remains `PORT-013b`.

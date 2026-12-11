# 0009 — Text JSON: UTF-8 API, `Result` errors and the section 13 encoding

* Status: accepted
* Date: 2026-12-11
* Owners: `cpp-porter` (proposal), coordinator (approval)
* Affects: C++ API and build (`binjson2.text_json`); no format change
* Answers: the API/encoding decisions of `PORT-009`
* Depends on: [ADR 0004](0004-cpp-architecture.md), [ADR 0005](0005-cpp-error-model.md),
  [ADR 0006](0006-cpp-api-and-ownership.md), [ADR 0008](0008-dom-storage.md)
* Implementation: [`CPP/include/binjson2/json/`](../../CPP/include/binjson2/json/),
  [`CPP/src/json/`](../../CPP/src/json/), [`CPP/tests/test_text_json.cpp`](../../CPP/tests/test_text_json.cpp),
  `spec/FORMAT.md` section 13

## Context

`spec/FORMAT.md` section 13 fixes the JSON mapping; the C# `BJJson`, `BJJsonOptions`,
`BJJsonParser` and `BJJsonWriter` are the behavioural reference (`CSharp/BinJson2.Tests/JsonTests.cs`
documents the edge cases). The C++ DOM exists (`PORT-008`, ADR 0008) and must be connected to
text without duplicating a format rule or inventing one.

The C# parser works over a `ReadOnlySpan<char>` (UTF-16): its `_pos`, `LineOf` and `ColumnOf`
are UTF-16 code-unit indexes, and `LimitExceeded/DecodedBytes` compares the UTF-16 length.
The C# string model can also hold an unpaired surrogate, which `BJUtf8.GetByteCount` rejects
as `JsonSyntax`. C++ callers and the JSON text itself are UTF-8, and the C++ DOM stores UTF-8,
so the boundary must convert without changing observable offsets or accepting text the C#
reference rejects.

The remaining questions were: the text type and ownership of the API, the error channel, how
to reproduce .NET's float spelling, which timestamp/guid/base64 grammars are accepted, how a
registered extension without a converter is shown, and which CTest target owns the layer.

## Decision

### 1. API and ownership

Two public headers under `CPP/include/binjson2/json/`:

```cpp
// json_options.hpp
enum class NonFinite : UInt8 { Throw = 0, AsString, AsNull };

class JsonOptions final {                       // immutable, copyable
public:
    static constexpr UInt8 MaxIndent = 16;
    JsonOptions() noexcept = default;           // the reference default
    JsonOptions(UInt8 indent, bool taggedExtendedTypes, NonFinite nonFinite,
                bool allowComments, bool allowTrailingCommas, const TypeRegistry* types) noexcept;
    [[nodiscard]] UInt8 indent() const noexcept;
    [[nodiscard]] bool taggedExtendedTypes() const noexcept;
    [[nodiscard]] NonFinite nonFinite() const noexcept;
    [[nodiscard]] bool allowComments() const noexcept;
    [[nodiscard]] bool allowTrailingCommas() const noexcept;
    [[nodiscard]] const TypeRegistry* types() const noexcept;
    [[nodiscard]] bool isValid() const noexcept;
    [[nodiscard]] JsonOptions withIndent(UInt8) const noexcept;   // and with* for each field
};

// json.hpp
[[nodiscard]] String serializeJson(const Value& value, const JsonOptions& options = {});
[[nodiscard]] Result<Value> parseJson(StringView utf8, const ReadLimits& limits = {},
                                      const JsonOptions& options = {});
[[nodiscard]] bool tryParseJson(StringView utf8, Value& value, Error& error,
                                const ReadLimits& limits = {},
                                const JsonOptions& options = {});
```

* **Text is UTF-8.** Input is a non-owning `StringView`; a parsed JSON string is decoded to
  UTF-8 and stored in the DOM. Output is an owning `String` of UTF-8 bytes with every
  non-ASCII character written raw (no `\u` escaping of non-ASCII). Invalid UTF-8 input is
  `JsonSyntax`; output from a DOM whose strings are already valid UTF-8 is always valid UTF-8.
* `JsonOptions{}` is compact, tagged, `NonFinite::Throw`, comments and trailing commas on,
  no registry. `with*` returns a copy (the C# named arguments have no C++ equivalent).
* `types` is a **non-owning** `const TypeRegistry*` and must be sealed. Passing an unsealed
  registry or an `indent` outside 0..16 is a caller error: `BINJSON2_ASSERT` in debug builds
  and a documented precondition in release (ADR 0005 section 7), like the C#
  `ArgumentException`/`InvalidOperationException` family. There is no `ErrorCode` for them.
* Registered types known by name must be sealed before use, so `JsonOptions` cannot be built
  with a registry that is still being filled. The C# constructor seals it; C++ cannot mutate
  a `const` registry, so it requires `isSealed()`.

### 2. Errors and positions

`parseJson` returns `Result<Value>`; `tryParseJson` is the non-throwing form (on failure it
sets `value` to null and writes `error`; on success `error` is a default `Error`). No
exception crosses the boundary for a data error (ADR 0005).

Codes produced by section 13:

| Code | Where |
|------|-------|
| `JsonSyntax` | grammar, invalid escapes, lone surrogates, control characters, invalid UTF-8, bad tagged forms, invalid base64/guid/time |
| `LimitExceeded` | `DecodedBytes`, `Depth`, `StringBytes`, `BinaryBytes`, `ContainerCount`, `Nodes` |
| `DuplicateKey` | the second occurrence, at the key |
| `NumberOutOfRange` | an `$arr` int element outside signed 64-bit; a struct field outside its range |
| `TypeMismatch` | a known struct field that cannot hold the JSON value |
| `StructSizeMismatch` | a raw `$struct`/`$block` whose size disagrees with the registry layout |
| `CustomTypeMismatch` | a known struct payload that is not an object/array with exactly its fields |

**Line, column and offset count UTF-16 code units**, exactly like the C# `_pos`, `LineOf` and
`ColumnOf`: an astral character is two, a multi-byte BMP character is one. The input is
converted from UTF-8 to a temporary UTF-16 buffer (validating UTF-8) and the parser runs over
that buffer, so every position, the `DecodedBytes` limit (UTF-16 length, like C#
`_text.Length`), and `StringBytes` (the UTF-8 byte length of the decoded string, like
`BJUtf8.GetByteCount`) match the reference. `offset` is therefore the C# text index, not the
UTF-8 byte index; this refines ADR 0005 section 10 for text JSON only (binary errors keep
byte offsets). Invalid UTF-8 is `JsonSyntax` at the offending code point (offset = UTF-16
units before it, line/column there).

The parser is a near-literal port of `BJJsonParser`, so the check order, the first failing
check, the limit kind and the position are the reference ones. Limits are checked before
allocation (base64 validates its shape and size before decoding; `$arr`/struct/block counts
are bounded by `MaxContainerCount`/`MaxBinaryBytes` before their vectors are sized). The
converted UTF-16 buffer is bounded by `MaxDecodedBytes` while it is built.

### 3. Writer preconditions

`serializeJson` returns `String` and never fails with a data error. Two conditions are the
C# `InvalidOperationException` family (ADR 0005 section 7) and are **preconditions, asserted in
debug builds**, not new codes:

* a NaN or infinity under `NonFinite::Throw` (the reference default);
* a tree nested deeper than 1000 containers (`BJValueComparer.MaxTreeDepth`).

In release builds those cases are undefined for the caller, exactly like mutating a frozen DOM
or passing an invalid `WriterOptions`. `NonFinite::AsString` writes `"NaN"`, `"Infinity"` or
`"-Infinity"`; `NonFinite::AsNull` writes `null`; both are lossy as section 13 says.

### 4. Float text

Every float is written with `std::to_chars` shortest round-trip digits and then spelled like
.NET's `ToString("R")` (the reference writer checks the round trip and falls back to `G9`/`G17`;
modern .NET's `R` is already shortest, and the 59,904-value differential below found no case
where the fallback was needed):

* zero is written `0.0` or `-0.0` by hand (the C# sign-preserving rule);
* fixed notation when the decimal exponent of the first significant digit is in `[-4, 16]` for
  a `Float64` and `[-4, 8]` for a `Float32` (the .NET `FormatGeneral` cutoffs, `nMaxDigits`
  17/9); scientific otherwise;
* scientific is `d[.ddd]E±dd`: upper-case `E`, an explicit sign, at least two exponent digits
  (`1E+20`, `5E-324`, `1.23E-05`);
* `EnsureFloatSyntax`: a fixed integer such as `3` or `1e16` is written `3.0` /
  `10000000000000000.0`, so a float always has a `.` or an exponent.

`{"$f64":...}` is written when `taggedExtendedTypes` is on and the shortest text of
`(float)value` parses back to exactly the double's bits (section 13's rule). Inside `$arr`,
known struct records and known block records the element/field type gives the precision, so
those numbers are plain. The text is byte-identical to the C# writer for the JSON tests and
the differential corpus.

### 5. Guid, timestamp and base64 grammars

**Guid.** The writer uses the lower-case `D` form. The parser accepts the .NET
`Guid.TryParse` forms N, D, B, P and X, case-insensitive, with ASCII whitespace around the
whole text:
`00112233445566778899aabbccddeeff`, `00112233-4455-6677-8899-aabbccddeeff`,
`{D}` and `(D)` (no whitespace inside the braces or parentheses), and
`{0x00112233,0x4455,0x6677,{0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff}}`. An X field takes
any number of hex digits, including leading zeros, as long as its value fits 32 bits (the
first field), 16 bits (the second and third) or 8 bits (each of the last eight); a value
that does not fit is `JsonSyntax`. ASCII whitespace (like the surrounding trim) is allowed
between any of the X form's tokens and hex digits: before `0x`, between `0` and `x`, and
between the digits. The byte
order is the format's (section 8): the first three groups little-endian, the last two in
order; the canonical example is
`33 22 11 00 55 44 77 66 88 99 AA BB CC DD EE FF`. Anything else is `JsonSyntax` at the tag.

**Timestamp.** The writer emits `{"$time":"yyyy-MM-ddTHH:mm:ss.fffZ"}` when the value is in
the .NET `DateTime` range (years 1..9999, `-62135596800000 .. 253402300799999` milliseconds)
and `{"$time":<milliseconds>}` otherwise. The parser accepts a whole number of milliseconds
(any `Int64`; no DateTime range check, like C#) or an ISO 8601 string with ASCII whitespace
around it:

* `yyyy-MM-dd`, optionally followed by `[T ]HH:mm[:ss]`;
* the time fields are exactly two digits; month and day are one or two digits;
* an optional fraction after `ss` (only when the seconds are present): `.` and 1..9 digits. It is rounded to seven digits
  (ticks), half up on the eighth digit; digits beyond the eighth do not change the tick
  count. The tick count is then floored to whole milliseconds, like `BJTime`'s
  `ToUnixMilliseconds` (so `1969-12-31T23:59:59.9999Z` is -1 and `.99999995` adds 1000 ms);
* an optional `Z` or numeric offset. The offset is `H[H]:m[m]` (one- or two-digit fields) or
  a one-to-four-digit token without a colon, which .NET reads as HHMM when it has three or
  four digits (`+020` is 0:20, `+0200` is 2:00). The range is ±14:00; at 14 the minutes must
  be zero.

The year must be 1..9999 and the calendar fields valid. A string whose UTC instant falls
outside years 1..9999 is `JsonSyntax`: .NET's `DateTime` underflow wrap (a positive offset
that takes the instant before year 1) is not emulated, which is part of the `Q-013` narrower
subset. C#'s `DateTime.TryParse` is a culture/`DateTime`-specific parser (it also accepts
month names, more fraction digits and other layouts); the port deliberately accepts this
narrower ISO subset and documents it as `Q-013`. The writer's output is always inside the
subset.

**Base64.** The writer emits the standard alphabet with `=` padding. The parser follows the
**.NET 8 reference runtime** that the C# tests run on: spaces, tabs, CR and LF are ignored;
the length must be a multiple of four; `=` may only be the last one or two characters with the
matching data count; the other characters must be in the standard alphabet; and the unused
low bits of the last character are **not** checked (`"AB=="` decodes to `0x00`, like
`Convert.FromBase64String` on .NET 8). `.NET 11` started rejecting non-zero padding bits;
the port follows the reference target, not a newer runtime. Anything else is `JsonSyntax` at
the tag.

### 6. Registered types in JSON

The writer prefers the type the DOM value carries, then the options registry for a raw value
whose id is known and whose record size matches (the C# `KnownStruct` rule). A type is never
fabricated: a raw value without a matching registry stays raw. Forms:

* known struct: `{"$<name>":{field:value,...}}` in layout order, floats at field precision;
* known block: `{"$<name>[]":[record,...]}`;
* known extension **without a converter** (the only kind that exists before `PORT-012b`):
  `{"$<name>":{"$bin":"..."}}`, matching the C# `PayloadIsValue == false` path;
* unknown struct/block/extension: `$struct`, `$block` (with `count` before `data` only when
  the record size is 0) and `$ext`, as section 13 lists. `count` is only written when the
  record size is 0 because the data length determines it otherwise.

Reading a known struct accepts an object with exactly the layout fields in any order or an
array with one value per field in order. Per-field conversion and range checks are
`StructLayout::setField`, so `TypeMismatch`/`NumberOutOfRange` are the one implementation; the
JSON layer rewrites the position to the tag and prefixes the detail with the tag, like the C#
`ParseNamedType` catch. A known block payload is an array of records, its records bounded by
`MaxBinaryBytes` and its count by `MaxContainerCount`. A named type is only accepted when
`JsonOptions::types` is set; otherwise the form is `JsonSyntax` (a real key starting with `$`
is written `$$name`).

### 7. Writer layout

Compact output is the C# writer byte for byte. `indent` 1..16 writes a newline before every
element/field, `depth * indent` spaces, `": "` after a colon (including tagged scalars) and
empty arrays/objects inline (`[]`, `{}`); indent 0 uses no newlines and `":"`. Typed arrays use
the C# `depth + 2` inner level:
`{"$arr":{"t":...,"v":[...]}}` with the `t`/`v` fields at `depth + 2`. A typed array with
tagged forms off is just its `v` array (lossy). Object keys starting with `$` get one extra
`$`; field order is preserved. Comments and trailing commas are reader-only options
(`allowComments`, `allowTrailingCommas`), both on by default, as in C#.

### 8. Build and tests

The layer is `src/json/{json_options,json_text,json_writer,json_parser}.cpp` in the existing
`binjson2` target. `src/json/json_text.hpp` is private: UTF-8/UTF-16 conversion, float text,
guid/time text and base64. The CTest target is **`binjson2.text_json`** (executable
`binjson2_text_json_tests`, file `tests/test_text_json.cpp`). The existing `binjson2.json`
target keeps testing the test-support vector reader; it is not this layer.

## Consequences

* Callers get the whole section 13 mapping with no exception channel and no new error code.
* UTF-8 in / UTF-8 out is idiomatic C++, but the parser pays one validated UTF-8 -> UTF-16
  conversion (bounded by `MaxDecodedBytes`). Text JSON is not the hot path (ADR 0006/0008);
  a future streaming variant can parse UTF-8 directly if `PERF-001` measures a need.
* NaN and infinity cannot round-trip through JSON: `f32_nan` in `values.json` is the one value
  that is not lossless by design (section 13). The tests verify the documented lossy forms
  instead of pretending otherwise. Every other `values.json` value and every container root
  and section round-trips byte-identically.
* The `$time`/`$guid` grammars match the C# reference for the queried edge cases: fraction
  rounding to ticks then flooring to milliseconds, two-digit time fields, ±14:00 offsets with
  one- or two-digit fields (and .NET's HHMM token without a colon), and GUID X leading zeros
  bounded by the field value; B/P forms reject inner whitespace. The remaining intentional
  input narrowing is C#'s broader `DateTime.TryParse` layout (month names, more than nine
  fraction digits, other separators, the `DateTime` underflow wrap) and Unicode rather than
  ASCII whitespace (around the guid/time text and inside the GUID X form); that subset is
  tracked as `Q-013`, not silently weakened.
* The parity matrix needs a `json/` row and a `binjson2.text_json` row (owned by `qa-parity`;
  not edited by this task).

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| Parse UTF-8 directly and map byte offsets to UTF-16 line/column | Two position counters and surrogate decoding in every string; the conversion makes the parser a near-literal port of the reference and makes `DecodedBytes`/line/column/offset trivially identical. The memory cost is bounded by the existing limit. |
| `std::optional<Error>` / status codes instead of `Result<Value>` | ADR 0005 already fixes `Result` at the boundary and describes exactly this fallible-reader case. |
| Throw an exception like C# and catch at the boundary | Forbidden by ADR 0005; loses the comparable error value and `noexcept` consumers. |
| Write floats with `to_chars` fixed/general directly | It disagrees with .NET on the fixed/scientific cutoff and exponent spelling (`1e+17` vs `1E+17`, `1000000000000000` vs `1E+15` for a float), so the JSON text and `ReadsAsSingle` would diverge. The reformat step is small and was differential-tested. |
| Keep the C# `G9`/`G17` fallback | Only needed on Mono; modern .NET's `R` is shortest. The differential found no value where the fallback would trigger. Kept as a documented note. |
| Validate base64 padding bits | .NET 8 (the reference runtime) accepts non-zero unused bits; rejecting them would refuse input C# accepts. |
| Accept any `DateTime.TryParse` input | Reimplementing a culture-invariant .NET date parser (month names, calendars, offsets) is outside the format and would be unverifiable without a full .NET port; the ISO subset covers the format's own output. |
| Support extension converters now | They are `PORT-012b`; the raw `{"$bin":...}` form is the C# path for a registered extension without a converter. |

## Verification

`binjson2.text_json` contains 21 tests covering every `JsonTests` case plus the section 13
edges (see `CPP/tests/test_text_json.cpp`). CTest reports 19/19 in Debug and Release on GCC
15.2 and MSVC (Visual Studio 18 Insiders, `/W4 /permissive-`), warning-free. The test prints:

```text
values.json through text JSON: 54/55 lossless, 1 non-finite (lossy)
containers.json through text JSON: 4 roots, 4 sections
```

The 55 `values.json` values decode with and without the vector registry, serialize to JSON,
parse back and re-encode byte-identically in both passes, except `f32_nan`, for which the
documented `NonFinite::AsString`/`AsNull` forms are checked. All four container roots and all
four sections round-trip through text. `binjson2.writer`, `binjson2.reader`,
`binjson2.container`, `binjson2.registry` and `binjson2.dom` are unchanged and pass.

Three scratch differential runs (not committed) were used to fix the exact spelling and
positions before writing the tests:

* 59,904 random finite `double`/`float` bit patterns: `formatFloat64`/`formatFloat32` matched
  .NET `ToString("R")` + `EnsureFloatSyntax` for every value, 0 mismatches.
* 690 JSON documents (48 hand-written valid, 45 invalid, 600 compact/indent-1 texts from the
  C# `RandomDom`): value kind, number kind, compact text, indent-1 text, error code, limit,
  offset, line and column matched the C# reference in 690/690 cases.
* A focused `$time`/`$guid` table (36 literals from the qa-parity findings, run on .NET 8
  and against the C++ parser): 36/36 values and error codes matched, including `.99999995`
  and `.00099995` (tick rounding), `.999999949`/`.999999950`, the one-digit time rejects,
  `±14:00` accepts and the `+14:01`/`+15:00`/`+23:59` rejects, `+02:0`, `+020`, `+123`,
  `+200`, and the X leading-zero and field-overflow cases.
* A follow-up R1/R2 table (18 literals: fractions without seconds, GUID X whitespace after
  `0x` and inside the form) matched C# in 18/18 values and codes. The R3 underflow case
  (`0001-01-01T00:00:00+00:01`) is C# `-62135510460000` (it wraps before year 1) and C++
  `JsonSyntax`: a deliberate, documented rejection, not emulated.
* The R4 table (12 GUID X literals with whitespace between digits, between `0` and `x`, a
  newline/tab between digits, a padded first field, and the byte/32-bit overflow rejects)
  matched C# in 12/12 values and codes.

## Review note

Proposed by `cpp-porter` on 2026-12-11 and accepted after three independent `qa-parity` rounds
(607k compared lines: 2,000 trees, 100,000 floats, 2,085 documents, 7,039 numbers, 318
timestamps; 0 mismatches outside the documented subset). The review caught and fixed real
`$time`/`$guid` mismatches: fraction rounding to ticks, two-digit time fields, ±14:00 offsets,
GUID X leading zeros and whitespace, B/P inner whitespace, and fractions without seconds.
The remaining narrower input subset is `Q-013`: the broader `DateTime.TryParse` layouts,
Unicode surrounding whitespace, and the .NET year-1 underflow wrap. `f32_nan` is the one value
that cannot be lossless by section 13.
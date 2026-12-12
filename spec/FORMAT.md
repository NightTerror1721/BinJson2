# BinJson 2 format specification

Status: **normative**, format version 1 (container version byte `01`).
Library version that implements it: 2.0.0.

BinJson 2 is a self-describing binary encoding of the JSON data model, extended with
binary data, typed arrays, GUIDs, timestamps and *registered* application types
(fixed-size structs and variable-size extensions). It knows nothing about any engine
or application: every non-JSON type that is not listed here must be registered by
the application (section 7).

The key words MUST, MUST NOT, SHOULD and MAY are used as in RFC 2119.

---

## 1. Conventions

* All fixed-size multi-byte fields are **little-endian**.
* `u8`, `u16`, `u32`, `u64` are unsigned fixed-size integers; `f32`, `f64` are
  IEEE 754 binary32 / binary64.
* `varint` is an unsigned LEB128 integer of at most 64 bits (section 2).
* `zigzag` is a signed 64-bit integer mapped to unsigned before being written as a
  varint (section 2).
* A *document* is either a container file (section 9) or, in memory only, a bare value.
* A *root* is a value that owns its own key table and string table: the body of a
  container without sections, or each section of a container with sections, or a
  bare value.

## 2. Variable-length integers

### 2.1 varint

7 bits per byte, least significant group first. Bit 7 of each byte is set when another
byte follows.

* A varint MUST NOT be longer than 10 bytes. The 10th byte, if present, MUST be `00` or
  `01` (otherwise the value does not fit in 64 bits). Error: `VarintOverflow`.
* Writers MUST use the shortest form. Readers MUST accept non-minimal forms
  (for example `80 00` = 0); writers use them only to patch reserved space (section 12.1).

| Value | Bytes |
|------:|-------|
| 0 | `00` |
| 127 | `7F` |
| 128 | `80 01` |
| 300 | `AC 02` |
| 2^64-1 | `FF FF FF FF FF FF FF FF FF 01` |

### 2.2 zigzag

`encode(n) = (n << 1) ^ (n >> 63)` (arithmetic shift), `decode(u) = (u >> 1) ^ -(u & 1)`.
0 → 0, -1 → 1, 1 → 2, -2 → 3, 2 → 4 …

## 3. Values

Every value starts with one **tag byte**. Several tag ranges carry the value (or its
length) inside the tag itself.

| Tag | Name | Logical type | Payload after the tag |
|-----|------|--------------|-----------------------|
| `00` | Null | null | — |
| `01` | False | bool | — |
| `02` | True | bool | — |
| `03` | Int | integer | zigzag varint (signed 64-bit) |
| `04` | UIntBig | integer | varint; value MUST be ≥ 2^63 (`BadTag` otherwise) |
| `05` | Float32 | float (32) | f32 |
| `06` | Float64 | float (64) | f64 |
| `07` | Float32Integral | float (32) | zigzag varint `v`; the value is `(float)v` |
| `08` | String | string | varint byte length + UTF-8 |
| `09` | StringRef | string | varint index into the string table (section 5) |
| `0A` | StringDef | string | varint byte length + UTF-8; appended to the string table |
| `0B` | Binary | binary | varint byte length + bytes |
| `0C` | Array | array | varint count + `count` values |
| `0D` | Object | object | varint count + `count` fields (section 4) |
| `0E` | TypedArray | typed array | section 6 |
| `0F` | Block | block | section 7.2 |
| `10` | Struct | struct | section 7.2 |
| `11` | Extension | extension | section 7.3 |
| `12` | Guid | guid | 16 bytes, .NET `Guid.TryWriteBytes` order |
| `13` | Timestamp | timestamp | zigzag varint: milliseconds since 1970-01-01T00:00:00Z |
| `14`–`3F` | — | reserved | Error `ReservedTag` |
| `40`–`7F` | FixInt | integer | — ; value = tag − `40` (0…63) |
| `80`–`9F` | FixStr | string | UTF-8 of length tag − `80` (0…31 bytes) |
| `A0`–`AF` | FixArray | array | tag − `A0` values (0…15) |
| `B0`–`BF` | FixObject | object | tag − `B0` fields (0…15) |
| `C0`–`DF` | — | reserved | Error `ReservedTag` |
| `E0`–`FF` | FixNeg | integer | — ; value = tag − `100` (−32…−1) |

### 3.1 Logical model

The logical types are: null, bool, integer, float, string, binary, array, object,
typed array, struct, block, extension, guid, timestamp.

* **Integer** is one type. Its range is −2^63 … 2^64−1. The encoding width is not part of
  the value: an integer written from a C# `byte` and one written from a `long` with the
  same value are identical.
* **Float** keeps its precision (32 or 64 bits) as part of the value. An integer and a
  float with the same numeric value are different values (`3` ≠ `3.0`).
* `Float32Integral` (`07`) is only an encoding of a 32-bit float; it decodes to a
  float, never to an integer.

### 3.2 Canonical writer choices

A conforming writer MUST produce exactly these encodings (this makes output
deterministic and the test vectors byte-exact). Readers MUST accept any valid
encoding.

| Value | Encoding |
|-------|----------|
| integer 0…63 | `40 + n` |
| integer −32…−1 | `100 + n` (`E0`…`FF`) |
| integer ≥ 2^63 | `04` varint |
| other integer | `03` zigzag varint |
| f32 that is integral, not −0, \|v\| < 2^24 | `07` zigzag varint |
| other f32 (including NaN, ±∞, −0) | `05` f32 |
| f64 | `06` f64 (never compacted) |
| string ≤ 31 UTF-8 bytes, interning off or length outside the interning range | `80 + len` |
| string ≥ 32 bytes, interning off or outside the range | `08` |
| string with interning on and length in [`InternMinBytes`, `InternMaxBytes`] (default 4…64) | first occurrence `0A`, later occurrences `09` |
| array ≤ 15 elements | `A0 + n` |
| array ≥ 16 elements | `0C` varint |
| object ≤ 15 fields | `B0 + n` |
| object ≥ 16 fields | `0D` varint |
| guid | `12` |
| timestamp | `13` |

NaN payload bits MUST be preserved exactly.

## 4. Objects and the key table

An object is `count` fields. Each field is a **key reference** followed by a value.

A key reference is a varint `k`:

* `k` even: the key is entry `k >> 1` of the current root's key table.
  Error `KeyIndexOutOfRange` if the entry does not exist.
* `k` odd: a new key of `k >> 1` UTF-8 bytes follows. It becomes the next entry of the
  key table. Error `DuplicateKeyDefinition` if that text is already in the table.

Rules:

* The key table of every root starts empty.
* Writers define a key the first time it is written and reference it afterwards.
* Keys are case-sensitive and compared by their UTF-8 bytes.
* The empty key is valid (`k = 1`).
* An object MUST NOT contain the same key twice. Error `DuplicateKey`.
* Field order is significant for the encoding and preserved by readers, but two objects
  with the same fields in a different order are equal values.

Example: `{"x":3,"y":-2,"script":""}` as the first object of a root:

```
B3                         object, 3 fields
03 78        43            new key "x" (k = 1*2+1)   int 3
03 79        FE            new key "y"               int -2
0D 73 63 72 69 70 74  80   new key "script" (k=13)   empty string
```

The same object later in the same root: `B3 00 43 02 FE 04 80`.

## 5. String table (interned values)

`StringDef` (`0A`) appends its text to the current root's string table; `StringRef`
(`09`) refers to an entry by index. The table starts empty in every root and is
independent of the key table. Error `StringIndexOutOfRange` for a missing entry.
Strings inside typed arrays are never interned. Readers MUST accept `09`/`0A`
whatever the writer options were; no header flag announces them.

## 6. Typed arrays

```
0E  elementType:u8  count:varint  byteLength:varint  data[byteLength]
```

| Element type | Name | Data | Expected byteLength |
|-----|------|------|------|
| `01` | Bool | bits, element *i* in bit *i mod 8* of byte *i / 8*; unused high bits MUST be 0 | ⌈count/8⌉ |
| `02` | Int | one zigzag varint per element | as declared; decoding MUST consume exactly byteLength |
| `03` | Float32 | f32 per element | 4·count |
| `04` | Float64 | f64 per element | 8·count |
| `05` | String | varint length + UTF-8 per element | as declared; exact consumption |
| `06` | Guid | 16 bytes per element | 16·count |

Errors: unknown element type → `BadElementType`; byteLength different from the
expected size, or variable-size data not consuming exactly byteLength →
`TypedArrayLengthMismatch`; non-zero padding bits → `TypedArrayLengthMismatch`.

## 7. Registered types

The format has no built-in vector, colour, quaternion or other engine type. An
application that needs them registers them. Registered types share one id space:
an id names exactly one type. Ids are varints ≥ 1; a value with id 0 is `BadTag`.

### 7.1 Struct layouts

A **struct type** has an id, a name (`[a-z0-9_]{1,32}`) and an ordered list of fields.
Each field has a name and one of these field types:

| Field type | Size |
|-----------|------|
| int8, uint8, bool8 | 1 |
| int16, uint16 | 2 |
| int32, uint32, float32 | 4 |
| int64, uint64, float64 | 8 |

A record is the fields in order, little-endian, **without padding**. The record size is
the sum of the field sizes. `bool8` is `00` or `01`.

### 7.2 Struct and Block values

```
10  typeId:varint  size:varint  bytes[size]                     one record
0F  typeId:varint  recordSize:varint  count:varint  bytes[recordSize*count]
```

The size is written even though it follows from the layout, so that a reader that does
not know the type can skip or preserve it. A reader that knows the type MUST check that
the size equals the layout size (`StructSizeMismatch`). A reader that does not know
the type MUST keep it as an opaque value and write it back unchanged.

### 7.3 Extensions

```
11  typeId:varint  length:varint  payload[length]
```

An extension type has an id, a name and a converter chosen by the application. The
payload is opaque to the format. Converters that write nested BinJson values do so as an
independent bare root (with its own key and string tables). Unknown extensions MUST
be preserved unchanged.

## 8. Guid and Timestamp

* `12`: the 16 bytes of `System.Guid.TryWriteBytes` (the first three groups
  little-endian). `00112233-4455-6677-8899-aabbccddeeff` is
  `33 22 11 00 55 44 77 66 88 99 AA BB CC DD EE FF`.
* `13`: zigzag varint of milliseconds since the Unix epoch, UTC. Writers convert local
  times to UTC. When a source instant has sub-millisecond precision, writers drop the
  sub-millisecond part towards the past (floor), so an instant one tick before the epoch
  becomes −1 ms, not 0.

## 9. Container

Every **file** is a container. A bare value never appears in a file: without a header
it cannot be told apart from a legacy BinJson v1 file, whose first byte is a type tag in
`00`…`10`.

### 9.1 Header (32 bytes)

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 4 | Magic `42 4A 32 00` ("BJ2\0") |
| 4 | 1 | Container version, `01` |
| 5 | 1 | Flags |
| 6 | 2 | Reserved, MUST be 0 |
| 8 | 4 | Kind: four ASCII bytes chosen by the application (`00 00 00 00` = none) |
| 12 | 4 | Content version: u32 chosen by the application |
| 16 | 4 | Stored body length (bytes in the file after the header and MAC) |
| 20 | 4 | Decoded body length (equal to the stored length unless compressed) |
| 24 | 8 | xxHash64, seed 0, of header bytes 0…23 followed by the stored body |

Flags:

| Bit | Name | Meaning |
|----:|------|---------|
| 0 | Deflate | The stored body is raw Deflate (RFC 1951) of the decoded body |
| 1 | Hmac | A 32-byte HMAC-SHA256 follows the header |
| 2 | Sections | The decoded body is a section list (9.3) instead of one value |
| 3–7 | — | MUST be 0 (`UnknownFlags`) |

### 9.2 MAC and body

* With `Hmac`: bytes 32…63 are HMAC-SHA256(key, header bytes 0…31 ‖ stored body). The
  key is provided by the application.
* The stored body starts at offset 32, or 64 with `Hmac`, and is exactly *stored body
  length* bytes. The file MUST end there (`LengthMismatch`).
* Without `Deflate`, both lengths MUST be equal (`LengthMismatch`).

### 9.2.1 Compression policy

Whether to compress, and by how much, is an encoder choice, not a format rule. The
reference `Auto` policy compresses bodies larger than 4 KiB and keeps the compressed form
only when it saves at least 10 %; another encoder may apply a different threshold. Two
encoders can therefore set different `Deflate` flags and lengths for the same document.
Readers MUST accept both forms, and the decoded body is identical.

### 9.3 Sections

With the `Sections` flag, the decoded body is:

```
count:varint
repeated count times:
    nameLength:varint (1…32)   name: ASCII [a-z0-9._-]
    version:varint
    byteLength:varint
    bytes[byteLength]          exactly one value, an independent root
```

Section names MUST be unique (`BadSection`). Each section has its own key and string
tables, so it can be decoded alone and copied verbatim when rewriting a file.

* More sections than the limit is `LimitExceeded`/`Sections`.
* A name length of 0 or over 32, a byte outside `[a-z0-9._-]` or a version over 2^32 − 1
  is `BadSection`.
* A *byteLength* of 0 or larger than the bytes left is `Truncated`.
* Bytes after the last section are `TrailingBytes`. A list of 0 sections is valid.

### 9.4 Verification order

A reader MUST check, in this order, and stop at the first failure:

1. File at least 32 bytes, magic (`BadMagic`), container version (`UnsupportedContainerVersion`).
2. Flags (`UnknownFlags`), reserved bytes (`ReservedNotZero`).
3. Kind, if the caller expects one (`KindMismatch`).
4. Lengths, **before** reading or allocating the body: stored length against the real
   file size (`LengthMismatch`); without `Deflate`, decoded length equal to stored length
   (`LengthMismatch`); decoded **and stored** lengths against the decoded-size limit
   (`LimitExceeded`/`DecodedBytes`).
5. xxHash64 (`HashMismatch`).
6. HMAC if the flag is set: key missing → `HmacKeyRequired`; mismatch → `HmacMismatch`,
   compared in constant time. A file without the flag MUST be rejected with
   `HmacKeyRequired` when the caller requires a MAC. The reference implementation
   requires one whenever the caller passes a key, so a MAC cannot be stripped.
7. Decompression bounded to the declared decoded length; producing more or fewer bytes
   or invalid Deflate → `DecompressionFailed`. The stream MUST end with a block whose
   `BFINAL` bit is 1 (RFC 1951, 3.2.3); a stream that stops early is `DecompressionFailed`
   even when the bytes produced already equal the declared decoded length.
8. Section index (if any), then the value(s).

### 9.5 Files (reference implementation, informative)

`BJFile.WriteAtomic` writes `x.tmp`, flushes it to disk, reads it back and compares, then
rotates `x.bak1` to `x.bak2`, and replaces `x` with `x.tmp`, keeping the old `x` as
`x.bak1` (`File.Replace`, or two moves where it is not available). At every point of
that sequence at least one complete copy exists. `BJFile.ReadWithFallback` tries `x`,
`x.bak1`, `x.bak2` and `x.tmp` in that order and returns the first that passes every check
of section 9.4, with the error of each earlier copy.

## 10. Validation rules for values

* Every length or count is checked against the remaining bytes and against its limit
  **before** any allocation. Every element takes at least one byte, so a count larger
  than the remaining bytes is `Truncated`.
* Strings and keys MUST be valid UTF-8 (`InvalidUtf8`), unless the caller's limits
  disable validation for trusted data.

When UTF-8 validation is disabled the caller promises that strings and keys are valid
UTF-8. Bytes that are not valid UTF-8 are therefore outside the conforming-input
contract, and how they are handled is implementation-defined: the reference C# reader
decodes them leniently, replacing each invalid sequence with U+FFFD, while the zero-copy
C++ reader keeps the raw bytes. This is not a decision the specification fixes, and it is
not reported as `InvalidUtf8` or `JsonSyntax`; vectors cover only conforming input.

* Nesting depth is limited (`LimitExceeded`/Depth). The depth of a value is the number of
  arrays and objects that contain it plus one: a root scalar has depth 1, the elements of
  a root array depth 2. A container whose own depth exceeds the limit is rejected when
  its tag is read.
* A root MUST be consumed exactly (`TrailingBytes`).
* Running out of bytes anywhere is `Truncated`.

## 11. Read limits

Readers enforce these limits. The presets below are the defaults of the reference
implementation (`BJReadLimits`); applications may tighten or relax them.

| Limit | Save | Pack | Trusted | Kind |
|-------|-----:|-----:|--------:|------|
| Decoded body bytes | 32 MiB | 64 MiB | 256 MiB | DecodedBytes |
| Depth | 64 | 64 | 128 | Depth |
| String / key bytes | 1 MiB | 4 MiB | 16 MiB | StringBytes |
| Binary, block, extension, typed array bytes | 8 MiB | 32 MiB | 128 MiB | BinaryBytes |
| Elements of one array/object/typed array/block | 1 Mi | 1 Mi | 4 Mi | ContainerCount |
| Key table entries per root | 65 536 | 65 536 | 65 536 | Keys |
| String table entries per root | 1 Mi | 1 Mi | 4 Mi | Strings |
| Values per document | 16 Mi | 16 Mi | 64 Mi | Nodes |
| Sections | 256 | 256 | 1 024 | Sections |
| UTF-8 validation | on | on | off | — |

Reference data (F0, 1 220 `level.bjson` documents of the official levels, legacy v1):
largest document 80 712 bytes, maximum depth 8, largest array/object 672 entries,
longest string 44 bytes, longest key 20 bytes, at most 5 932 values per document.
Save-file figures are recorded in `Docs/baseline.md`.

## 12. Error codes

Readers report failures with one of these stable codes (the reference implementation
throws `BJFormatException` with the code, the byte offset and the JSON-style path of the
value being read).

`Truncated`, `BadMagic`, `UnsupportedContainerVersion`, `UnknownFlags`,
`ReservedNotZero`, `LengthMismatch`, `HashMismatch`, `HmacMismatch`,
`HmacKeyRequired`, `DecompressionFailed`, `KindMismatch`, `BadTag`, `ReservedTag`,
`VarintOverflow`, `InvalidUtf8`, `KeyIndexOutOfRange`, `DuplicateKeyDefinition`,
`DuplicateKey`, `StringIndexOutOfRange`, `BadElementType`, `TypedArrayLengthMismatch`,
`UnknownType`, `CustomTypeMismatch`, `StructSizeMismatch`, `BadSection`,
`LimitExceeded`, `TrailingBytes`, `TypeMismatch`, `NumberOutOfRange`, `JsonSyntax`,
`LegacyFormat`.

`TypeMismatch`, `NumberOutOfRange`, `UnknownType` and `CustomTypeMismatch` come from
typed access (asking for an `int` where there is a string, a value that does not fit,
a struct id that is not registered or is registered as another type), not from the
byte stream itself.

### 12.1 Writer note: unknown counts

A writer that does not know an array/object count in advance MAY reserve one tag byte
and a 5-byte varint and rewrite them when the container closes. The reference writer
then moves the contents back so that the final bytes are canonical (section 3.2).

## 13. Text JSON mapping

| BinJson 2 | JSON |
|-----------|------|
| null, bool, string | the same |
| integer | number without `.` or exponent |
| float | number with `.` or exponent (`3.0`); NaN/∞ per option: error, string, or null |
| binary | `{"$bin":"<base64>"}` |
| guid | `{"$guid":"00112233-4455-6677-8899-aabbccddeeff"}` |
| timestamp | `{"$time":"2026-10-31T10:00:00.000Z"}` |
| typed array | `{"$arr":{"t":"int"/"float32"/"float64"/"bool"/"string"/"guid","v":[…]}}` |
| known struct | `{"$<name>":{"<field>":<value>,…}}` |
| known block | `{"$<name>[]":[{…},…]}` |
| known extension | `{"$<name>":<converter output>}` |
| unknown struct | `{"$struct":{"id":<id>,"data":"<base64>"}}` |
| unknown block | `{"$block":{"id":<id>,"size":<recordSize>,"data":"<base64>"}}`; with `"count":<n>` before `data` when the record size is 0 |
| unknown extension | `{"$ext":{"id":<id>,"data":"<base64>"}}` |
| object key starting with `$` | written with an extra `$` (`"$$key"`) |

Floats are written with the shortest text that reads back to the same bits, always with
a `.` or an exponent (`3.0`, `1E+20`).

Inside `$arr` and the fields of a known struct or block the element or field type gives
the precision, so numbers there are plain (no `$f64`): a float32 field or element is the
shortest text of the float, a float64 one the shortest text of the double. Readers parse
them at that precision; integer fields and elements take integers in their range, float
ones any number, `bool8` fields `true`/`false`. A known struct is an object with exactly
its fields (any order when read); a known extension shows its payload (a bare value written
by its converter) or, for extensions registered without a converter, `{"$bin":…}`. Type
names follow section 7.1 and never clash with the forms above (`bin`, `guid`, `time`,
`f64`, `arr`, `struct`, `block` and `ext` cannot be registered).

When parsing JSON, a number without `.`/exponent is an integer (a long, or ulong if it
does not fit, or a float64 if neither fits). A number with `.`/exponent is parsed as a
double `d`; it is a **float32** when the shortest text of `(float)d` parses to exactly `d`,
otherwise a float64. So `0.1`, `3.0` and `-1e3` are float32 and `0.30000000000000004` is
float64.

A float64 whose text would be read back as a float32 by that rule (for example `0.1`
or `2.0` stored as float64) is written `{"$f64":0.1}`, so that every value survives
binary → JSON → binary with its type. Readers accept `{"$f64":<number>}` for any
number.

A timestamp outside the range of .NET `DateTime` (years 1 to 9999) is written as
`{"$time":<milliseconds>}`; readers accept both the string and the number.

A `$time` string is an ISO 8601 subset: `yyyy-MM-dd`, optionally followed by
`[T ]HH:mm[:ss[.1..9 digits]]`, then an optional `Z` or numeric offset
`±HH[:MM]`/`±HHMM`. The year is 1..9999 with valid calendar fields, ASCII whitespace may
surround the text, and fractions are rounded to seven digits (ticks) and then floored to
whole milliseconds, like `BJTime.ToUnixMilliseconds`. A UTC instant outside years 1..9999
is `JsonSyntax` (the .NET year-1 underflow wrap is not emulated). Numeric milliseconds
are also accepted. Readers MUST accept this subset and MAY accept more (the C# reference
delegates to `DateTime.TryParse`); the writer emits only this subset. For `$guid`,
readers accept the .NET N, D, B, P and X forms.

An object whose **first** key starts with exactly one `$` is a tagged form: it must have
that single key and match a form above, otherwise `JsonSyntax`. A `$`-key that is not
the first key is `JsonSyntax` (writers always escape it as `$$`). Keys starting with
`$$` lose one `$`. Duplicate keys are `DuplicateKey`. Readers may accept `//` and
`/* */` comments and trailing commas (reference implementation: on by default).

NaN and infinities have no JSON form: the reference writer throws by default and can
write them as the strings `"NaN"`, `"Infinity"`, `"-Infinity"` or as `null` (both lossy).

Without tagged forms (an option of the reference writer) binary, guids and timestamps
are written as plain strings and float64 values as plain numbers: shorter, but lossy.

## 14. Legacy BinJson v1 (import, and export for the transition)

A byte sequence whose first byte is in `00`…`10` is legacy v1: type byte, then
little-endian `Int32` counts and lengths, keys written in full in every object.
Type bytes: `00` null, `01` false, `02` true, `03`–`06` Int8–Int64, `07`–`0A`
UInt8–UInt64, `0B` Float32, `0C` Float64, `0D` String (Int32 byte length + UTF-8),
`0E` Array (Int32 count + values), `0F` Object (Int32 count + repeated key as a String
payload without type byte + value), `10` Binary (Int32 length + bytes). A length or
count of 0 or less means empty (v1 behaviour).

Importers map Int8…Int64 and UInt8…UInt32 to integer, UInt64 to integer, Float32 and
Float64 to the same float precision, Binary to binary. Duplicate keys keep the last
value at the position of the first (v1 behaviour). All read limits apply.

The reference exporter (transition only) writes integers as Int32 when they fit, then
Int64, then UInt64; guids as their `D` string and timestamps as Int64 milliseconds.

## 15. Test vectors

`spec/vectors/` contains the vectors every implementation MUST pass: `values.json`
(byte-exact writer output and reader result), `containers.json` and `invalid.json`
(expected error code). They are generated by `tools/bj2ref.py`, an
independent reference encoder written from this document. See `spec/vectors/README.md`.

# 0013 - Typed-array convenience overloads for Writer and Reader

* Status: accepted
* Date: 2026-12-11
* Owners: `cpp-porter` (proposal), coordinator (approval)
* Affects: C++ API (`CPP/include/binjson2/io/writer.hpp`, `reader.hpp` and `src/io/`); the DOM
  writer (`CPP/src/dom/dom_writer.cpp`) now delegates to the Writer; no format change
* Answers: the typed-array convenience surface of `PORT-012d`, the last public C# API gap
* Depends on: [ADR 0004](0004-cpp-architecture.md), [ADR 0005](0005-cpp-error-model.md),
  [ADR 0006](0006-cpp-api-and-ownership.md), [ADR 0012](0012-typed-io.md)
* Implementation: [`CPP/include/binjson2/io/writer.hpp`](../../CPP/include/binjson2/io/writer.hpp),
  [`CPP/include/binjson2/io/reader.hpp`](../../CPP/include/binjson2/io/reader.hpp),
  [`CPP/src/io/writer.cpp`](../../CPP/src/io/writer.cpp),
  [`CPP/src/io/reader.cpp`](../../CPP/src/io/reader.cpp),
  [`CPP/src/dom/dom_writer.cpp`](../../CPP/src/dom/dom_writer.cpp),
  [`CPP/tests/test_typed_arrays.cpp`](../../CPP/tests/test_typed_arrays.cpp)

## Context

ADR 0012 closed the registered-type surface (`writeStruct<T>`, `readBlockInto<T>`,
`readExtension<T>`, converters, tolerant struct reads, JSON converter payloads) and left one
C# public area unported: the typed-array convenience overloads in `BJWriter.Types.cs` and
`BJReader.Types.cs`.

* `BJWriter.WriteArray(ReadOnlySpan<bool|int|long|float|double|string|Guid>)` and
  `BJWriter.WriteTypedArray(BJTypedArray)`.
* `BJReader.ReadInt32Array`, `ReadInt32ArrayInto`, `ReadInt64Array`, `ReadSingleArray`,
  `ReadSingleArrayInto`, `ReadDoubleArray`, `ReadBoolArray`, `ReadStringArray`,
  `ReadGuidArray`.

The core codec already had everything the convenience layer needs: `Writer::writeTypedArrayRaw`
takes the encoded element stream and validates it, `Reader::readTypedArray` (and the private
`validateTypedArray`) validates the header and element data, and the DOM `TypedArray` owns the
elements. `PORT-012d` is the thin, typed API over those primitives.

`spec/FORMAT.md` section 6 fixes the encoding: `0E elementType:u8 count:varint
byteLength:varint data[byteLength]`, with bool bits, one zigzag varint per int element, f32/f64
little-endian, a varint length plus UTF-8 per string (never interned), and 16 bytes per guid.

## Decision

### 1. Writer overloads go through the one raw encoder

`io/writer.hpp` declares:

```cpp
void writeArray(std::span<const bool> values);
void writeArray(std::span<const Int32> values);
void writeArray(std::span<const Int64> values);
void writeArray(std::span<const Float32> values);
void writeArray(std::span<const Float64> values);
void writeArray(std::span<const StringView> values);
void writeArray(std::span<const Guid> values);
void writeTypedArray(const TypedArray& array);
```

Each overload packs the element stream and then calls `writeTypedArrayRaw`, so there is one
encoder and the existing header/validation contract is unchanged:

* `bool`: packed into bits, element *i* in bit *i mod 8* of byte *i / 8*, unused high bits zero
  (`writeBoolArray` stays as the packed-bits entry point and is reused);
* `Int32`/`Int64`: one zigzag varint per element; the two overloads share one packer;
* `Float32`/`Float64`: explicit little-endian stores of `std::bit_cast` bits, never a host-order
  copy or a type pun;
* `StringView`: a varint byte length plus UTF-8 bytes; never interned; an empty string is valid
  (the format has no null string). The writer's `writeString` UTF-8 contract applies, so every
  element is asserted valid UTF-8 in debug builds and the caller guarantees it in release;
* `Guid`: the 16 bytes of `binjson2::Guid` in `.NET Guid.TryWriteBytes` order;
* `CheckedLength`: the encoded element stream may not exceed `MaxTypedArrayByteLength`
  (`INT32_MAX - 64`). Exceeding it is a caller error, the C# `ArgumentException("Typed array of
  N bytes, over 2 GB.")`; `writeTypedArrayRaw` and the fixed-size packers assert it in debug
  builds, `typedArrayLengthFits` exposes the predicate, and release builds treat it as a
  documented precondition (ADR 0005).

`writeTypedArray(const TypedArray&)` dispatches on the DOM element type: Int, Float32, Float64
and Guid call the matching `writeArray` span overload; Bool calls `writeBoolArray`; String uses
the shared element encoder and `writeTypedArrayRaw` because the DOM owns `String` (not the
public `StringView` span). The DOM writer calls `writer.writeTypedArray(...)` instead of keeping
a second packer, so the DOM and the span API cannot drift. The keyed `WriteArray(key, span<T>)`
forms are **not** ported: the C++ shape is `key(keyText)` followed by `writeArray(values)`,
exactly like the other keyed conveniences; there is no second code path and nothing is lost.

### 2. Reader overloads accept a typed array or a normal array

`io/reader.hpp` declares:

```cpp
Result<std::vector<Int32>>   readInt32Array();
Result<Size>                 readInt32ArrayInto(std::span<Int32> destination);
Result<std::vector<Int64>>   readInt64Array();
Result<std::vector<Float32>> readSingleArray();
Result<Size>                 readSingleArrayInto(std::span<Float32> destination);
Result<std::vector<Float64>> readDoubleArray();
Result<std::vector<bool>>    readBoolArray();
Result<std::vector<String>>  readStringArray();
Result<std::vector<Guid>>    readGuidArray();
```

Each accepts the typed-array tag `0E` **or** a normal array (`FixArray`/`Array`) and reads the
corresponding logical elements. The accepted typed element types are exactly the C# ones:

| Reader | Typed element types | Normal array elements |
|--------|--------------------|-----------------------|
| `readInt32Array` | Int only | integers, range-checked to `Int32` |
| `readInt64Array` | Int only | integers |
| `readSingleArray` | Float32, Float64, Int | any number (int/float), as `Float32` |
| `readDoubleArray` | Float64, Float32, Int | any number, as `Float64` |
| `readBoolArray` | Bool only | bools |
| `readStringArray` | String only | strings (copied into owned `String`) |
| `readGuidArray` | Guid only | guid values |

`readSingleArray`/`readDoubleArray` use the same `readNumberAsSingle`/`readNumberAsDouble`
rules as the scalar readers and struct fields (a wider float is rounded, an integer converts by
value). The typed numeric decoders implement the C# `ReadSingleTyped`/`ReadDoubleArray`
conversions directly from the validated element bytes.

Codes, offsets and positions match the C# reader:

* a wrong typed element type is `TypeMismatch` at the value start (the typed plan resets the
  position to the tag before failing), with the C# "Expected a typed X array, found Y." wording
  for the exact-type readers and "Expected numbers, found a typed X array." for the numeric
  ones;
* an Int element outside the `Int32` range is `NumberOutOfRange` at the value start, with the
  C# "`<n>` (element `<i>`) does not fit in an int." wording;
* a normal-array element outside `Int32` is `NumberOutOfRange` at that element's own start and
  is not counted, mirroring `ReadRanged` (range check before `EndScalarAt`);
* a normal-array element of the wrong kind, or a non-array, is `TypeMismatch` at its own start;
* a malformed typed-array header (truncated, unknown element type, bad length) keeps the first
  error's code and offset and restores the position to the value start, matching the C#
  `PeekTypedCount`/`ReadSingleArray` `finally`;
* allocation happens only after the typed header (element type, count, byte length, exact
  consumption, UTF-8) or, for a normal array, the container count has been validated.

### 3. `Into` variants: a caller-buffer condition reported as `ErrorCode::None`

`readInt32ArrayInto` and `readSingleArrayInto` write into a caller buffer and return the element
count. When the destination is too small they **consume nothing** (the position is unchanged),
set no sticky reader error, and return a failure value with `ErrorCode::None` and the C# detail
("The array has N elements, the destination room for M."). This is the same convention ADR 0012
established for `readBlockInto`: the C# `ArgumentException` is a caller condition, not a format
error, so the reader remains usable and the position guarantee is observable and testable.

For a normal array the count is peeked before `beginArray` (the C# `PeekArrayCount`), so the
too-small path never opens the container. For a typed array the header is validated; the
exact-type int32 path checks the element type before the room check (C# `TypedData` first), while
the single path peeks the count and checks the room before the numeric element type (the C#
`ReadSingleArrayInto` order), so the same input reports the same code in both languages.

The allocating variants return `Result<std::vector<T>>`; the `Into` variants return
`Result<Size>`. Both use `std::expected`, consistent with ADR 0005.

### 4. Ownership

`readStringArray` returns `std::vector<String>`: the strings are copied out of the input, so no
view escapes the reader and the caller may release the buffer. (The streaming
`readStringView` still returns a view for callers that do not need ownership.) `readGuidArray`
returns `std::vector<binjson2::Guid>`; the typed array's 16-byte elements become `Guid` values,
and a normal array's guid values are read through `readGuid` and converted. No other reader
result aliases the input.

### 5. Header placement

The declarations live in the core `io/writer.hpp`/`io/reader.hpp`; the definitions live in
`src/io/writer.cpp`/`src/io/reader.cpp`. `writer.hpp` and `reader.hpp` include the lightweight
`dom/guid.hpp` value header (a `std::span<const Guid>` and a `std::vector<Guid>` need the
complete type) and `writer.hpp` forward-declares `TypedArray`, whose definition is only needed in
`writer.cpp`. No new header, no include cycle: `dom/typed_array.hpp` does not include
`io/writer.hpp`, and the DOM writer already includes the writer.

The typed-array conveniences are not registered-type operations, so they do not belong in
`io/writer_types.hpp`/`io/reader_types.hpp` and do not pull the registry/converter graph into a
caller that only writes arrays.

## Consequences

* The last public C# API area is available in C++ with the same bytes, values, codes, offsets
  and positions; no format rule is duplicated (`writeTypedArrayRaw` and `validateTypedArray`
  remain the only encoders/validators, and the element packers/decode conversions are shared).
* `Writer::writeTypedArray` is the single DOM typed-array writer; the old private helper in
  `dom_writer.cpp` is gone, so the DOM and the span API cannot disagree.
* The `Into` readers add one more documented caller-buffer outcome (`ErrorCode::None`) beside
  `readBlockInto`; `ErrorCode` remains a pure format-error vocabulary otherwise.
* A string array owns its text, so a reader caller no longer needs to keep the input alive to
  keep the strings; the zero-copy `readStringView` path is unchanged.
* `writeArray` validates UTF-8 in debug builds only. In release the caller must honour the
  writer's documented text precondition, exactly like `writeString`.
* The C# 2 GB typed-array bound is a caller precondition, not a data error:
  `typedArrayLengthFits` makes it observable without building the stream, and
  `writeTypedArrayRaw` asserts it.

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| A separate `io/writer_arrays.hpp` / `io/reader_arrays.hpp` public header | The operations are `Writer`/`Reader` members; a second header would split the class declaration from the definitions or force free functions, which ADR 0012 already rejected for the typed surface. |
| Keep the DOM writer's typed-array packer and add a second one for spans | Two implementations of the same section 6 rule is the defect ADR 0004 forbids; the packer now lives next to `writeTypedArrayRaw` and both callers use it. |
| Return `std::span`/`StringView` from the string/guid readers | A view would escape the input buffer and break the caller's ability to release it; C# owns the array, and the allocating variant is the owning one. A caller that wants views uses the streaming reader. |
| `writeArray(std::span<const std::string>)` in addition to `StringView` | The DOM `writeTypedArray` handles owned strings internally; a second public overload adds surface without a new capability and `String` converts to `StringView` at the call site. |
| Port the keyed `WriteArray(key, span<T>)` overloads | `key()` + `writeArray` is the existing C++ keyed shape (ADR 0012 rejected a second keyed path for a lower-case `writeField`); no behaviour is missing. |
| Assert on a too-small `Into` destination | Makes the C# position guarantee untestable and gives the caller no recoverable signal; `ErrorCode::None` is explicit and leaves the reader usable, matching `readBlockInto`. |
| Intern string-array elements | Section 6 defines the element stream as inline UTF-8; the C# writer never interns a typed string array, and interning would change the bytes. |

## Verification

`binjson2.typed_arrays` is the twenty-third CTest target and ports the writer/reader
conveniences of the C# `TypedArrayTests`: all seven writer element types against the shared
`values.json` `tarr_*` hex (never pasted in the source), the Int32 span against an independent
raw reference and the Int64 overload, `writeTypedArray` from every DOM element type (including
through `Value`/`encodeValue`), empty arrays of every type and a 100,000-element round trip, the
typed and normal reader paths for every type, the single/double conversions, the int32 range and
wrong-type errors with their offsets/positions, the three malformed typed-array headers
(`0e0301030000`, `0e070100`, `0e0501`) as code/offset with the position restored to the value
start, the `MaxTypedArrayByteLength`/`typedArrayLengthFits` predicate (no 2 GB buffer), and the
`Into` too-small/too-big/empty cases with `ErrorCode::None`, an unchanged position and a
still-usable reader.

A focused C#/C++ differential over the seven writer overloads, the reader family and the three
malformed typed-array headers compared **37/37 lines identical** (bytes, values, codes, offsets
and positions). The C++ suite is 23/23 in Debug and Release on GCC 15.2 and
MSVC, warning-free, including MSVC AddressSanitizer and a GCC `-fno-rtti` build. The C# suite is
unchanged at 556 passed, 2 skipped; no format bytes, validation order, limit or error code
changed (section 6).

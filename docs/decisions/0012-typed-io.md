# 0012 - Typed I/O, tolerant struct reads and JSON converter payloads

* Status: accepted
* Date: 2026-12-11
* Approved: 2026-12-11 (coordinator)
* Owners: `cpp-porter` (proposal), coordinator (approval)
* Affects: C++ API (`CPP/include/binjson2/io/`, `dom/`), the JSON converter payload forms; no
  format change
* Answers: the typed `Writer`/`Reader` surface of `PORT-012c` and the remaining
  `TypeRegistryTests` cases
* Depends on: [ADR 0004](0004-cpp-architecture.md), [ADR 0005](0005-cpp-error-model.md),
  [ADR 0006](0006-cpp-api-and-ownership.md), [ADR 0008](0008-dom-storage.md),
  [ADR 0009](0009-text-json-api.md), [ADR 0010](0010-typed-conversion.md)
* Implementation: [`CPP/include/binjson2/io/writer_types.hpp`](../../CPP/include/binjson2/io/writer_types.hpp),
  [`CPP/include/binjson2/io/reader_types.hpp`](../../CPP/include/binjson2/io/reader_types.hpp),
  [`CPP/include/binjson2/dom/typed_dom.hpp`](../../CPP/include/binjson2/dom/typed_dom.hpp),
  [`CPP/include/binjson2/dom/struct_conversion.hpp`](../../CPP/include/binjson2/dom/struct_conversion.hpp),
  [`CPP/src/io/reader.cpp`](../../CPP/src/io/reader.cpp),
  [`CPP/src/json/`](../../CPP/src/json/), [`CPP/tests/test_typed_io.cpp`](../../CPP/tests/test_typed_io.cpp)

## Context

ADR 0010 completed the converter seam, type-keyed registration and the typed DOM access. It left
three pieces in `PORT-012c`:

* the typed `Writer`/`Reader` overloads (`WriteStruct<T>`, `WriteBlock<T>`, `WriteExtension<T>`,
  `Write(value, converter)`, `Write(IBJWritable)`, and the matching `ReadStruct<T>`,
  `ReadBlock<T>`, `ReadBlockInto<T>`, `ReadExtension<T>`, `Read(converter)`);
* the tolerant struct read (`BJReader.ReadStruct` accepts an object with exactly the layout
  fields or an array with one value per field, the hand-written-JSON form) and its DOM
  counterpart (`BJValue.AsStruct<T>(registry)`);
* the JSON converter payload forms (`{"$name":<converter output>}` when a registered extension
  has a converter, `{"$name":{"$bin":...}}` when it has none, `$ext` when the id is unknown) and
  the extension-nesting depth guard.

C# implements all of this as partial classes (`BJWriter.Types.cs`, `BJReader.Types.cs`) and a
`BJStructLayout.FromValue` method. The C++ port must keep the behaviour and the codes, but not
the C# shape (ADR 0004). It also has an include-graph constraint the C# partial classes do not:
`conversion/converter.hpp` needs a complete `Writer`/`Reader` for `toValue`/`fromValue`, and the
typed overloads need a complete `RegisteredType`/`Converter<T>`. Putting the definitions in
`io/writer.hpp`/`io/reader.hpp` would close the cycle
`types/registry.hpp -> conversion/converter.hpp -> io/*.hpp -> types/registry.hpp`.

`spec/FORMAT.md` section 7 is the contract: a record is packed little-endian without padding, a
block repeats a record, an extension payload with a converter is an independent bare value with
its own key and string tables (7.3), and `CustomTypeMismatch`/`StructSizeMismatch` are the
registered-type errors. Section 13 fixes the JSON forms.

## Decision

### 1. Header split: the typed definitions live beside the core headers

| Header | Contents |
|--------|----------|
| `io/writer.hpp` | Tier-0 declarations: the raw entry points, the `Writable`/`ConditionalWritable` concepts, `writeWritable`, `writeField(key, writable)`, and the declarations of the typed templates |
| `io/writer_types.hpp` | Definitions of `writeStruct`, `writeBlock`, `writeExtension`, `writeWithConverter`, `writeField(key, value, converter)` |
| `io/reader.hpp` | Tier-0 declarations: the raw entry points and the declarations of the typed templates, plus private support members |
| `io/reader_types.hpp` | Definitions of `readStruct`, `readBlock`, `readBlockInto`, `readExtension`, `readWithConverter` |
| `dom/value.hpp` / `dom/object.hpp` | Declarations of the typed factories/accessors |
| `dom/typed_dom.hpp` | Definitions of `Value::fromStruct/fromBlock/fromExtension<T>`, `Value::asStruct/tryGetStruct<T>` and `Object::getStruct/tryGetStruct<T>` |
| `dom/struct_conversion.hpp` | `fillRecord(layout, value, record)`, the public C# `BJStructLayout.FromValue` |

The API is still `writer.writeStruct(...)`/`reader.readStruct<T>(...)`: an out-of-class member
template definition is a member and has access to the private state. A caller that uses
registered types includes the `*_types`/`typed_dom` header (which includes the registry and the
converter); a caller that does not never pays for them. This is the C++ shape of the C# partial
classes, not structural identity.

### 2. Typed Writer overloads

```cpp
template <class T> void writeStruct(const RegisteredType& type, const T& value);
template <class T> void writeStruct(const T& value);          // options().types()->getStruct<T>()
template <class T> void writeBlock(const RegisteredType& type, std::span<const T> records);
template <class T> void writeBlock(std::span<const T> records);
template <class T> void writeExtension(const RegisteredType& type, const T& value);
template <class T> void writeExtension(const T& value);
template <class T> void writeWithConverter(const T& value, const Converter<T>& converter);
template <class T> void writeField(StringView key, const T& value, const Converter<T>& converter);
template <Writable T> void writeWritable(const T& value);
template <Writable T> void writeField(StringView key, const T& value); // ConditionalWritable may skip
```

* `T` is found by the per-`T` token of ADR 0010: `RegisteredType::isType<T>()`, the registry's
  `getStruct<T>()`/`getExtension<T>()` for the lookup forms. Exactly one match is a registration
  invariant (`canRegisterStruct<T>`/`canRegisterExtension<T>` reject a second one), so the
  lookup cannot be ambiguous. The missing lookup is a precondition (asserted), like the C#
  `Registry().GetStruct<T>()` throwing `InvalidOperationException`.
* Preconditions (asserted in debug, undefined in release): the type is a struct/extension of
  the right kind, bound to `T`, with a record of exactly `sizeof(T)`; a converter writes exactly
  one complete value. Every typed overload then calls a raw entry point
  (`writeStructRaw`/`writeBlockRaw`/`writeExtensionRaw`), so there is **one** encoding and the
  existing known-size check still applies.
* `writeExtension` encodes the payload with `WriterOptions::forPayload(type.registry())`: the C#
  `BJWriterOptions.ForPayload` (canonical, never interned, a 256-byte first buffer, the owning
  registry). It is an independent root with its own key and string tables (section 7.3).
  `Extension::fromTyped` uses the same options.
* `writeWithConverter` checks the C# "exactly one value" rule with `Writer::valueMark()` (values
  written at the current level, the root counting as one); `writeWritable` does the same.
* `Writable`/`ConditionalWritable` are concepts: `writeTo(Writer&) const` and
  `shouldWrite() const`. `writeField` skips the key *and* the value when `shouldWrite()` is
  false, exactly like the C# `Write(string, IBJConditionalWritable)`. C++ has no null object, so
  there is no "null writable writes Null" overload; a caller writes `writeNull()`.

### 3. Typed Reader overloads

```cpp
template <class T> Result<T> readStruct();                 // registry getStruct<T>()
template <class T> Result<T> readStruct(const RegisteredType& type);
template <class T> Result<std::vector<T>> readBlock();     // registry getStruct<T>()
template <class T> Result<std::vector<T>> readBlock(const RegisteredType& type);
template <class T> Result<Size> readBlockInto(std::span<T>);
template <class T> Result<Size> readBlockInto(const RegisteredType& type, std::span<T>);
template <class T> Result<T> readExtension();              // registry getExtension<T>()
template <class T> Result<T> readExtension(const RegisteredType& type);
template <class T> Result<T> readWithConverter(const Converter<T>& converter);
```

* `readStruct<T>(type)` accepts the C# forms and produces the C# codes and positions:
  * tag `10`: a different id is `CustomTypeMismatch` at the value start; a declared size that
    differs from the layout is `StructSizeMismatch` at the size varint; otherwise the bytes are
    copied into `T`;
  * an object with exactly the layout fields in any order, or an array with one value per field
    in order: a wrong count, an unknown field or a non-container token is `CustomTypeMismatch`
    (at the value start, or at the key for an unknown field); a field that cannot hold its
    value is `TypeMismatch`/`NumberOutOfRange` at the value's start.
  * Nothing else is accepted; a struct is never fabricated.
* The tolerant field rule is **one** implementation. The DOM path
  (`Value::asStruct<T>`, text JSON) calls `fillRecord`, which maps a DOM value to a
  `FieldValue` and calls `StructLayout::setField`; the streaming path reads the integer/float/
  bool body and calls the same `StructLayout::setField`. `setField` owns the field type and
  range rules, so the object/array form cannot drift from the DOM, text JSON or the tools.
  Integer fields defer `EndScalarAt` until `setField` accepted the value, so a rejected field
  reports the value's own path exactly like the C# `ReadRanged` (which restores `_pos` and
  throws before `EndScalarAt`). The diagnostic text is the shared `setField` wording
  (`Field "flags" (uint8) cannot hold 300.`), while the C# `ReadRanged` says
  (`300 does not fit in a byte.`); the code, limit, offset, path and position match and only the
  text differs. This is the documented exception to ADR 0005's verbatim-message rule: one field
  rule wins over a second message table.
* `readBlock<T>(type)` validates the header like `readBlockRaw` (including the registry size
  check), then checks the id (`CustomTypeMismatch`) and the record size (`StructSizeMismatch`)
  before copying one record per element. `readBlockInto` leaves the reader at the block's tag
  when the destination is too small: the C# `ArgumentException` is a caller-buffer condition, so
  C++ reports it as a **failure value with `ErrorCode::None`** (detail: "The block has N
  records, the destination room for M.", the block's offset and path) instead of an assert.
  This is the one operation that reports a caller condition through `Result`; it is not a
  format error, the reader stays usable, and the position guarantee is observable and tested.
  (`copyTo` on the DOM keeps the assert-only precondition: there is no reader state to protect.)
* `readExtension<T>(type)` checks the tag/id (`CustomTypeMismatch`), reads the length, and
  decodes the payload with a nested `Reader` that carries the same limits, the absolute payload
  offset and the type's registry, then applies `finish()`. A nested failure is returned and
  recorded on the outer reader (it is dead, like any failed read), with the nested error's
  offset and path; a success consumes the extension and counts it as one value. On failure the
  outer reader's position is unspecified (this implementation leaves it at the extension tag),
  unlike C#'s after-header position; no successful path is affected.
* `readWithConverter` reads through the converter on the same reader and asserts the C#
  "exactly one value" rule with depth + `remainingValues()`.
* The lookup forms require the reader to carry the registry (asserted); the resolved forms do
  not, so a registry-free reader can still decode a type the caller already resolved.

### 4. JSON converter payloads and the nesting cost

`BJJsonWriter.WriteExtension` (section 13):

* A known extension with a converter shows its payload as a bare value:
  `{"$name":<value>}` (tagged, with the value at depth + 1) or just `<value>` (untagged), decoded
  with `Extension::payloadAsValue()` under the default limits.
* A payload that does not decode as one value falls back to the raw `$ext` form, like the C#
  `catch (BJFormatException)`; it is not shown as `$bin`, because the type *has* a converter.
* A known extension without a converter keeps `{"$name":{"$bin":...}}`; an unknown id keeps
  `$ext`. Both are the pre-`PORT-012c` behaviour.
* Depth: each decoded payload level costs `ExtensionDepthCost = MaxTreeDepth / 32` (= 31) tree
  levels (`BJValueComparer.ExtensionDepthCost`), so a crafted chain of extensions cannot recurse
  without bound. The C# `InvalidOperationException` is the ADR 0005 precondition: the C++ writer
  asserts `depth + ExtensionDepthCost * nesting <= MaxTreeDepth` and is undefined past it.
  The counter is per `serializeJson` call and is restored on every normal exit.

`BJJsonParser.ParseNamedType` for a registered extension:

* with a converter: parse the bare payload value, write it with a canonical, registry-aware
  writer (`WriterOptions::forPayload(registered->registry())`) and store those bytes; the
  payload limit (`MaxBinaryBytes`) is checked afterwards, like C#;
* without a converter: require `{"$bin":...}` (any other payload is `JsonSyntax`);
* an unknown name stays `JsonSyntax` (the pre-existing behaviour).

The struct/block JSON forms are unchanged: the known-struct branch already used
`fillRecord`, which now lives in `dom/struct_conversion.hpp` and is shared with
`Value::asStruct<T>`; its codes, messages and tag-rewritten position are the ones of ADR 0009.

### 5. DOM and object conveniences

```cpp
Value::fromStruct<T>(const T&, const TypeRegistry&);
Value::fromBlock<T>(std::span<const T>, const TypeRegistry&);
Value::fromExtension<T>(const T&, const TypeRegistry&);
Value::asStruct<T>(const TypeRegistry&);           // struct -> StructValue::as<T>(registry);
                                                   // object/array -> fillRecord + layout
Value::tryGetStruct<T>(const TypeRegistry&, T&);   // false and T{} on failure
// C++ convenience (the C# BJObject has only TryGetStruct<T>):
Object::getStruct<T>(StringView key, const TypeRegistry&);
Object::tryGetStruct<T>(StringView key, const TypeRegistry&, T&);
```

A struct value resolves `T` through `StructValue::as<T>(registry)` (id, then size, then the
record); every other value goes through the layout. A missing object key reads as null and fails
the same way. `Object::getStruct<T>` is a C++ convenience equal to `obj[key].asStruct<T>`; the C#
`BJObject` offers only `TryGetStruct<T>`, so the getter has no C# counterpart. The factories are
the existing shared-payload factories; a value is never fabricated. `Document::types()` exposes
the registry `decodeContainer` was given, so `document.readRoot()` and its typed access can be
checked like the C# `BJDocument.Types`.

### 6. Error mapping and preconditions

| Situation | Code | Where |
|-----------|------|-------|
| another struct id / wrong object/array shape / unknown field | `CustomTypeMismatch` | `readStruct`, `Value::asStruct` |
| declared struct/block size differs from the layout | `StructSizeMismatch` | `readStruct`, `readBlock`, raw reads |
| another block id / another extension id | `CustomTypeMismatch` | `readBlock`, `readExtension` |
| a field does not fit its type | `TypeMismatch` / `NumberOutOfRange` | the shared `StructLayout::setField` |
| a converter payload is not one value | the converter's own `Error` | `readExtension`, `as<T>` |
| destination too small for `readBlockInto` | `None` (caller buffer, reader usable) | `readBlockInto` |

A rejected field uses the shared `StructLayout::setField` detail
(`Field "flags" (uint8) cannot hold 300.`); the C# `ReadRanged` spells
(`300 does not fit in a byte.`). Code, limit, offset and path match and only the diagnostic text
differs, the one documented exception to ADR 0005's verbatim-message rule.

Preconditions (asserted in debug, undefined in release): no registry for a lookup form; a type
not registered as that kind or bound to another `T`; a record whose size is not `sizeof(T)`; a
converter/writable that does not write or read exactly one value; a registry entry without a
converter for a typed extension.

### 7. Out of scope

The C# typed-array convenience overloads (`ReadInt32Array`, `ReadInt32ArrayInto`,
`ReadSingleArray`, `ReadSingleArrayInto`, `ReadDoubleArray`, `ReadBoolArray`, `ReadStringArray`,
`ReadGuidArray`, the `WriteArray(span<int>)` family and the keyed `WriteArray(key, span<T>)`
forms) remain `PORT-012d`. The core `writeTypedArrayRaw`/`readTypedArray` pair and the DOM
`TypedArray` already cover the format; `PORT-012d` adds the alloc-free and converted views.
No other C# typed operation is missing.

## Consequences

* The whole C# typed surface exists in C++ with the same bytes, values, codes and positions; no
  format rule is duplicated (`setField` and the raw writer entry points remain the only ones).
* The header split keeps the core headers acyclic; a caller that only streams values keeps the
  small API, and the typed layer is an opt-in include.
* `readBlockInto` reports the C# position guarantee as a value (`ErrorCode::None`) instead of a
  debug-only abort; every other precondition stays assert-only, so `ErrorCode` remains a pure
  format-error vocabulary apart from that one documented caller condition. The coordinator
  accepted this caller-buffer outcome and the `*_types`/`typed_dom` header split at review.
* The JSON writer no longer shows a converter-backed extension as `$bin`; a converter payload
  that is not a value falls back to `$ext`, so a malformed payload is never lost silently.
* A deeply nested extension chain is a precondition error in text JSON, not a stack overflow; a
  20-level chain still serializes.

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| Define the typed templates in `io/writer.hpp`/`io/reader.hpp` and include `types/registry.hpp` there | Closes the include cycle through `conversion/converter.hpp` (which needs a complete `Writer`/`Reader`). Forward declarations cannot satisfy the non-dependent `type.id()`/`converterAs<T>()` calls. |
| Free functions `writeStruct(writer, type, value)` in a typed header | A valid C++ shape, but it moves a C# `BJWriter`/`BJReader` operation off the object for no benefit; the out-of-class member template gives the same split with the natural call syntax. |
| Mechanically translate `IBJWritable`/`IBJConditionalWritable` into abstract base classes | Forces virtual dispatch and an owning reference for a two-method seam. Concepts accept any value type with `writeTo`/`shouldWrite`, including non-polymorphic ones, and keep the hot path inline. |
| `std::function` for `Writable` | Erases the one-method seam into a heap-allocating type and loses the "exactly one value" precondition's ability to name the type. |
| Assert on a too-small `readBlockInto` destination | Makes the C# position guarantee untestable (the harness cannot catch an abort) and gives the caller no recoverable signal. `ErrorCode::None` is explicit and leaves the reader usable; the DOM `copyTo` keeps its assert. |
| Duplicate the object/array field rules in the streaming reader | Two implementations of the same format rule is the defect ADR 0004 forbids; the reader builds a `FieldValue` and calls the one `StructLayout::setField`. |
| Show a converter-backed extension with a bad payload as `$bin` | C# falls back to the unknown `$ext` form; `$bin` is the *registered without converter* form and would misrepresent the payload. |
| Let the deep extension chain throw/abort the process | ADR 0005 maps the C# `InvalidOperationException` family to a precondition; the cost model is the C# `ExtensionDepthCost`, so the boundary is the reference one. |

## Verification

`binjson2.typed_io` (the twenty-first CTest target) ports the remaining `TypeRegistryTests`
cases: the typed struct round trip (registry lookup and resolved form, raw-equivalent bytes, DOM
`as<T>`/`tryGetStruct`), opaque structs/blocks without the registry and their re-encode, the
tolerant object/array read plus wrong shapes and field conversions (`Packed`, packed to 10
bytes), struct errors and the writer size predicate, the 100-record block (bytes, `toArray`,
`get`, layout field, `readBlockInto` with a too-small destination and an unchanged position), the
converter extension (typed writer/reader, the payload's own string table, JSON `$tag`/`$blob`
and `$ext`, parse round trip, `FromExtension<T>`), the 1100-level chain and the extension-depth
boundary, direct converters and the `Writable`/`ConditionalWritable` skip, `Document` typed root
access, `Value::asStruct<T>` for an object and an array, and the `FromStruct/FromBlock/
FromExtension<T>` factories. The `typed_io_struct_vector_regression` case reads the `struct_pt3`
`hex` from `spec/vectors/values.json` through the shared vector loader and requires the typed
writer to produce it (the same bytes the C# `TypeRegistryTests.StructRoundTrip` pins).

A focused C#/C++ differential (scratch programs, not committed) compared 29 lines covering the
typed struct bytes, DOM access, tolerant reads and their success positions, the
`CustomTypeMismatch`/`TypeMismatch`/`NumberOutOfRange` codes with offsets and paths, the 100-record
and empty block bytes, `readBlockInto` too-small/too-big/empty behaviour and the end position,
the extension bytes and every JSON form, `FromExtension`, and the nested-depth decision: **29/29
lines identical**. CTest reports 21/21 in Debug and Release on GCC 15.2 and MSVC (Visual Studio
18, `/W4 /permissive-`), warning-free; the suite also passes under MSVC AddressSanitizer
(`/fsanitize=address`, Debug) and a GCC `-fno-rtti` build, 21/21. The C# suite is unchanged at
556 passed, 2 skipped.

## Review note

Proposed by `cpp-porter` on 2026-12-11 and accepted by the coordinator after the independent
verification. The review confirmed the two shape points (the `ErrorCode::None` caller-buffer
outcome and the `*_types`/`typed_dom` header split) and fixed two documentation items:
`Object::getStruct<T>` is now described as the C++ convenience (the C# `BJObject` has only
`TryGetStruct<T>`), and the field-diagnostic and failed-nested-extension positions are recorded
as the documented divergences. Typed-array convenience overloads are `PORT-012d`, not this task.

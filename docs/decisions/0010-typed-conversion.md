# 0010 — Typed converters, type identity and the chrono adapter

* Status: accepted
* Date: 2026-12-11
* Owners: `cpp-porter` (proposal), coordinator (approval)
* Affects: C++ API (`CPP/include/binjson2/conversion/`, `types/`, `dom/`); no format change
* Answers: the typed-converter seam of `PORT-012b` and `Q-012` (the .NET `DateTime` surface)
* Depends on: [ADR 0004](0004-cpp-architecture.md), [ADR 0005](0005-cpp-error-model.md),
  [ADR 0006](0006-cpp-api-and-ownership.md), [ADR 0008](0008-dom-storage.md)
* Implementation: [`CPP/include/binjson2/conversion/converter.hpp`](../../CPP/include/binjson2/conversion/converter.hpp),
  [`CPP/include/binjson2/types/registry.hpp`](../../CPP/include/binjson2/types/registry.hpp),
  [`CPP/include/binjson2/dom/`](../../CPP/include/binjson2/dom/),
  [`CPP/tests/test_typed_converters.cpp`](../../CPP/tests/test_typed_converters.cpp)
* Out of scope (`PORT-012c`): typed `Writer`/`Reader` overloads, JSON converter payloads, and
  tolerant object/array → struct conversion

## Context

The C# reference completes the registered-type layer with three pieces the C++ port does not
have yet (`PORT-012` built the ids, names, layouts and size checks):

* `BJConverter<T>` — the seam for a type that cannot write itself. A registry stores one
  converter per registered extension (`BJExtensionType<T>.Converter`), and it can also be
  passed directly (`w.Write(value, converter)`, `r.Read(converter)`).
* `BJTypeRegistry.RegisterStruct<T>`/`RegisterExtension<T>` — binding a registry entry to a
  CLR type, which is the key of `GetStruct<T>`, `TryGetStruct<T>` and duplicate detection.
* Typed DOM access — `BJStruct.As<T>()`/`As<T>(registry)`, `BJBlock.Get<T>`/`ToArray<T>`/
  `ToArray<T>(registry)`/`CopyTo<T>`, `BJExtension.As<T>()`/`As<T>(registry)`/
  `PayloadAsValue`, plus `BJValue.FromDateTime`/`AsDateTime`.

C++ has no CLR type object and no `unmanaged` constraint. It must reproduce the behaviour and
the error codes, not the reflection machinery: identity can be a token, and "the memory layout
is exactly the record" is a documented caller promise checked at registration.

`spec/FORMAT.md` section 7 is the contract this layer exposes: a struct record is packed
little-endian without padding, a block repeats a record, an extension payload with a converter
is "an independent bare BinJson 2 value (own key and string tables)" (section 7.3), and
sections 12.2/12.3 define `UnknownType`, `CustomTypeMismatch` and `StructSizeMismatch`.

`Q-012` asks what to do with the .NET `DateTime` convenience surface. C++ has no `DateTime`;
`std::chrono::system_clock::time_point` is the obvious absolute instant, but its duration is
implementation-defined and a nanosecond `int64` clock (libstdc++) ends in year 2262, so it
cannot be the canonical type for a format whose timestamps cover years 1..9999. The format's
unit is whole milliseconds since the Unix epoch (section 8), and `BJTime.ToUnixMilliseconds`
drops sub-millisecond ticks **towards the past**, so a native-clock conversion must floor, not
truncate or round.
`BJValue.AsDateTime` refuses a value outside the .NET range
(`-62135596800000 .. 253402300799999`) with `NumberOutOfRange`.

The last question was the lifetime of a converter. C# stores an object reference in a sealed
registry; the registry is expected to live for the process and the converters with it. C++ can
own them (`shared_ptr`), copy them (`std::function`), or observe them (a raw pointer). Owning
adds an allocation and an atomic refcount per registration and makes "the same converter
object is shared" harder to test; `std::function` erases the virtual seam into a callable and
still forces a copy.

## Decision

### 1. `Converter<T>`: an abstract seam stored by non-owning pointer

```cpp
template <class T>
class Converter {
public:
    Converter() = default;
    Converter(const Converter&) = delete;            // reference semantics, like a C# object
    Converter& operator=(const Converter&) = delete;
    Converter(Converter&&) = delete;
    Converter& operator=(Converter&&) = delete;
    virtual ~Converter() = default;

    virtual void write(Writer& writer, const T& value) const = 0;
    [[nodiscard]] virtual Result<T> read(Reader& reader) const = 0;

    [[nodiscard]] Result<Value> toValue(const T& value) const;   // default DOM mapping
    [[nodiscard]] Result<T> fromValue(const Value& value) const; // default DOM mapping
};
```

* A registry entry stores `const void* converter()`, the address of the caller's
  `Converter<T>`. `TypeRegistry::registerExtension<T>(id, name, const Converter<T>&)` and
  `Extension::fromTyped<T>` use it; `payloadIsValue()` is exactly `converter() != nullptr`.
* **Lifetime:** the converter is **not owned** by the registry. The caller keeps it alive
  longer than the registry, and the registry must outlive every DOM value, `Reader`, `Writer`
  and typed call that uses it. A converter passed as a temporary is a lifetime bug; the header
  says so. This is the same non-owning rule the registry already has for its entries.
* Converters must be **stateless or thread-safe**: one instance is shared by every thread that
  reads or writes the registry (the C# contract). The registry itself is immutable after
  `seal()`.
* `write` must write exactly one complete value and `read` must read exactly one. The typed
  `Writer`/`Reader` overloads that check it are `PORT-012c`; the DOM wrappers here check the
  result where the C# default does (`finish()`, `TrailingBytes`).
* `toValue`/`fromValue` are **non-virtual** and mirror the C# defaults exactly: a default
  `Writer` (canonical, **no registry**) then `decodeValue(writtenBytes, ReadLimits::Trusted)`,
  and `encodeValue(value)` then a `Reader` with `ReadLimits::Trusted` (no registry), one value
  plus `finish()`. A payload that needs a registry is an extension payload and goes through
  `Extension`, not through this default. No C# converter in the repository overrides the pair,
  so making them non-virtual loses no reference behaviour and removes a virtual call.

### 2. Type identity: a per-`T` token, no RTTI

```cpp
namespace detail {
template <class T>
[[nodiscard]] const void* typeToken() noexcept
{
    static const char Token = 0;
    return &Token;
}
} // namespace detail
```

The address of a function-local static in a function template is one object per `T` per link
unit (the linker merges the COMDAT within it), so the pointer is a stable, cheap type key. No
`typeid`, no RTTI, no name mangling, and no ODR hazard within a link unit: the token is never
used as a symbol, only compared. A future shared-library split would need the registry and
every consumer of its tokens in one link unit; ADR 0006 keeps a single library, so that is not
a constraint today.

* `RegisteredType::typeKey()` is that token, or `nullptr` for a type registered without a C++
  type (the raw `registerStruct(id, name, layout)` / `registerExtension(id, name)` overloads).
* `RegisteredType::isType<T>()` compares it; `converterAs<T>()` returns the typed converter
  pointer after the same check.
* Registering the same C++ type twice is the C# `ArgumentException` family and a
  **precondition**: debug builds assert, release builds are undefined (ADR 0005 section 7).
  `canRegisterStruct<T>`/`canRegisterExtension<T>` are the non-asserting predicates a caller
  uses to validate configuration first. A type registered once as a struct cannot be
  registered again as an extension.
* Id and name remain the on-the-wire identity; the token is a process-local convenience key.
  A registry that carries no C++ type (tools, JSON-only callers) keeps working exactly as in
  `PORT-012`.

### 3. Typed structs: `T` requirements and memory access

`registerStruct<T>(id, name, layout)` and `StructValue::fromTyped<T>` are available only for
a `T` that:

* is `std::is_trivially_copyable_v<T>`;
* has `sizeof(T) == layout.size()`, the analogue of the `BJStructType<T>` constructor check
  (`"Struct Vec3 takes N bytes in memory and the layout of \"vec3\" M"`);
* runs on a little-endian host (`std::endian::native == std::endian::little`), which the C#
  reference also requires (`BJVersion.EnsurePlatform`).

The caller promises the **field order and padding** exactly like `BJStructType<T>`: a
`[StructLayout(LayoutKind.Sequential, Pack = 1)]` struct maps to a packed C++ struct, and a
type whose natural alignment adds padding fails the size check (the C# `Padded` case). The
assert reports a size or alignment mistake at registration, not at decode time.

Records move through `std::memcpy` only — from the value into the owned record and back —
never `reinterpret_cast`, so there is no misalignment or aliasing problem, and the format's
little-endian rule holds because the host is checked.

`std::bit_cast` over a byte array is the equivalent technique (same trivially-copyable and
same-size requirements); `memcpy` is used so the code reads like the C# `MemoryMarshal` calls.

"Compatible" is a pure predicate: `isStructCompatible<T>(layout)` returns false (instead of
asserting) for a wrong size, a non-trivially-copyable type or a big-endian host. Endianness and
`T` compatibility are therefore checked at typed registration (`isStructCompatible<T>`, asserted
by `registerStruct<T>`), and `fromTyped` relies on a typed registration: it asserts the matching
token and record size. The public `RegisteredType` constructor is the documented testing seam
for a type built without a registry; production code registers through `TypeRegistry`.

### 4. Error mapping and the precondition line

Typed access interprets bytes that already exist, so its failures are **data errors** and use
`Result<T>`, exactly where C# throws `BJFormatException`:

| Situation | Code | Where |
|-----------|------|-------|
| the struct/block/extension is opaque (`type() == nullptr`) | `UnknownType` | `as<T>()`, `get<T>`, `toArray<T>()`, `copyTo<T>`, `toObjects()`, `as<T>(limits)` |
| the attached type is bound to another C++ type (wrong token) | `CustomTypeMismatch` | the same entry points |
| the attached record size differs from `T`/the layout | `StructSizeMismatch` | `as<T>(registry)`, `toArray<T>(registry)` |
| `as<T>(registry)`/`toArray<T>(registry)` type id differs | `CustomTypeMismatch` | those two only |
| a field or payload value does not fit | `TypeMismatch`/`NumberOutOfRange` | field conversion, converter payloads (converter's own `Result`) |

Preconditions (the C# `ArgumentException`/`InvalidOperationException` family), asserted in
debug and undefined in release:

* registering a duplicate id/name/C++ type, an invalid name or a sealed registry;
* `registerStruct<T>` with a wrong size, a non-trivially-copyable `T` or a big-endian host;
* `getStruct<T>()`/`getExtension<T>()` for a type the registry does not have;
* `fromTyped` with a type of the wrong kind, a different token or a different size;
* `Block::copyTo<T>` with a destination smaller than `count()` (the C# `ArgumentException`);
* a converter that does not write one complete value in `Extension::fromTyped`, or one that
  does not consume one in `Extension::as<T>` (`finish()` asserts on an incomplete root, as in
  C#).

A wrong *registry* passed by the caller is still reported as a data error because C# reports it
that way and because the value's own id is what is being compared; the missing-type lookup
itself is the precondition.

Error details are C++-idiomatic: typed access says `as<T>`/`toArray<T>` and "not the requested
C++ type", while the C# message names the CLR type and the `As<T>` spelling. Code, limit,
offset (`-1`), path (empty) and the message shape
(`Code[/Limit][ at offset N][ (path)]: detail`) are the C# ones, so a differential compares
codes and shape rather than a CLR type name; this applies the ADR 0005 "verbatim message" rule
to a language that has no CLR type names.

### 5. Typed DOM access

* `StructValue::fromTyped<T>(const RegisteredType&, const T&)` copies `sizeof(T)` bytes;
  preconditions: struct kind, matching id/size/token.
* `StructValue::as<T>()`: opaque → `UnknownType`; wrong token → `CustomTypeMismatch`; else the
  record.
* `StructValue::as<T>(const TypeRegistry&)`: `types.getStruct<T>()` (precondition), id
  mismatch → `CustomTypeMismatch`, size mismatch → `StructSizeMismatch`.
* `Block::fromTyped<T>(const RegisteredType&, std::span<const T>)`;
  `Block::get<T>(index)` (type check first, then the index precondition, like C#);
  `Block::toArray<T>()`; `Block::toArray<T>(registry)`; `Block::copyTo<T>(span)`;
  `Block::toObjects()` (layout → object array; `UnknownType` when opaque). `record(index)`
  stays.
* `Extension::fromTyped<T>(const RegisteredType&, const T&)` writes the payload with a
  `Writer` whose options are `WriterOptions{}.withTypes(type.registry())`: a canonical,
  registry-aware, non-interning nested root, which is the C# `BJWriterOptions.ForPayload`.
* `Extension::as<T>(ReadLimits = {})` and `as<T>(const TypeRegistry&, ReadLimits = {})`
  decode the payload with a `Reader` that carries the type's registry and call `finish()`;
  `payloadAsValue(ReadLimits = {})` decodes it as a bare value with
  `type() ? type()->registry() : nullptr`, like `BJExtension.PayloadAsValue`.
* `Value` keeps its existing shared-payload factories; a typed value is
  `Value::structValue(std::make_shared<StructValue>(StructValue::fromTyped(...)))`, and the
  same for blocks and extensions. No new `Value` factory is required for parity.

### 6. `Q-012`: the `std::chrono` adapter

```cpp
namespace binjson2 {
using TimePoint = std::chrono::sys_time<std::chrono::milliseconds>;

class Value {
public:
    using TimePoint = binjson2::TimePoint;   // the same alias, spellable on the DOM type

    static constexpr Int64 MinDateTimeMilliseconds = -62135596800000LL;
    static constexpr Int64 MaxDateTimeMilliseconds = 253402300799999LL;

    [[nodiscard]] static Value fromTimePoint(TimePoint value) noexcept;
    [[nodiscard]] Result<TimePoint> asTimePoint() const;

    [[nodiscard]] static Value fromSystemClock(std::chrono::system_clock::time_point value) noexcept;
    [[nodiscard]] Result<std::chrono::system_clock::time_point> asSystemClock() const;
};
}
```

* `binjson2::TimePoint` (also spellable as `Value::TimePoint`) is `sys_time<milliseconds>`: a
  millisecond-resolution instant on the system clock. The format's unit is whole milliseconds
  (section 8) and an `Int64` millisecond count spans far more than years 1..9999, so this is the
  canonical timestamp type on every platform. It does not depend on the implementation-defined
  resolution of `system_clock`, whose 64-bit duration is only ±292 years around the epoch when
  it is nanosecond-based (libstdc++).
* `fromTimePoint` stores the millisecond count as-is; `TimePoint` is already whole milliseconds,
  so no flooring is needed and no range check is applied: the caller's instant is already a C#
  `DateTime` analogue. `asTimePoint` returns `TypeMismatch` for a non-timestamp and
  `NumberOutOfRange` outside `[MinDateTimeMilliseconds, MaxDateTimeMilliseconds]`. It never
  overflows, and an in-range value always converts.
* `fromSystemClock`/`asSystemClock` are the explicit convenience for callers that already hold a
  `std::chrono::system_clock::time_point`. `fromSystemClock` floors with
  `std::chrono::floor<std::chrono::milliseconds>`, which is the C# `ToUnixMilliseconds` rule
  (sub-millisecond digits dropped towards the past, so `-1 µs` is `-1 ms`); a `time_point` is
  already an absolute instant, so there is no `Local`/`Utc` conversion (the caller passes UTC,
  as `DateTimeKind.Utc` does in C#). `asSystemClock` applies the `asTimePoint` checks and then
  returns `NumberOutOfRange` when the instant is outside the platform clock's own representable
  range, instead of overflowing a signed duration. On MSVC's 100 ns clock that range is the
  whole .NET range; on a 1 ns clock (libstdc++) it ends in year 2262. The canonical API is never
  limited that way. The convenience is compiled only for a clock at least as fine as
  milliseconds (`ClockAtLeastMilliseconds`), so its millisecond conversion cannot overflow;
  libstdc++'s 1 ns and MSVC's 100 ns clocks satisfy it.
* The two range constants are public and the text-JSON module aliases them instead of keeping a
  second copy of the literals.
* No `DateTime` string convenience is added: text JSON already owns the `$time` grammar
  (ADR 0009), and a second parser/formatter would duplicate it.

### 7. Out of scope

The following stay in `PORT-012c` and are **not** implemented here:

* typed `Writer` overloads (`writeStruct<T>`, `writeBlock<T>`, `writeExtension<T>`,
  `write(value, converter)`, `IBJWritable` equivalents) and typed `Reader` overloads
  (`readStruct<T>`, `readBlock<T>`, `readExtension<T>`, `read(converter)`);
* the JSON converter-payload forms (`{"$name":…}` decoded through the converter) and the
  `$arr`/struct conversion inside the parser;
* tolerant `Value::asStruct<T>(registry)` that converts an object/array to a record. The
  C++ DOM keeps the strict `StructValue::as<T>`; a hand-written JSON object is converted by
  `PORT-012c`.

## Consequences

* One virtual seam, one pointer per registered extension, no ownership and no allocation in
  the registry. A converter can be a global, a member of an application system, or a `static`
  instance; tests can compare the stored address with the object.
* A temporary converter is a lifetime bug, and the registry/type lifetime rule is now
  explicit for three objects (registry, types, converter) instead of one.
* Registration-time mistakes (wrong size, padding, duplicate type) fail in debug at start-up
  rather than producing corrupt records at run time.
* `UnknownType`/`CustomTypeMismatch`/`StructSizeMismatch` now have exactly one implementation
  each per DOM payload type, and they are value errors, so tests compare codes.
* The canonical timestamp type is exact at the format's millisecond unit and covers the whole
  .NET range on every compiler. Only the `system_clock` convenience can be narrower (a
  nanosecond clock ends in 2262); it is explicit and does not grow a general date API.
* The text JSON module and the DOM share the .NET range constants; a change to one literal
  cannot drift from the other.
* `Q-012` is resolved. The `PORT-012c` items above are the only remaining typed surface.

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| `std::function<void(Writer&, const T&)>` + `std::function<Result<T>(Reader&)>` | Erases the two-method seam into two unrelated callables, forces a copy or a `shared_ptr` anyway, and makes a converter's identity unobservable. The virtual pair is smaller and faster. |
| `std::shared_ptr<const Converter<T>>` in the registry | Owns what the C# registry does not, adds an atomic refcount per registration, and still needs the same lifetime rule for the registry itself. Rejected; the registry is a start-up object. |
| A type-erased `IConverter` base with `void*` value parameters | Loses the typed `read`/`write` signatures, requires casts at every call, and duplicates the format's value types. The template seam is the C# design without the CLR. |
| `typeid(T)` / `std::type_index` | Requires RTTI (often disabled in games), can be slower, and gives a dependency on the runtime's type registry. The function-local static token is exact and free. |
| `sizeof(T)`/layout as the type identity | Two different structs with the same size would collide, and the same struct with a different layout would silently match. The token is exact. |
| Owning a copy of the converter in the registry | A converter is a polymorphic object; copying slices it or needs `clone()`. C# does not copy it either. |
| `std::chrono::system_clock::time_point` as the canonical type | Its duration is implementation-defined: a nanosecond `int64` (libstdc++) ends in year 2262, so it cannot represent years 1..9999 and would reject .NET-range instants C# `AsDateTime` accepts. Kept as the explicit `fromSystemClock`/`asSystemClock` convenience. |
| Truncating instead of flooring sub-milliseconds | Disagrees with `BJTime.ToUnixMilliseconds` for negative instants (`-1 µs` would be `0`), which the reference does not do. |
| A `DateTime`-like string API on `Value` | The `$time` grammar already exists once in text JSON (ADR 0009); a second one would drift and is not part of the binary format. |

## Verification

`binjson2.typed_converters` (the twentieth CTest target) covers the registry rules, a `Vec3`
struct round trip through a `Writer`/`Reader`/DOM, `as<T>`/`as<T>(registry)`, the opaque,
wrong-type and size-mismatch codes, block `fromTyped`/`get`/`toArray`/`copyTo`/`toObjects`, a
`Tag` converter payload (`payloadAsValue`, `as<T>`, `as<T>(registry)`, `toValue`/`fromValue`,
nested payloads, empty and large payloads), the canonical chrono round trip including the
.NET boundaries and a 2262+ instant, the `system_clock` convenience and its flooring, and the
`sizeof`/endianness preconditions. The existing reader, writer, container, DOM, registry and
text-JSON suites are unchanged and still pass. CTest reports 20/20 in Debug and Release on GCC
15.2 and MSVC, warning-free; the full suite also passes under MSVC AddressSanitizer
(`/fsanitize=address`, Debug), and a GCC `-fno-rtti` build passes 20/20, confirming the token
has no RTTI dependency.

The focused C#/C++ differential in the `PORT-012b` handoff compares encoded bytes, decoded
values and error codes for a struct, a block, an extension payload and the chrono table on GCC
and MSVC: the .NET min/max instants, a 2262+ instant on the nanosecond clock, the
sub-millisecond flooring cases, the -1 tick case and a non-timestamp. The canonical
`TimePoint` matches C# for the whole .NET range on both compilers; only the explicit
`fromSystemClock`/`asSystemClock` convenience is bounded by the platform clock.

## Review note

Proposed by `cpp-porter` on 2026-12-11 and accepted after the independent `qa-parity`
verification (14,394-line differential, 0 mismatches; MSVC ASan and GCC `-fno-rtti` 20/20).
The review changed the chrono decision from `system_clock::time_point` to
`sys_time<milliseconds>` so the canonical type covers the whole .NET range on every compiler,
kept `system_clock` as an explicit convenience with a compile-time resolution guard, and added
the notes on C++-idiomatic error details, registration-time endianness and the per-link-unit
token. `Q-012` is resolved by this acceptance; typed `Writer`/`Reader` and JSON converter
payloads remain `PORT-012c`.

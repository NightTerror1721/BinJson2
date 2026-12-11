#pragma once

// The owning BinJson 2 DOM value (spec/FORMAT.md, sections 3.1 and 3.2). The C# reference is
// BJValue plus its immutable payload classes.
//
// A Value is a value-semantics handle, like std::shared_ptr: copying it is cheap and shares
// the payload. A default-constructed Value is null. Scalars (null, bool, integer, float,
// timestamp) live inside the 32-byte handle and allocate nothing. Strings, binary, guids,
// typed arrays, structs, blocks and extensions point at an immutable shared payload; arrays
// and objects are mutable and shared, so `asArray()` returns the same container that every
// copy of the Value aliases, exactly like the C# class references (ADR 0008).
//
// Number model: an integer is one logical type over −2^63 … 2^64−1 held as raw bits plus a
// NumberKind. `uint64()` stores the Int64 kind when the value fits, the UInt64 kind otherwise
// (the C# FromUInt64 rule). A float keeps its width and its exact IEEE bits: 3 != 3.0,
// float32 1.5 != float64 1.5, and an integer is never a float.
//
// Errors: typed access reports `TypeMismatch` or `NumberOutOfRange` exactly where the C#
// accessors throw (ADR 0005). Mutating a frozen container or an out-of-range index is a
// programmer error: it asserts in debug builds and is undefined in release builds.
//
// Equality is deep (the C# BJValueComparer rules): object field order is ignored, array order
// is not, floats compare by bits (so -0 != 0 and a NaN equals the same NaN bits), and
// integers/floats of different width are different values.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/dom/guid.hpp>

#include <chrono>
#include <memory>
#include <optional>

namespace binjson2 {

class Array;
class Block;
class Extension;
class Object;
class StructValue;
class TypedArray;
class TypeRegistry;

// How a number is held inside a Value. Mirrors the C# BJNumberKind.
enum class NumberKind : UInt8 {
    None = 0,
    // −2^63 … 2^63−1.
    Int64,
    // 2^63 … 2^64−1 only: smaller values normalize to Int64.
    UInt64,
    Float32,
    Float64,
};

class Value final {
public:
    // The canonical timestamp instant (binjson2::TimePoint): a whole-millisecond system-clock
    // time point that covers the whole .NET DateTime range on every compiler (ADR 0010).
    using TimePoint = binjson2::TimePoint;

    // The logical type of a value (spec/FORMAT.md, section 3.1).
    enum class Kind : UInt8 {
        Null = 0,
        Bool,
        Integer,
        Float,
        String,
        Binary,
        Array,
        Object,
        TypedArray,
        Struct,
        Block,
        Extension,
        Guid,
        Timestamp,
    };

    // ------------------------------------------------------------------ lifetime

    // A null value: the C# default(BJValue).
    Value() = default;
    Value(const Value&) = default;
    Value& operator=(const Value&) = default;
    Value(Value&&) noexcept = default;
    Value& operator=(Value&&) noexcept = default;
    ~Value() = default;

    // ------------------------------------------------------------------ construction

    [[nodiscard]] static Value nullValue() noexcept;
    [[nodiscard]] static Value boolean(bool value) noexcept;
    [[nodiscard]] static Value int64(Int64 value) noexcept;
    // Int64 kind when the value fits, UInt64 otherwise (the C# FromUInt64 rule).
    [[nodiscard]] static Value uint64(UInt64 value) noexcept;
    [[nodiscard]] static Value float32(Float32 value) noexcept;
    // Stores the low 32 IEEE bits (sign-extended, like C#) so NaN payloads and -0 survive.
    [[nodiscard]] static Value float32Bits(UInt32 bits) noexcept;
    [[nodiscard]] static Value float64(Float64 value) noexcept;
    [[nodiscard]] static Value float64Bits(UInt64 bits) noexcept;
    [[nodiscard]] static Value string(StringView value);
    // Copies the bytes into the owned payload.
    [[nodiscard]] static Value binary(Bytes value);
    [[nodiscard]] static Value guid(const Guid& value);
    // Milliseconds since 1970-01-01T00:00:00Z. A timestamp is the logical value and the
    // format's unit (section 8); fromTimePoint/asTimePoint use the canonical TimePoint and
    // fromSystemClock/asSystemClock map the platform clock (Q-012).
    [[nodiscard]] static Value timestamp(Int64 unixMilliseconds) noexcept;

    // The .NET DateTime range in Unix milliseconds: 0001-01-01T00:00:00Z to the last whole
    // millisecond of 9999-12-31T23:59:59Z (spec/FORMAT.md, section 13). The text-JSON module
    // aliases these instead of keeping a second copy of the literals.
    static constexpr Int64 MinDateTimeMilliseconds = -62135596800000LL;
    static constexpr Int64 MaxDateTimeMilliseconds = 253402300799999LL;

    // A timestamp from a whole-millisecond instant (Q-012, ADR 0010). TimePoint is
    // sys_time<milliseconds>, the format's unit; it covers the whole .NET range on every
    // compiler. The count is stored as-is: the type is already whole milliseconds, so no
    // flooring is needed and no range check is applied.
    [[nodiscard]] static Value fromTimePoint(TimePoint value) noexcept;

    // A timestamp from the platform's system clock, flooring sub-millisecond digits towards the
    // past like BJTime.ToUnixMilliseconds. A time_point is already an absolute instant, so no
    // local-time conversion is applied. This is the convenience for callers that already hold a
    // system_clock::time_point; TimePoint is the canonical type.
    [[nodiscard]] static Value fromSystemClock(
        std::chrono::system_clock::time_point value) noexcept;

    // A new, empty array/object.
    [[nodiscard]] static Value array();
    [[nodiscard]] static Value object();
    // Share an existing container. A null pointer gives the null value (the C# FromArray(null)).
    [[nodiscard]] static Value array(std::shared_ptr<Array> value);
    [[nodiscard]] static Value object(std::shared_ptr<Object> value);
    [[nodiscard]] static Value typedArray(std::shared_ptr<TypedArray> value);
    [[nodiscard]] static Value structValue(std::shared_ptr<StructValue> value);
    [[nodiscard]] static Value block(std::shared_ptr<Block> value);
    [[nodiscard]] static Value extension(std::shared_ptr<Extension> value);

    // ------------------------------------------------------------------ typed values (defined in dom/typed_dom.hpp)

    // A struct of the type `types` has registered for T (the C# BJValue.FromStruct<T>).
    // Precondition, asserted: T is registered there as a struct whose record is sizeof(T) bytes.
    template <class T>
    [[nodiscard]] static Value fromStruct(const T& value, const TypeRegistry& types);
    // A block of the type `types` has registered for T (the C# BJValue.FromBlock<T>).
    template <class T>
    [[nodiscard]] static Value fromBlock(std::span<const T> records, const TypeRegistry& types);
    // An extension encoded by the converter `types` has registered for T (the C#
    // BJValue.FromExtension<T>).
    template <class T>
    [[nodiscard]] static Value fromExtension(const T& value, const TypeRegistry& types);

    // ------------------------------------------------------------------ inspection

    [[nodiscard]] Kind kind() const noexcept { return _kind; }
    // For an integer or float, how the number is held; NumberKind::None otherwise.
    [[nodiscard]] NumberKind numberKind() const noexcept { return _numberKind; }

    [[nodiscard]] bool isNull() const noexcept { return _kind == Kind::Null; }
    [[nodiscard]] bool isBool() const noexcept { return _kind == Kind::Bool; }
    [[nodiscard]] bool isInteger() const noexcept { return _kind == Kind::Integer; }
    [[nodiscard]] bool isFloat() const noexcept { return _kind == Kind::Float; }
    [[nodiscard]] bool isNumber() const noexcept
    {
        return _kind == Kind::Integer || _kind == Kind::Float;
    }
    [[nodiscard]] bool isString() const noexcept { return _kind == Kind::String; }
    [[nodiscard]] bool isBinary() const noexcept { return _kind == Kind::Binary; }
    [[nodiscard]] bool isArray() const noexcept { return _kind == Kind::Array; }
    [[nodiscard]] bool isObject() const noexcept { return _kind == Kind::Object; }
    [[nodiscard]] bool isTypedArray() const noexcept { return _kind == Kind::TypedArray; }
    [[nodiscard]] bool isStruct() const noexcept { return _kind == Kind::Struct; }
    [[nodiscard]] bool isBlock() const noexcept { return _kind == Kind::Block; }
    [[nodiscard]] bool isExtension() const noexcept { return _kind == Kind::Extension; }
    [[nodiscard]] bool isGuid() const noexcept { return _kind == Kind::Guid; }
    [[nodiscard]] bool isTimestamp() const noexcept { return _kind == Kind::Timestamp; }

    // Raw 64-bit payload: the integer or timestamp value, the float bits, or the bool (0/1).
    // A float32 keeps its 32 bits sign-extended into the payload, like the C# long Bits.
    [[nodiscard]] UInt64 bits() const noexcept { return _bits; }

    // ------------------------------------------------------------------ strict accessors

    [[nodiscard]] Result<bool> asBool() const;
    [[nodiscard]] Result<Int64> asInt64() const;
    [[nodiscard]] Result<UInt64> asUInt64() const;
    [[nodiscard]] Result<Int8> asInt8() const;
    [[nodiscard]] Result<Int16> asInt16() const;
    [[nodiscard]] Result<Int32> asInt32() const;
    [[nodiscard]] Result<UInt8> asUInt8() const;
    [[nodiscard]] Result<UInt16> asUInt16() const;
    [[nodiscard]] Result<UInt32> asUInt32() const;

    // Any number as a float (64-bit floats and big integers rounded), like the C# AsSingle.
    [[nodiscard]] Result<Float32> asFloat32() const;
    // Any number as a double, like the C# AsDouble.
    [[nodiscard]] Result<Float64> asFloat64() const;

    // A view into the owned string, valid while this Value and the string payload are alive.
    [[nodiscard]] Result<StringView> asString() const;
    // The string, or an empty optional for a null value; TypeMismatch for anything else.
    [[nodiscard]] Result<std::optional<StringView>> asStringOrNull() const;
    [[nodiscard]] Result<Bytes> asBinary() const;
    [[nodiscard]] Result<Guid> asGuid() const;
    [[nodiscard]] Result<Int64> asTimestamp() const;

    // The timestamp as a whole-millisecond instant (Q-012, ADR 0010). TypeMismatch for a
    // non-timestamp; NumberOutOfRange outside the .NET DateTime range. TimePoint covers the
    // whole .NET range on every compiler, so an in-range value always converts and never
    // overflows.
    [[nodiscard]] Result<TimePoint> asTimePoint() const;

    // The timestamp as the platform's system clock. TypeMismatch / NumberOutOfRange as
    // asTimePoint, and NumberOutOfRange when the .NET-range instant is outside this clock's own
    // representable range (a 1 ns int64 clock ends in year 2262; MSVC's 100 ns clock holds the
    // whole .NET range). It never overflows a signed duration.
    [[nodiscard]] Result<std::chrono::system_clock::time_point> asSystemClock() const;

    // The referenced containers. A const Value still yields a mutable pointer, exactly like
    // the C# readonly struct: the handle is const, not the shared container.
    [[nodiscard]] Result<Array*> asArray() const;
    [[nodiscard]] Result<Object*> asObject() const;
    [[nodiscard]] Result<const TypedArray*> asTypedArray() const;
    [[nodiscard]] Result<const StructValue*> asStruct() const;
    [[nodiscard]] Result<const Block*> asBlock() const;
    [[nodiscard]] Result<const Extension*> asExtension() const;

    // ------------------------------------------------------------------ tolerant accessors

    // The C# TryGet* rules. A failed conversion still writes the C# out value.
    [[nodiscard]] bool tryGetBool(bool& value) const noexcept;
    [[nodiscard]] bool tryGetInt64(Int64& value) const noexcept;
    [[nodiscard]] bool tryGetUInt64(UInt64& value) const noexcept;
    [[nodiscard]] bool tryGetInt32(Int32& value) const noexcept;
    [[nodiscard]] bool tryGetUInt32(UInt32& value) const noexcept;
    [[nodiscard]] bool tryGetFloat32(Float32& value) const noexcept;
    [[nodiscard]] bool tryGetFloat64(Float64& value) const noexcept;
    [[nodiscard]] bool tryGetString(StringView& value) const noexcept;
    [[nodiscard]] bool tryGetArray(Array*& value) const noexcept;
    [[nodiscard]] bool tryGetObject(Object*& value) const noexcept;
    [[nodiscard]] bool tryGetTypedArray(const TypedArray*& value) const noexcept;

    // ------------------------------------------------------------------ typed struct access (defined in dom/typed_dom.hpp)

    // The value as T, resolved through `types` by the C++ type. A struct goes through
    // StructValue::as<T>(types); an object with exactly the layout fields or an array with one
    // value per field is converted through the layout (the C# BJValue.AsStruct<T>). Errors:
    // CustomTypeMismatch for a wrong shape, TypeMismatch / NumberOutOfRange for a field.
    // Precondition, asserted: T is registered in `types` as a struct.
    template <class T>
    [[nodiscard]] Result<T> asStruct(const TypeRegistry& types) const;

    // asStruct<T>, or false with `value` set to T{} on any failure (the C# TryGetStruct<T>).
    template <class T>
    [[nodiscard]] bool tryGetStruct(const TypeRegistry& types, T& value) const;

    // ------------------------------------------------------------------ tree operations

    // Deep equality (the C# BJValueComparer.DeepEquals rules).
    [[nodiscard]] bool equals(const Value& other) const;
    // Equality-consistent hash: equal values hash equal, object field order is ignored.
    [[nodiscard]] UInt64 hash() const;
    // Makes every reachable array and object read-only, recursively. Cannot be undone; a
    // cycle terminates because a container is marked before its children are visited. const on
    // the handle: it mutates the shared containers, not the Value (the C# Freeze).
    void freeze() const;
    // A copy that shares no mutable container with this value. Immutable payloads (string,
    // binary, guid, typed array, struct, block, extension) are immutable and therefore shared.
    [[nodiscard]] Value deepClone() const;

    friend bool operator==(const Value& left, const Value& right) { return left.equals(right); }
    friend bool operator!=(const Value& left, const Value& right) { return !left.equals(right); }

private:
    Value(Kind kind, NumberKind numberKind, UInt64 bits, std::shared_ptr<void> reference) noexcept;

    [[nodiscard]] Result<Int64> ranged(Int64 minimum, Int64 maximum, StringView what) const;
    [[nodiscard]] String describe() const;
    [[nodiscard]] Error mismatch(StringView expected) const;
    [[nodiscard]] Error outOfRange(StringView what) const;

    UInt64 _bits = 0;
    Kind _kind = Kind::Null;
    NumberKind _numberKind = NumberKind::None;
    std::shared_ptr<void> _reference{};
};

} // namespace binjson2

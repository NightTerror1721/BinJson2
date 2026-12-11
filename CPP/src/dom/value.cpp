#include <binjson2/dom/value.hpp>

#include <binjson2/dom/array.hpp>
#include <binjson2/dom/block.hpp>
#include <binjson2/dom/extension.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_value.hpp>
#include <binjson2/dom/typed_array.hpp>

#include <dom/tree_ops.hpp>

#include <array>
#include <bit>
#include <charconv>
#include <chrono>
#include <limits>
#include <string_view>
#include <system_error>
#include <utility>

namespace binjson2 {

namespace {

constexpr Size MaxFloatText = 64;

// Shortest round-trip text of a floating-point value, for a diagnostic detail only.
template <class T>
[[nodiscard]] String floatText(T value)
{
    std::array<char, MaxFloatText> buffer{};
    const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (result.ec != std::errc{})
    {
        return {};
    }
    return String{StringView{buffer.data(), static_cast<Size>(result.ptr - buffer.data())}};
}

// The native-clock convenience (fromSystemClock/asSystemClock) converts between whole
// milliseconds and system_clock::duration. On a clock coarser than a millisecond,
// duration_cast would multiply an int64 by the period and overflow (undefined behaviour), so
// the convenience is restricted at compile time to a clock at least as fine as milliseconds:
// num/den <= 1/1000, compared as num <= den / 1000 so the check itself cannot overflow. Every
// supported toolchain satisfies it (libstdc++ 1 ns, MSVC 100 ns). The canonical TimePoint does
// not need this check.
constexpr bool ClockAtLeastMilliseconds =
    std::chrono::system_clock::period::num <= std::chrono::system_clock::period::den / 1000;

// The smallest and largest whole Unix millisecond a system_clock time_point can represent. The
// duration is implementation-defined (100 ns on MSVC, 1 ns in libstdc++), so asSystemClock must
// not duration_cast a .NET-range instant into it without this check: the multiplication would
// overflow int64 on a nanosecond clock after year 2262. The canonical TimePoint does not need
// this check.
[[nodiscard]] Int64 clockMinMilliseconds() noexcept
{
    static const Int64 value = static_cast<Int64>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::duration::min())
            .count());
    return value;
}

[[nodiscard]] Int64 clockMaxMilliseconds() noexcept
{
    static const Int64 value = static_cast<Int64>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::duration::max())
            .count());
    return value;
}

[[nodiscard]] String typeText(Value::Kind kind)
{
    switch (kind)
    {
        case Value::Kind::Null: return "null";
        case Value::Kind::Bool: return "bool";
        case Value::Kind::Integer: return "integer";
        case Value::Kind::Float: return "float";
        case Value::Kind::String: return "string";
        case Value::Kind::Binary: return "binary data";
        case Value::Kind::Array: return "array";
        case Value::Kind::Object: return "object";
        case Value::Kind::TypedArray: return "typed array";
        case Value::Kind::Struct: return "struct";
        case Value::Kind::Block: return "block";
        case Value::Kind::Extension: return "extension";
        case Value::Kind::Guid: return "guid";
        case Value::Kind::Timestamp: return "timestamp";
    }
    return "value";
}

} // namespace

// ---------------------------------------------------------------------------- lifetime

Value::Value(Kind kind, NumberKind numberKind, UInt64 bits,
             std::shared_ptr<void> reference) noexcept
    : _bits{bits}, _kind{kind}, _numberKind{numberKind}, _reference{std::move(reference)}
{
}

// ---------------------------------------------------------------------------- construction

Value Value::nullValue() noexcept
{
    return Value{};
}

Value Value::boolean(bool value) noexcept
{
    return Value{Kind::Bool, NumberKind::None, value ? UInt64{1} : UInt64{0}, nullptr};
}

Value Value::int64(Int64 value) noexcept
{
    return Value{Kind::Integer, NumberKind::Int64, std::bit_cast<UInt64>(value), nullptr};
}

Value Value::uint64(UInt64 value) noexcept
{
    if (value <= static_cast<UInt64>(std::numeric_limits<Int64>::max()))
    {
        return int64(static_cast<Int64>(value));
    }
    return Value{Kind::Integer, NumberKind::UInt64, value, nullptr};
}

Value Value::float32(Float32 value) noexcept
{
    return float32Bits(std::bit_cast<UInt32>(value));
}

Value Value::float32Bits(UInt32 bits) noexcept
{
    // The C# reference stores SingleToInt32Bits (an int) in a long, so a negative float32 is
    // sign-extended. Keeping the same payload makes the failed TryGet* out values identical.
    const UInt64 payload = static_cast<UInt64>(static_cast<Int64>(static_cast<Int32>(bits)));
    return Value{Kind::Float, NumberKind::Float32, payload, nullptr};
}

Value Value::float64(Float64 value) noexcept
{
    return float64Bits(std::bit_cast<UInt64>(value));
}

Value Value::float64Bits(UInt64 bits) noexcept
{
    return Value{Kind::Float, NumberKind::Float64, bits, nullptr};
}

Value Value::string(StringView value)
{
    return Value{Kind::String, NumberKind::None, 0, std::make_shared<String>(value)};
}

Value Value::binary(Bytes value)
{
    auto bytes = std::make_shared<ByteVector>();
    if (!value.empty())
    {
        bytes->assign(value.begin(), value.end());
    }
    return Value{Kind::Binary, NumberKind::None, 0, std::move(bytes)};
}

Value Value::guid(const Guid& value)
{
    return Value{Kind::Guid, NumberKind::None, 0, std::make_shared<Guid>(value)};
}

Value Value::timestamp(Int64 unixMilliseconds) noexcept
{
    return Value{Kind::Timestamp, NumberKind::None, std::bit_cast<UInt64>(unixMilliseconds),
                 nullptr};
}

Value Value::fromTimePoint(TimePoint value) noexcept
{
    // TimePoint is sys_time<milliseconds>: already the format's unit, so the count is the
    // timestamp and no flooring or range check is needed.
    return timestamp(static_cast<Int64>(value.time_since_epoch().count()));
}

Value Value::fromSystemClock(std::chrono::system_clock::time_point value) noexcept
{
    static_assert(ClockAtLeastMilliseconds,
                  "fromSystemClock/asSystemClock require a system_clock at least as fine as "
                  "milliseconds");
    // floor, not duration_cast: BJTime.ToUnixMilliseconds drops sub-millisecond ticks towards the
    // past, so -1 microsecond is -1 millisecond, not 0.
    return fromTimePoint(std::chrono::floor<std::chrono::milliseconds>(value));
}

Value Value::array()
{
    return array(std::make_shared<Array>());
}

Value Value::object()
{
    return object(std::make_shared<Object>());
}

Value Value::array(std::shared_ptr<Array> value)
{
    if (!value)
    {
        return Value{};
    }
    return Value{Kind::Array, NumberKind::None, 0, std::move(value)};
}

Value Value::object(std::shared_ptr<Object> value)
{
    if (!value)
    {
        return Value{};
    }
    return Value{Kind::Object, NumberKind::None, 0, std::move(value)};
}

Value Value::typedArray(std::shared_ptr<TypedArray> value)
{
    if (!value)
    {
        return Value{};
    }
    return Value{Kind::TypedArray, NumberKind::None, 0, std::move(value)};
}

Value Value::structValue(std::shared_ptr<StructValue> value)
{
    if (!value)
    {
        return Value{};
    }
    return Value{Kind::Struct, NumberKind::None, 0, std::move(value)};
}

Value Value::block(std::shared_ptr<Block> value)
{
    if (!value)
    {
        return Value{};
    }
    return Value{Kind::Block, NumberKind::None, 0, std::move(value)};
}

Value Value::extension(std::shared_ptr<Extension> value)
{
    if (!value)
    {
        return Value{};
    }
    return Value{Kind::Extension, NumberKind::None, 0, std::move(value)};
}

// ---------------------------------------------------------------------------- strict accessors

Result<bool> Value::asBool() const
{
    if (_kind != Kind::Bool)
    {
        return std::unexpected(mismatch("a bool"));
    }
    return _bits != 0;
}

Result<Int64> Value::asInt64() const
{
    if (_kind != Kind::Integer)
    {
        return std::unexpected(mismatch("an integer"));
    }
    if (_numberKind == NumberKind::UInt64)
    {
        return std::unexpected(outOfRange("a long"));
    }
    return std::bit_cast<Int64>(_bits);
}

Result<UInt64> Value::asUInt64() const
{
    if (_kind != Kind::Integer)
    {
        return std::unexpected(mismatch("an integer"));
    }
    if (_numberKind == NumberKind::Int64 &&
        _bits > static_cast<UInt64>(std::numeric_limits<Int64>::max()))
    {
        return std::unexpected(outOfRange("a ulong"));
    }
    return _bits;
}

Result<Int64> Value::ranged(Int64 minimum, Int64 maximum, StringView what) const
{
    const auto value = asInt64();
    if (!value)
    {
        return std::unexpected(value.error());
    }
    if (*value < minimum || *value > maximum)
    {
        return std::unexpected(outOfRange(what));
    }
    return *value;
}

Result<Int8> Value::asInt8() const
{
    const auto value = ranged(std::numeric_limits<Int8>::min(),
                              std::numeric_limits<Int8>::max(), "a signed byte");
    if (!value)
    {
        return std::unexpected(value.error());
    }
    return static_cast<Int8>(*value);
}

Result<Int16> Value::asInt16() const
{
    const auto value = ranged(std::numeric_limits<Int16>::min(),
                              std::numeric_limits<Int16>::max(), "a short");
    if (!value)
    {
        return std::unexpected(value.error());
    }
    return static_cast<Int16>(*value);
}

Result<Int32> Value::asInt32() const
{
    const auto value = ranged(std::numeric_limits<Int32>::min(),
                              std::numeric_limits<Int32>::max(), "an int");
    if (!value)
    {
        return std::unexpected(value.error());
    }
    return static_cast<Int32>(*value);
}

Result<UInt8> Value::asUInt8() const
{
    const auto value = ranged(0, std::numeric_limits<UInt8>::max(), "a byte");
    if (!value)
    {
        return std::unexpected(value.error());
    }
    return static_cast<UInt8>(*value);
}

Result<UInt16> Value::asUInt16() const
{
    const auto value = ranged(0, std::numeric_limits<UInt16>::max(), "a ushort");
    if (!value)
    {
        return std::unexpected(value.error());
    }
    return static_cast<UInt16>(*value);
}

Result<UInt32> Value::asUInt32() const
{
    const auto value = ranged(0, std::numeric_limits<UInt32>::max(), "a uint");
    if (!value)
    {
        return std::unexpected(value.error());
    }
    return static_cast<UInt32>(*value);
}

Result<Float32> Value::asFloat32() const
{
    Float32 value = 0;
    if (!tryGetFloat32(value))
    {
        return std::unexpected(mismatch("a number"));
    }
    return value;
}

Result<Float64> Value::asFloat64() const
{
    Float64 value = 0;
    if (!tryGetFloat64(value))
    {
        return std::unexpected(mismatch("a number"));
    }
    return value;
}

Result<StringView> Value::asString() const
{
    if (_kind != Kind::String)
    {
        return std::unexpected(mismatch("a string"));
    }
    const auto* text = static_cast<const String*>(_reference.get());
    return StringView{*text};
}

Result<std::optional<StringView>> Value::asStringOrNull() const
{
    if (_kind == Kind::Null)
    {
        return std::optional<StringView>{};
    }
    if (_kind != Kind::String)
    {
        return std::unexpected(mismatch("a string"));
    }
    const auto* text = static_cast<const String*>(_reference.get());
    return std::optional<StringView>{StringView{*text}};
}

Result<Bytes> Value::asBinary() const
{
    if (_kind != Kind::Binary)
    {
        return std::unexpected(mismatch("binary data"));
    }
    const auto* bytes = static_cast<const ByteVector*>(_reference.get());
    return Bytes{bytes->data(), bytes->size()};
}

Result<Guid> Value::asGuid() const
{
    if (_kind != Kind::Guid)
    {
        return std::unexpected(mismatch("a guid"));
    }
    return *static_cast<const Guid*>(_reference.get());
}

Result<Int64> Value::asTimestamp() const
{
    if (_kind != Kind::Timestamp)
    {
        return std::unexpected(mismatch("a timestamp"));
    }
    return std::bit_cast<Int64>(_bits);
}

Result<TimePoint> Value::asTimePoint() const
{
    const auto milliseconds = asTimestamp();
    if (!milliseconds)
    {
        return std::unexpected(milliseconds.error());
    }
    if (*milliseconds < MinDateTimeMilliseconds || *milliseconds > MaxDateTimeMilliseconds)
    {
        return std::unexpected(outOfRange("a DateTime"));
    }
    return TimePoint{std::chrono::milliseconds{*milliseconds}};
}

Result<std::chrono::system_clock::time_point> Value::asSystemClock() const
{
    static_assert(ClockAtLeastMilliseconds,
                  "fromSystemClock/asSystemClock require a system_clock at least as fine as "
                  "milliseconds");
    const auto instant = asTimePoint();
    if (!instant)
    {
        return std::unexpected(instant.error());
    }

    const Int64 milliseconds = instant->time_since_epoch().count();
    if (milliseconds < clockMinMilliseconds() || milliseconds > clockMaxMilliseconds())
    {
        return std::unexpected(
            Error{ErrorCode::NumberOutOfRange,
                  "timestamp " + std::to_string(milliseconds) +
                      " is outside the range of std::chrono::system_clock."});
    }
    return std::chrono::system_clock::time_point{
        std::chrono::duration_cast<std::chrono::system_clock::duration>(
            instant->time_since_epoch())};
}

Result<Array*> Value::asArray() const
{
    if (_kind != Kind::Array)
    {
        return std::unexpected(mismatch("an array"));
    }
    return static_cast<Array*>(_reference.get());
}

Result<Object*> Value::asObject() const
{
    if (_kind != Kind::Object)
    {
        return std::unexpected(mismatch("an object"));
    }
    return static_cast<Object*>(_reference.get());
}

Result<const TypedArray*> Value::asTypedArray() const
{
    if (_kind != Kind::TypedArray)
    {
        return std::unexpected(mismatch("a typed array"));
    }
    return static_cast<const TypedArray*>(_reference.get());
}

Result<const StructValue*> Value::asStruct() const
{
    if (_kind != Kind::Struct)
    {
        return std::unexpected(mismatch("a struct"));
    }
    return static_cast<const StructValue*>(_reference.get());
}

Result<const Block*> Value::asBlock() const
{
    if (_kind != Kind::Block)
    {
        return std::unexpected(mismatch("a block"));
    }
    return static_cast<const Block*>(_reference.get());
}

Result<const Extension*> Value::asExtension() const
{
    if (_kind != Kind::Extension)
    {
        return std::unexpected(mismatch("an extension"));
    }
    return static_cast<const Extension*>(_reference.get());
}

// ---------------------------------------------------------------------------- tolerant accessors

bool Value::tryGetBool(bool& value) const noexcept
{
    value = _bits != 0;
    return _kind == Kind::Bool;
}

bool Value::tryGetInt64(Int64& value) const noexcept
{
    value = std::bit_cast<Int64>(_bits);
    return _kind == Kind::Integer && _numberKind == NumberKind::Int64;
}

bool Value::tryGetUInt64(UInt64& value) const noexcept
{
    value = _bits;
    return _kind == Kind::Integer &&
           (_numberKind == NumberKind::UInt64 ||
            _bits <= static_cast<UInt64>(std::numeric_limits<Int64>::max()));
}

bool Value::tryGetInt32(Int32& value) const noexcept
{
    Int64 wide = 0;
    const bool ok = tryGetInt64(wide) && wide >= std::numeric_limits<Int32>::min() &&
                    wide <= std::numeric_limits<Int32>::max();
    value = ok ? static_cast<Int32>(wide) : 0;
    return ok;
}

bool Value::tryGetUInt32(UInt32& value) const noexcept
{
    Int64 wide = 0;
    const bool ok = tryGetInt64(wide) && wide >= 0 &&
                    static_cast<UInt64>(wide) <= std::numeric_limits<UInt32>::max();
    value = ok ? static_cast<UInt32>(wide) : 0;
    return ok;
}

bool Value::tryGetFloat32(Float32& value) const noexcept
{
    switch (_numberKind)
    {
        case NumberKind::Int64:
            value = static_cast<Float32>(std::bit_cast<Int64>(_bits));
            return true;
        case NumberKind::UInt64:
            value = static_cast<Float32>(_bits);
            return true;
        case NumberKind::Float32:
            value = std::bit_cast<Float32>(static_cast<UInt32>(_bits));
            return true;
        case NumberKind::Float64:
            value = static_cast<Float32>(std::bit_cast<Float64>(_bits));
            return true;
        case NumberKind::None:
            break;
    }
    value = 0;
    return false;
}

bool Value::tryGetFloat64(Float64& value) const noexcept
{
    switch (_numberKind)
    {
        case NumberKind::Int64:
            value = static_cast<Float64>(std::bit_cast<Int64>(_bits));
            return true;
        case NumberKind::UInt64:
            value = static_cast<Float64>(_bits);
            return true;
        case NumberKind::Float32:
            value = static_cast<Float64>(std::bit_cast<Float32>(static_cast<UInt32>(_bits)));
            return true;
        case NumberKind::Float64:
            value = std::bit_cast<Float64>(_bits);
            return true;
        case NumberKind::None:
            break;
    }
    value = 0;
    return false;
}

bool Value::tryGetString(StringView& value) const noexcept
{
    if (_kind != Kind::String)
    {
        value = StringView{};
        return false;
    }
    value = StringView{*static_cast<const String*>(_reference.get())};
    return true;
}

bool Value::tryGetArray(Array*& value) const noexcept
{
    value = _kind == Kind::Array ? static_cast<Array*>(_reference.get()) : nullptr;
    return _kind == Kind::Array;
}

bool Value::tryGetObject(Object*& value) const noexcept
{
    value = _kind == Kind::Object ? static_cast<Object*>(_reference.get()) : nullptr;
    return _kind == Kind::Object;
}

bool Value::tryGetTypedArray(const TypedArray*& value) const noexcept
{
    value = _kind == Kind::TypedArray ? static_cast<const TypedArray*>(_reference.get()) : nullptr;
    return _kind == Kind::TypedArray;
}

// ---------------------------------------------------------------------------- tree operations

bool Value::equals(const Value& other) const
{
    return detail::valuesEqual(*this, other, 0);
}

UInt64 Value::hash() const
{
    return detail::valueHash(*this, 0);
}

void Value::freeze() const
{
    switch (_kind)
    {
        case Kind::Array:
            static_cast<Array*>(_reference.get())->freeze();
            return;
        case Kind::Object:
            static_cast<Object*>(_reference.get())->freeze();
            return;
        default:
            return;
    }
}

Value Value::deepClone() const
{
    return detail::cloneValue(*this, 0);
}

// ---------------------------------------------------------------------------- diagnostics

String Value::describe() const
{
    switch (_numberKind)
    {
        case NumberKind::Int64: return std::to_string(std::bit_cast<Int64>(_bits));
        case NumberKind::UInt64: return std::to_string(_bits);
        case NumberKind::Float32:
            return "float32 " +
                   floatText(std::bit_cast<Float32>(static_cast<UInt32>(_bits)));
        case NumberKind::Float64:
            return "float64 " + floatText(std::bit_cast<Float64>(_bits));
        case NumberKind::None:
            break;
    }
    if (_kind == Kind::Timestamp)
    {
        return "timestamp " + std::to_string(std::bit_cast<Int64>(_bits));
    }
    return typeText(_kind);
}

Error Value::mismatch(StringView expected) const
{
    return Error{ErrorCode::TypeMismatch,
                 "Expected " + String{expected} + ", the value is " + describe() + "."};
}

Error Value::outOfRange(StringView what) const
{
    return Error{ErrorCode::NumberOutOfRange, describe() + " does not fit in " + String{what} + "."};
}

} // namespace binjson2

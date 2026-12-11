#include <binjson2/io/reader.hpp>
#include <binjson2/types/registry.hpp>

#include <internal/tags.hpp>
#include <internal/text_hash.hpp>
#include <internal/utf8.hpp>
#include <internal/varint.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <utility>

namespace binjson2 {

namespace {

// Wire values of the typed-array element byte (spec/FORMAT.md, section 6).
constexpr Byte ElementTypeBool = 0x01;
constexpr Byte ElementTypeInt = 0x02;
constexpr Byte ElementTypeFloat32 = 0x03;
constexpr Byte ElementTypeFloat64 = 0x04;
constexpr Byte ElementTypeString = 0x05;
constexpr Byte ElementTypeGuid = 0x06;

constexpr Size GuidBytes = 16;

// C# BJToken spelling of the value at a tag, for TypeMismatch details only.
[[nodiscard]] constexpr StringView tokenName(Byte tag) noexcept
{
    if (tag >= TagFixIntFirst)
    {
        if (tag <= TagFixIntLast || tag >= TagFixNegFirst)
        {
            return "Integer";
        }
        if (tag <= TagFixStrLast)
        {
            return "String";
        }
        if (tag <= TagFixArrayLast)
        {
            return "Array";
        }
        if (tag <= TagFixObjectLast)
        {
            return "Object";
        }
        return "EndOfData";
    }

    switch (tag)
    {
        case TagNull: return "Null";
        case TagFalse:
        case TagTrue: return "Bool";
        case TagInt:
        case TagUIntBig: return "Integer";
        case TagFloat32:
        case TagFloat64:
        case TagFloat32Integral: return "Float";
        case TagString:
        case TagStringRef:
        case TagStringDef: return "String";
        case TagBinary: return "Binary";
        case TagArray: return "Array";
        case TagObject: return "Object";
        case TagTypedArray: return "TypedArray";
        case TagBlock: return "Block";
        case TagStruct: return "Struct";
        case TagExtension: return "Extension";
        case TagGuid: return "Guid";
        case TagTimestamp: return "Timestamp";
        default: return "EndOfData";
    }
}

[[nodiscard]] String hexByte(Byte value)
{
    constexpr char Digits[] = "0123456789ABCDEF";
    String text{"0x"};
    text.push_back(Digits[value >> 4]);
    text.push_back(Digits[value & 0x0F]);
    return text;
}

[[nodiscard]] String reservedTagDetail(Byte tag)
{
    return "Reserved tag " + hexByte(tag) + ".";
}

[[nodiscard]] String typedArrayMismatchDetail(Size count, Size length)
{
    return "Typed array of " + std::to_string(count) + " elements does not match its " +
           std::to_string(length) + " bytes.";
}

// Little-endian load of 1, 2, 4 or 8 bytes, independent of host endianness.
[[nodiscard]] UInt64 loadLittleEndian(Bytes data) noexcept
{
    UInt64 value = 0;
    for (Size index = 0; index < data.size(); ++index)
    {
        value |= static_cast<UInt64>(data[index]) << (8 * index);
    }
    return value;
}

// count == length / perElement without a multiplication that can overflow.
[[nodiscard]] constexpr bool fixedLengthMatches(Size count, Size perElement,
                                                Size length) noexcept
{
    return length % perElement == 0 && length / perElement == count;
}

// ceil(count / 8) without count + 7 overflowing.
[[nodiscard]] constexpr Size ceilDiv8(Size count) noexcept
{
    return count / 8 + (count % 8 != 0 ? 1 : 0);
}

// True for the integer tags, the C# IsIntegerTag. The signed fix range is E0..FF, which is
// above every other single-byte tag, so the two comparisons cover it.
[[nodiscard]] constexpr bool isIntegerTag(Byte tag) noexcept
{
    return (tag >= TagFixIntFirst && tag <= TagFixIntLast) || tag >= TagFixNegFirst ||
           tag == TagInt || tag == TagUIntBig;
}

[[nodiscard]] constexpr bool isAsciiLetter(UInt8 value) noexcept
{
    return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z');
}

[[nodiscard]] constexpr bool isAsciiDigit(UInt8 value) noexcept
{
    return value >= '0' && value <= '9';
}

// JSON-style path segment for one object key, like the C# AppendKey.
void appendKey(String& path, StringView key)
{
    const auto size = key.size();
    bool identifier = size > 0 && (isAsciiLetter(static_cast<UInt8>(key[0])) || key[0] == '_');
    for (Size index = 1; identifier && index < size; ++index)
    {
        const auto character = static_cast<UInt8>(key[index]);
        identifier = isAsciiLetter(character) || isAsciiDigit(character) || character == '_';
    }

    if (identifier)
    {
        path.push_back('.');
        path.append(key);
        return;
    }

    constexpr char Digits[] = "0123456789abcdef";
    path += "[\"";
    for (const char raw : key)
    {
        const auto character = static_cast<UInt8>(raw);
        if (character == '"' || character == '\\')
        {
            path.push_back('\\');
            path.push_back(static_cast<char>(character));
        }
        else if (character < 0x20)
        {
            path += "\\u00";
            path.push_back(Digits[character >> 4]);
            path.push_back(Digits[character & 0x0F]);
        }
        else
        {
            path.push_back(raw);
        }
    }
    path += "\"]";
}

} // namespace

// ---------------------------------------------------------------------------- construction

Reader::Reader(Bytes input, ReadLimits limits, Int64 baseOffset, const TypeRegistry* types)
    : _input{input}, _position{0}, _baseOffset{baseOffset}, _types{types}, _limits{limits}
{
    BINJSON2_ASSERT(_limits.isValid());

    // The constructor cannot return a Result, so the error is stored and every boundary call
    // returns it (spec/FORMAT.md, section 11; C# throws it from the constructor).
    if (_input.size() > _limits.maxDecodedBytes())
    {
        fail(ErrorCode::LimitExceeded,
             "Value of " + std::to_string(_input.size()) + " bytes over the limit of " +
                 std::to_string(_limits.maxDecodedBytes()) + ".",
             0, LimitKind::DecodedBytes);
    }
}

// ---------------------------------------------------------------------------- queries

Result<UInt8> Reader::peekTag()
{
    if (_error.has_value())
    {
        return failed<UInt8>();
    }

    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<UInt8>();
    }
    return static_cast<UInt8>(tag);
}

// ---------------------------------------------------------------------------- scalars

Status Reader::readNull()
{
    if (_error.has_value())
    {
        return failedStatus();
    }

    Byte tag = 0;
    if (!startValue(tag))
    {
        return failedStatus();
    }
    if (tag != TagNull)
    {
        mismatch("null", tag, _position);
        return failedStatus();
    }

    ++_position;
    if (!endScalar())
    {
        return failedStatus();
    }
    return {};
}

Result<bool> Reader::readBool()
{
    if (_error.has_value())
    {
        return failed<bool>();
    }

    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<bool>();
    }
    if (tag != TagTrue && tag != TagFalse)
    {
        mismatch("a bool", tag, _position);
        return failed<bool>();
    }

    ++_position;
    if (!endScalar())
    {
        return failed<bool>();
    }
    return tag == TagTrue;
}

Result<Int64> Reader::readInt64()
{
    if (_error.has_value())
    {
        return failed<Int64>();
    }

    const Size start = _position;
    Int64 value = 0;
    UInt64 big = 0;
    const IntegerResult result = readIntegerCore(value, big);
    if (result == IntegerResult::Failed)
    {
        return failed<Int64>();
    }
    if (result == IntegerResult::Big)
    {
        _position = start;
        fail(ErrorCode::NumberOutOfRange, std::to_string(big) + " does not fit in a long.",
             start);
        return failed<Int64>();
    }

    if (!endScalar())
    {
        return failed<Int64>();
    }
    return value;
}

Result<UInt64> Reader::readUInt64()
{
    if (_error.has_value())
    {
        return failed<UInt64>();
    }

    const Size start = _position;
    Int64 value = 0;
    UInt64 big = 0;
    const IntegerResult result = readIntegerCore(value, big);
    if (result == IntegerResult::Failed)
    {
        return failed<UInt64>();
    }

    UInt64 output = 0;
    if (result == IntegerResult::Big)
    {
        output = big;
    }
    else if (value < 0)
    {
        _position = start;
        fail(ErrorCode::NumberOutOfRange, std::to_string(value) + " does not fit in a ulong.",
             start);
        return failed<UInt64>();
    }
    else
    {
        output = static_cast<UInt64>(value);
    }

    if (!endScalar())
    {
        return failed<UInt64>();
    }
    return output;
}

Result<UInt32> Reader::readFloat32Bits()
{
    if (_error.has_value())
    {
        return failed<UInt32>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<UInt32>();
    }

    if (tag == TagFloat32)
    {
        Bytes view{};
        if (!fixed(4, view))
        {
            return failed<UInt32>();
        }
        const auto bits = static_cast<UInt32>(loadLittleEndian(view));
        if (!endScalarAt(start))
        {
            return failed<UInt32>();
        }
        return bits;
    }

    if (tag == TagFloat32Integral)
    {
        ++_position;
        UInt64 raw = 0;
        if (!readVarint(raw))
        {
            return failed<UInt32>();
        }
        const auto value = static_cast<Float32>(detail::unZigzag(raw));
        if (!endScalarAt(start))
        {
            return failed<UInt32>();
        }
        return std::bit_cast<UInt32>(value);
    }

    mismatch("a float32", tag, _position);
    return failed<UInt32>();
}

Result<UInt64> Reader::readFloat64Bits()
{
    if (_error.has_value())
    {
        return failed<UInt64>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<UInt64>();
    }
    if (tag != TagFloat64)
    {
        mismatch("a float64", tag, _position);
        return failed<UInt64>();
    }

    Bytes view{};
    if (!fixed(8, view))
    {
        return failed<UInt64>();
    }
    const UInt64 bits = loadLittleEndian(view);
    if (!endScalarAt(start))
    {
        return failed<UInt64>();
    }
    return bits;
}

Result<StringView> Reader::readStringView()
{
    if (_error.has_value())
    {
        return failed<StringView>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<StringView>();
    }
    if (!isStringTag(tag))
    {
        mismatch("a string", tag, _position);
        return failed<StringView>();
    }

    StringView text{};
    if (!readStringBody(tag, text))
    {
        return failed<StringView>();
    }
    if (!endScalarAt(start))
    {
        return failed<StringView>();
    }
    return text;
}

Result<Bytes> Reader::readBinaryView()
{
    if (_error.has_value())
    {
        return failed<Bytes>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<Bytes>();
    }
    if (tag != TagBinary)
    {
        mismatch("binary data", tag, _position);
        return failed<Bytes>();
    }

    ++_position;
    Size length = 0;
    if (!readLength(_limits.maxBinaryBytes(), LimitKind::BinaryBytes, "Binary data", length))
    {
        return failed<Bytes>();
    }

    const Bytes view = _input.subspan(_position, length);
    _position += length;
    if (!endScalarAt(start))
    {
        return failed<Bytes>();
    }
    return view;
}

Result<std::array<Byte, 16>> Reader::readGuid()
{
    if (_error.has_value())
    {
        return failed<std::array<Byte, 16>>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<std::array<Byte, 16>>();
    }
    if (tag != TagGuid)
    {
        mismatch("a guid", tag, _position);
        return failed<std::array<Byte, 16>>();
    }

    Bytes view{};
    if (!fixed(GuidBytes, view))
    {
        return failed<std::array<Byte, 16>>();
    }

    std::array<Byte, 16> guid{};
    for (Size index = 0; index < GuidBytes; ++index)
    {
        guid[index] = view[index];
    }
    if (!endScalarAt(start))
    {
        return failed<std::array<Byte, 16>>();
    }
    return guid;
}

Result<Int64> Reader::readTimestamp()
{
    if (_error.has_value())
    {
        return failed<Int64>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<Int64>();
    }
    if (tag != TagTimestamp)
    {
        mismatch("a timestamp", tag, _position);
        return failed<Int64>();
    }

    ++_position;
    UInt64 raw = 0;
    if (!readVarint(raw))
    {
        return failed<Int64>();
    }

    const Int64 milliseconds = detail::unZigzag(raw);
    if (!endScalarAt(start))
    {
        return failed<Int64>();
    }
    return milliseconds;
}

// ---------------------------------------------------------------------------- containers

Result<Size> Reader::beginArray()
{
    if (_error.has_value())
    {
        return failed<Size>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<Size>();
    }
    if (tag != TagArray && (tag < TagFixArrayFirst || tag > TagFixArrayLast))
    {
        mismatch("an array", tag, _position);
        return failed<Size>();
    }

    Size count = 0;
    if (!openContainer(false, tag, start, count))
    {
        return failed<Size>();
    }
    return count;
}

Status Reader::endArray()
{
    if (_error.has_value())
    {
        return failedStatus();
    }

    closeContainer(false);
    return {};
}

Result<Size> Reader::beginObject()
{
    if (_error.has_value())
    {
        return failed<Size>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<Size>();
    }
    if (tag != TagObject && (tag < TagFixObjectFirst || tag > TagFixObjectLast))
    {
        mismatch("an object", tag, _position);
        return failed<Size>();
    }

    Size count = 0;
    if (!openContainer(true, tag, start, count))
    {
        return failed<Size>();
    }
    return count;
}

Result<StringView> Reader::readKey()
{
    if (_error.has_value())
    {
        return failed<StringView>();
    }

    BINJSON2_ASSERT(!_frames.empty() && _frames.back().isObject);
    Frame& frame = _frames.back();
    BINJSON2_ASSERT(frame.expectingKey);
    BINJSON2_ASSERT(frame.remaining > 0);

    StringView key{};
    if (!readKeyIndexCore(frame, key))
    {
        return failed<StringView>();
    }
    return key;
}

Status Reader::endObject()
{
    if (_error.has_value())
    {
        return failedStatus();
    }

    closeContainer(true);
    return {};
}

// ---------------------------------------------------------------------------- typed arrays

Result<Reader::TypedArrayView> Reader::readTypedArray()
{
    if (_error.has_value())
    {
        return failed<TypedArrayView>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<TypedArrayView>();
    }
    if (tag != TagTypedArray)
    {
        mismatch("a typed array", tag, _position);
        return failed<TypedArrayView>();
    }

    ++_position;
    ElementType elementType = ElementType::Bool;
    Size count = 0;
    Size dataStart = 0;
    if (!validateTypedArray(elementType, count, dataStart))
    {
        return failed<TypedArrayView>();
    }

    const Size dataLength = _position - dataStart;
    if (!endScalarAt(start))
    {
        return failed<TypedArrayView>();
    }
    return TypedArrayView{elementType, count, _input.subspan(dataStart, dataLength)};
}

// ---------------------------------------------------------------------------- typed-array conveniences

Result<Reader::TypedArrayPlan> Reader::typedArrayPlan()
{
    if (_error.has_value())
    {
        return failed<TypedArrayPlan>();
    }

    // The caller verified the tag is 0E; consume it and validate the rest.
    const Size start = _position;
    ++_position;
    ElementType elementType = ElementType::Bool;
    Size count = 0;
    Size dataStart = 0;
    if (!validateTypedArray(elementType, count, dataStart))
    {
        return failed<TypedArrayPlan>();
    }
    return TypedArrayPlan{elementType, count, start, dataStart, _position};
}

Result<Reader::TypedArrayPlan> Reader::typedArrayPlan(ElementType expected)
{
    const Result<TypedArrayPlan> plan = typedArrayPlan();
    if (!plan)
    {
        return plan;
    }
    if (plan->elementType != expected)
    {
        // The C# TypedData: reset to the tag and report the mismatch at the value start.
        _position = plan->start;
        fail(ErrorCode::TypeMismatch,
             "Expected a typed " + String{elementTypeName(expected)} + " array, found " +
                 String{elementTypeName(plan->elementType)} + ".",
             plan->start);
        return failed<TypedArrayPlan>();
    }
    return plan;
}

Result<Size> Reader::peekTypedArrayCount()
{
    if (_error.has_value())
    {
        return failed<Size>();
    }

    // The caller verified the tag is 0E. Validate and restore, like the C# PeekTypedCount.
    const Size start = _position;
    ++_position;
    ElementType elementType = ElementType::Bool;
    Size count = 0;
    Size dataStart = 0;
    const bool ok = validateTypedArray(elementType, count, dataStart);
    _position = start;
    if (!ok)
    {
        return failed<Size>();
    }
    return count;
}

Result<Size> Reader::peekArrayCount(Byte tag)
{
    if (_error.has_value())
    {
        return failed<Size>();
    }

    if (tag >= TagFixArrayFirst && tag <= TagFixArrayLast)
    {
        return static_cast<Size>(tag - TagFixArrayFirst);
    }
    if (tag != TagArray)
    {
        mismatch("an array", tag, _position);
        return failed<Size>();
    }

    const Size start = _position;
    ++_position;
    const Size at = _position;
    UInt64 declared = 0;
    if (!readVarint(declared))
    {
        _position = start;
        return failed<Size>();
    }
    Size count = 0;
    const bool ok = checkCount(declared, at, count);
    _position = start;
    if (!ok)
    {
        return failed<Size>();
    }
    return count;
}

Status Reader::decodeInt32Elements(const TypedArrayPlan& plan, std::span<Int32> destination)
{
    BINJSON2_ASSERT(destination.size() == plan.count);
    const Bytes data = _input.subspan(plan.dataStart, plan.end - plan.dataStart);
    Size position = 0;
    for (Size index = 0; index < plan.count; ++index)
    {
        UInt64 raw = 0;
        const auto status = detail::tryReadVarint(data, position, raw);
        BINJSON2_ASSERT(status == detail::VarintStatus::Ok);
        (void)status;

        const Int64 value = detail::unZigzag(raw);
        if (value < std::numeric_limits<Int32>::min() ||
            value > std::numeric_limits<Int32>::max())
        {
            _position = plan.start;
            fail(ErrorCode::NumberOutOfRange,
                 std::to_string(value) + " (element " + std::to_string(index) +
                     ") does not fit in an int.",
                 plan.start);
            return failedStatus();
        }
        destination[index] = static_cast<Int32>(value);
    }
    return {};
}

Status Reader::decodeInt64Elements(const TypedArrayPlan& plan, std::span<Int64> destination)
{
    BINJSON2_ASSERT(destination.size() == plan.count);
    const Bytes data = _input.subspan(plan.dataStart, plan.end - plan.dataStart);
    Size position = 0;
    for (Size index = 0; index < plan.count; ++index)
    {
        UInt64 raw = 0;
        const auto status = detail::tryReadVarint(data, position, raw);
        BINJSON2_ASSERT(status == detail::VarintStatus::Ok);
        (void)status;
        destination[index] = detail::unZigzag(raw);
    }
    return {};
}

Status Reader::decodeSingleElements(const TypedArrayPlan& plan, std::span<Float32> destination)
{
    BINJSON2_ASSERT(destination.size() == plan.count);
    const Bytes data = _input.subspan(plan.dataStart, plan.end - plan.dataStart);
    switch (plan.elementType)
    {
        case ElementType::Float32:
            for (Size index = 0; index < plan.count; ++index)
            {
                destination[index] = std::bit_cast<Float32>(
                    static_cast<UInt32>(loadLittleEndian(data.subspan(index * 4, 4))));
            }
            return {};
        case ElementType::Float64:
            for (Size index = 0; index < plan.count; ++index)
            {
                destination[index] = static_cast<Float32>(std::bit_cast<Float64>(
                    loadLittleEndian(data.subspan(index * 8, 8))));
            }
            return {};
        case ElementType::Int:
        {
            Size position = 0;
            for (Size index = 0; index < plan.count; ++index)
            {
                UInt64 raw = 0;
                const auto status = detail::tryReadVarint(data, position, raw);
                BINJSON2_ASSERT(status == detail::VarintStatus::Ok);
                (void)status;
                destination[index] = static_cast<Float32>(detail::unZigzag(raw));
            }
            return {};
        }
        default:
            _position = plan.start;
            fail(ErrorCode::TypeMismatch,
                 "Expected numbers, found a typed " +
                     String{elementTypeName(plan.elementType)} + " array.",
                 plan.start);
            return failedStatus();
    }
}

Status Reader::decodeDoubleElements(const TypedArrayPlan& plan, std::span<Float64> destination)
{
    BINJSON2_ASSERT(destination.size() == plan.count);
    const Bytes data = _input.subspan(plan.dataStart, plan.end - plan.dataStart);
    switch (plan.elementType)
    {
        case ElementType::Float64:
            for (Size index = 0; index < plan.count; ++index)
            {
                destination[index] = std::bit_cast<Float64>(
                    loadLittleEndian(data.subspan(index * 8, 8)));
            }
            return {};
        case ElementType::Float32:
            for (Size index = 0; index < plan.count; ++index)
            {
                destination[index] = static_cast<Float64>(std::bit_cast<Float32>(
                    static_cast<UInt32>(loadLittleEndian(data.subspan(index * 4, 4)))));
            }
            return {};
        case ElementType::Int:
        {
            Size position = 0;
            for (Size index = 0; index < plan.count; ++index)
            {
                UInt64 raw = 0;
                const auto status = detail::tryReadVarint(data, position, raw);
                BINJSON2_ASSERT(status == detail::VarintStatus::Ok);
                (void)status;
                destination[index] = static_cast<Float64>(detail::unZigzag(raw));
            }
            return {};
        }
        default:
            _position = plan.start;
            fail(ErrorCode::TypeMismatch,
                 "Expected numbers, found a typed " +
                     String{elementTypeName(plan.elementType)} + " array.",
                 plan.start);
            return failedStatus();
    }
}

Status Reader::decodeBoolElements(const TypedArrayPlan& plan, std::vector<bool>& destination)
{
    BINJSON2_ASSERT(destination.size() == plan.count);
    const Bytes data = _input.subspan(plan.dataStart, plan.end - plan.dataStart);
    for (Size index = 0; index < plan.count; ++index)
    {
        destination[index] = (data[index >> 3] & static_cast<Byte>(1u << (index & 7))) != 0;
    }
    return {};
}

bool Reader::readInt32Element(Int32& value)
{
    const Size at = _position;
    Int64 small = 0;
    UInt64 big = 0;
    const IntegerResult read = readIntegerCore(small, big);
    if (read == IntegerResult::Failed)
    {
        return false;
    }
    if (read == IntegerResult::Big || small < std::numeric_limits<Int32>::min() ||
        small > std::numeric_limits<Int32>::max())
    {
        // The C# ReadRanged: range-check before the value is counted.
        _position = at;
        fail(ErrorCode::NumberOutOfRange,
             (read == IntegerResult::Big ? std::to_string(big) : std::to_string(small)) +
                 " does not fit in an int.",
             at);
        return false;
    }
    value = static_cast<Int32>(small);
    return endScalarAt(at);
}

Error Reader::arrayDestinationTooSmall(Size count, Size room) const
{
    return Error{ErrorCode::None,
                 "The array has " + std::to_string(count) +
                     " elements, the destination room for " + std::to_string(room) + ".",
                 position(), buildPath()};
}

Result<std::vector<Int32>> Reader::readInt32Array()
{
    if (_error.has_value())
    {
        return failed<std::vector<Int32>>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<std::vector<Int32>>();
    }

    if (tag == TagTypedArray)
    {
        const Result<TypedArrayPlan> plan = typedArrayPlan(ElementType::Int);
        if (!plan)
        {
            return failed<std::vector<Int32>>();
        }
        std::vector<Int32> result(plan->count);
        const Status decoded = decodeInt32Elements(
            *plan, std::span<Int32>{result.data(), result.size()});
        if (!decoded)
        {
            return std::unexpected(decoded.error());
        }
        if (!endScalarAt(start))
        {
            return failed<std::vector<Int32>>();
        }
        return result;
    }

    const Result<Size> count = beginArray();
    if (!count)
    {
        return failed<std::vector<Int32>>();
    }
    std::vector<Int32> result(*count);
    for (Size index = 0; index < result.size(); ++index)
    {
        if (!readInt32Element(result[index]))
        {
            return failed<std::vector<Int32>>();
        }
    }
    if (const Status status = endArray(); !status)
    {
        return std::unexpected(status.error());
    }
    return result;
}

Result<Size> Reader::readInt32ArrayInto(std::span<Int32> destination)
{
    if (_error.has_value())
    {
        return failed<Size>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<Size>();
    }

    if (tag == TagTypedArray)
    {
        // The C# TypedData checks the element type before the destination room.
        const Result<TypedArrayPlan> plan = typedArrayPlan(ElementType::Int);
        if (!plan)
        {
            return failed<Size>();
        }
        if (plan->count > destination.size())
        {
            _position = start;
            return std::unexpected(arrayDestinationTooSmall(plan->count, destination.size()));
        }
        const Status decoded = decodeInt32Elements(*plan, destination.first(plan->count));
        if (!decoded)
        {
            return std::unexpected(decoded.error());
        }
        if (!endScalarAt(start))
        {
            return failed<Size>();
        }
        return plan->count;
    }

    // A normal array: peek the count before beginArray, so a too-small destination consumes
    // nothing (the C# PeekArrayCount).
    const Result<Size> peeked = peekArrayCount(tag);
    if (!peeked)
    {
        return failed<Size>();
    }
    if (*peeked > destination.size())
    {
        return std::unexpected(arrayDestinationTooSmall(*peeked, destination.size()));
    }
    const Result<Size> count = beginArray();
    if (!count)
    {
        return failed<Size>();
    }
    BINJSON2_ASSERT(*count == *peeked);
    for (Size index = 0; index < *count; ++index)
    {
        if (!readInt32Element(destination[index]))
        {
            return failed<Size>();
        }
    }
    if (const Status status = endArray(); !status)
    {
        return std::unexpected(status.error());
    }
    return *count;
}

Result<std::vector<Int64>> Reader::readInt64Array()
{
    if (_error.has_value())
    {
        return failed<std::vector<Int64>>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<std::vector<Int64>>();
    }

    if (tag == TagTypedArray)
    {
        const Result<TypedArrayPlan> plan = typedArrayPlan(ElementType::Int);
        if (!plan)
        {
            return failed<std::vector<Int64>>();
        }
        std::vector<Int64> result(plan->count);
        const Status decoded = decodeInt64Elements(
            *plan, std::span<Int64>{result.data(), result.size()});
        if (!decoded)
        {
            return std::unexpected(decoded.error());
        }
        if (!endScalarAt(start))
        {
            return failed<std::vector<Int64>>();
        }
        return result;
    }

    const Result<Size> count = beginArray();
    if (!count)
    {
        return failed<std::vector<Int64>>();
    }
    std::vector<Int64> result(*count);
    for (Size index = 0; index < result.size(); ++index)
    {
        const Result<Int64> value = readInt64();
        if (!value)
        {
            return failed<std::vector<Int64>>();
        }
        result[index] = *value;
    }
    if (const Status status = endArray(); !status)
    {
        return std::unexpected(status.error());
    }
    return result;
}

Result<std::vector<Float32>> Reader::readSingleArray()
{
    if (_error.has_value())
    {
        return failed<std::vector<Float32>>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<std::vector<Float32>>();
    }

    if (tag == TagTypedArray)
    {
        const Result<TypedArrayPlan> plan = typedArrayPlan();
        if (!plan)
        {
            // The C# ReadSingleArray sizes with PeekTypedCount, whose finally restores the
            // position to the value start even when the header is malformed. The error and its
            // offset are already recorded; only the position differs, so restore it.
            _position = start;
            return failed<std::vector<Float32>>();
        }
        std::vector<Float32> result(plan->count);
        const Status decoded = decodeSingleElements(
            *plan, std::span<Float32>{result.data(), result.size()});
        if (!decoded)
        {
            return std::unexpected(decoded.error());
        }
        if (!endScalarAt(start))
        {
            return failed<std::vector<Float32>>();
        }
        return result;
    }

    const Result<Size> count = beginArray();
    if (!count)
    {
        return failed<std::vector<Float32>>();
    }
    std::vector<Float32> result(*count);
    for (Size index = 0; index < result.size(); ++index)
    {
        Float32 value = 0;
        if (!readNumberAsSingle(value))
        {
            return failed<std::vector<Float32>>();
        }
        result[index] = value;
    }
    if (const Status status = endArray(); !status)
    {
        return std::unexpected(status.error());
    }
    return result;
}

Result<Size> Reader::readSingleArrayInto(std::span<Float32> destination)
{
    if (_error.has_value())
    {
        return failed<Size>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<Size>();
    }

    // The C# ReadSingleArrayInto peeks the count before checking the numeric element type, so a
    // too-small destination wins over a wrong typed element type.
    Size count = 0;
    if (tag == TagTypedArray)
    {
        const Result<Size> peeked = peekTypedArrayCount();
        if (!peeked)
        {
            return failed<Size>();
        }
        count = *peeked;
    }
    else
    {
        const Result<Size> peeked = peekArrayCount(tag);
        if (!peeked)
        {
            return failed<Size>();
        }
        count = *peeked;
    }
    if (count > destination.size())
    {
        return std::unexpected(arrayDestinationTooSmall(count, destination.size()));
    }

    if (tag == TagTypedArray)
    {
        const Result<TypedArrayPlan> plan = typedArrayPlan();
        if (!plan)
        {
            return failed<Size>();
        }
        BINJSON2_ASSERT(plan->count == count);
        const Status decoded = decodeSingleElements(*plan, destination.first(count));
        if (!decoded)
        {
            return std::unexpected(decoded.error());
        }
        if (!endScalarAt(start))
        {
            return failed<Size>();
        }
        return count;
    }

    const Result<Size> opened = beginArray();
    if (!opened)
    {
        return failed<Size>();
    }
    BINJSON2_ASSERT(*opened == count);
    for (Size index = 0; index < count; ++index)
    {
        Float32 value = 0;
        if (!readNumberAsSingle(value))
        {
            return failed<Size>();
        }
        destination[index] = value;
    }
    if (const Status status = endArray(); !status)
    {
        return std::unexpected(status.error());
    }
    return count;
}

Result<std::vector<Float64>> Reader::readDoubleArray()
{
    if (_error.has_value())
    {
        return failed<std::vector<Float64>>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<std::vector<Float64>>();
    }

    if (tag == TagTypedArray)
    {
        const Result<TypedArrayPlan> plan = typedArrayPlan();
        if (!plan)
        {
            return failed<std::vector<Float64>>();
        }
        std::vector<Float64> result(plan->count);
        const Status decoded = decodeDoubleElements(
            *plan, std::span<Float64>{result.data(), result.size()});
        if (!decoded)
        {
            return std::unexpected(decoded.error());
        }
        if (!endScalarAt(start))
        {
            return failed<std::vector<Float64>>();
        }
        return result;
    }

    const Result<Size> count = beginArray();
    if (!count)
    {
        return failed<std::vector<Float64>>();
    }
    std::vector<Float64> result(*count);
    for (Size index = 0; index < result.size(); ++index)
    {
        Float64 value = 0;
        if (!readNumberAsDouble(value))
        {
            return failed<std::vector<Float64>>();
        }
        result[index] = value;
    }
    if (const Status status = endArray(); !status)
    {
        return std::unexpected(status.error());
    }
    return result;
}

Result<std::vector<bool>> Reader::readBoolArray()
{
    if (_error.has_value())
    {
        return failed<std::vector<bool>>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<std::vector<bool>>();
    }

    if (tag == TagTypedArray)
    {
        const Result<TypedArrayPlan> plan = typedArrayPlan(ElementType::Bool);
        if (!plan)
        {
            return failed<std::vector<bool>>();
        }
        std::vector<bool> result(plan->count);
        const Status decoded = decodeBoolElements(*plan, result);
        if (!decoded)
        {
            return std::unexpected(decoded.error());
        }
        if (!endScalarAt(start))
        {
            return failed<std::vector<bool>>();
        }
        return result;
    }

    const Result<Size> count = beginArray();
    if (!count)
    {
        return failed<std::vector<bool>>();
    }
    std::vector<bool> result(*count);
    for (Size index = 0; index < result.size(); ++index)
    {
        const Result<bool> value = readBool();
        if (!value)
        {
            return failed<std::vector<bool>>();
        }
        result[index] = *value;
    }
    if (const Status status = endArray(); !status)
    {
        return std::unexpected(status.error());
    }
    return result;
}

Result<std::vector<String>> Reader::readStringArray()
{
    if (_error.has_value())
    {
        return failed<std::vector<String>>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<std::vector<String>>();
    }

    if (tag == TagTypedArray)
    {
        const Result<TypedArrayPlan> plan = typedArrayPlan(ElementType::String);
        if (!plan)
        {
            return failed<std::vector<String>>();
        }
        const Bytes data = _input.subspan(plan->dataStart, plan->end - plan->dataStart);
        std::vector<String> result(plan->count);
        Size position = 0;
        for (Size index = 0; index < plan->count; ++index)
        {
            UInt64 length = 0;
            const auto status = detail::tryReadVarint(data, position, length);
            BINJSON2_ASSERT(status == detail::VarintStatus::Ok);
            (void)status;
            const auto byteCount = static_cast<Size>(length);
            result[index].assign(reinterpret_cast<const char*>(data.data() + position),
                                 byteCount);
            position += byteCount;
        }
        BINJSON2_ASSERT(position == data.size());
        if (!endScalarAt(start))
        {
            return failed<std::vector<String>>();
        }
        return result;
    }

    const Result<Size> count = beginArray();
    if (!count)
    {
        return failed<std::vector<String>>();
    }
    std::vector<String> result(*count);
    for (Size index = 0; index < result.size(); ++index)
    {
        const Result<StringView> text = readStringView();
        if (!text)
        {
            return failed<std::vector<String>>();
        }
        result[index].assign(*text);
    }
    if (const Status status = endArray(); !status)
    {
        return std::unexpected(status.error());
    }
    return result;
}

Result<std::vector<Guid>> Reader::readGuidArray()
{
    if (_error.has_value())
    {
        return failed<std::vector<Guid>>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<std::vector<Guid>>();
    }

    if (tag == TagTypedArray)
    {
        const Result<TypedArrayPlan> plan = typedArrayPlan(ElementType::Guid);
        if (!plan)
        {
            return failed<std::vector<Guid>>();
        }
        const Bytes data = _input.subspan(plan->dataStart, plan->end - plan->dataStart);
        std::vector<Guid> result(plan->count);
        for (Size index = 0; index < plan->count; ++index)
        {
            result[index] = Guid::fromBytes(data.subspan(index * Guid::ByteCount,
                                                         Guid::ByteCount));
        }
        if (!endScalarAt(start))
        {
            return failed<std::vector<Guid>>();
        }
        return result;
    }

    const Result<Size> count = beginArray();
    if (!count)
    {
        return failed<std::vector<Guid>>();
    }
    std::vector<Guid> result(*count);
    for (Size index = 0; index < result.size(); ++index)
    {
        const Result<std::array<Byte, 16>> bytes = readGuid();
        if (!bytes)
        {
            return failed<std::vector<Guid>>();
        }
        result[index] = Guid{*bytes};
    }
    if (const Status status = endArray(); !status)
    {
        return std::unexpected(status.error());
    }
    return result;
}

// ---------------------------------------------------------------------------- registered types

Result<Reader::StructView> Reader::readStruct()
{
    if (_error.has_value())
    {
        return failed<StructView>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<StructView>();
    }
    if (tag != TagStruct)
    {
        mismatch("a struct", tag, _position);
        return failed<StructView>();
    }

    ++_position;
    UInt32 typeId = 0;
    if (!readTypeId(typeId))
    {
        return failed<StructView>();
    }

    // A registry turns a known struct's declared size into a checked property (the C#
    // ReadRawStruct). Unknown ids stay raw.
    const Size at = _position;
    Size length = 0;
    if (!readLength(_limits.maxBinaryBytes(), LimitKind::BinaryBytes, "Struct", length))
    {
        return failed<StructView>();
    }
    if (!checkStructSize(typeId, length, at, false))
    {
        return failed<StructView>();
    }

    const Bytes record = _input.subspan(_position, length);
    _position += length;
    if (!endScalarAt(start))
    {
        return failed<StructView>();
    }
    return StructView{typeId, record};
}

Result<Reader::BlockView> Reader::readBlock()
{
    if (_error.has_value())
    {
        return failed<BlockView>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<BlockView>();
    }
    if (tag != TagBlock)
    {
        mismatch("a block", tag, _position);
        return failed<BlockView>();
    }

    ++_position;
    UInt32 typeId = 0;
    UInt32 recordSize = 0;
    Size count = 0;
    Size total = 0;
    if (!readBlockHeader(typeId, recordSize, count, total))
    {
        return failed<BlockView>();
    }

    const Bytes data = _input.subspan(_position, total);
    _position += total;
    if (!endScalarAt(start))
    {
        return failed<BlockView>();
    }
    return BlockView{typeId, recordSize, count, data};
}

Result<Reader::ExtensionView> Reader::readExtension()
{
    if (_error.has_value())
    {
        return failed<ExtensionView>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<ExtensionView>();
    }
    if (tag != TagExtension)
    {
        mismatch("an extension", tag, _position);
        return failed<ExtensionView>();
    }

    ++_position;
    UInt32 typeId = 0;
    if (!readTypeId(typeId))
    {
        return failed<ExtensionView>();
    }

    Size length = 0;
    if (!readLength(_limits.maxBinaryBytes(), LimitKind::BinaryBytes, "Extension", length))
    {
        return failed<ExtensionView>();
    }

    const Bytes payload = _input.subspan(_position, length);
    _position += length;
    if (!endScalarAt(start))
    {
        return failed<ExtensionView>();
    }
    return ExtensionView{typeId, payload};
}

// ---------------------------------------------------------------------------- typed read support

Status Reader::readStructInto(const RegisteredType& type, MutableBytes record)
{
    if (_error.has_value())
    {
        return failedStatus();
    }
    BINJSON2_ASSERT(record.size() == type.size());

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failedStatus();
    }

    if (tag == TagStruct)
    {
        ++_position;
        UInt32 typeId = 0;
        if (!readTypeId(typeId))
        {
            return failedStatus();
        }
        if (typeId != type.id())
        {
            fail(ErrorCode::CustomTypeMismatch,
                 "Expected struct " + type.toString() + ", found type " +
                     std::to_string(typeId) + ".",
                 start);
            return failedStatus();
        }

        const Size at = _position;
        Size length = 0;
        if (!readLength(_limits.maxBinaryBytes(), LimitKind::BinaryBytes, "Struct", length))
        {
            return failedStatus();
        }
        if (length != type.size())
        {
            fail(ErrorCode::StructSizeMismatch,
                 "Struct " + type.toString() + " of " + std::to_string(length) +
                     " bytes, the layout has " + std::to_string(type.size()) + ".",
                 at);
            return failedStatus();
        }

        if (!record.empty())
        {
            std::memcpy(record.data(), _input.data() + _position, length);
        }
        _position += length;
        if (!endScalarAt(start))
        {
            return failedStatus();
        }
        return {};
    }

    // Hand-written data: an object with exactly the layout fields (any order) or an array with
    // one value per field (the C# ReadStruct tolerant form).
    const bool isArray = tag == TagArray || (tag >= TagFixArrayFirst && tag <= TagFixArrayLast);
    const bool isObject =
        tag == TagObject || (tag >= TagFixObjectFirst && tag <= TagFixObjectLast);
    if (!isArray && !isObject)
    {
        mismatch("a struct", tag, _position);
        return failedStatus();
    }

    // The C# record.Clear(): a field the input leaves unset (it cannot, but a short layout can)
    // reads as zero, never as a stale byte.
    if (!record.empty())
    {
        std::memset(record.data(), 0, record.size());
    }
    return readRecordInto(type.layout(), record, isArray, start);
}

Status Reader::readRecordInto(const StructLayout& layout, MutableBytes record, bool isArray,
                              Size start)
{
    if (isArray)
    {
        const Result<Size> count = beginArray();
        if (!count)
        {
            return failedStatus();
        }
        if (*count != layout.fieldCount())
        {
            fail(ErrorCode::CustomTypeMismatch,
                 "An array of " + std::to_string(*count) + " numbers for a struct of " +
                     std::to_string(layout.fieldCount()) + " fields.",
                 start);
            return failedStatus();
        }
        for (Size index = 0; index < layout.fieldCount(); ++index)
        {
            if (!readFieldInto(layout, record, index))
            {
                return failedStatus();
            }
        }
        return endArray();
    }

    const Result<Size> count = beginObject();
    if (!count)
    {
        return failedStatus();
    }
    if (*count != layout.fieldCount())
    {
        fail(ErrorCode::CustomTypeMismatch,
             "An object of " + std::to_string(*count) + " fields for a struct of " +
                 std::to_string(layout.fieldCount()) + ".",
             start);
        return failedStatus();
    }
    for (Size index = 0; index < *count; ++index)
    {
        const Size keyAt = _position;
        const Result<StringView> key = readKey();
        if (!key)
        {
            return failedStatus();
        }
        const Size field = layout.indexOf(*key);
        if (field == StructLayout::Npos)
        {
            fail(ErrorCode::CustomTypeMismatch,
                 "The struct has no field \"" + String{*key} + "\".", keyAt);
            return failedStatus();
        }
        // Keys are unique in an object and the counts match, so every field is set once.
        if (!readFieldInto(layout, record, field))
        {
            return failedStatus();
        }
    }
    return endObject();
}

bool Reader::readFieldInto(const StructLayout& layout, MutableBytes record, Size index)
{
    const Field& field = layout.field(index);
    const Size at = _position;

    // Bool and float fields accept exactly what their typed read returns, so the read may count
    // the value; an integer field still has to pass its width and range check, and C# performs
    // that check before EndScalarAt (so a failing field reports the value's own path). Read the
    // integer body here and end the value only after StructLayout::setField accepted it.
    if (field.type == FieldType::Bool8)
    {
        const Result<bool> read = readBool();
        if (!read)
        {
            return false;
        }
        const Status status = layout.setField(record, index, FieldValue::boolean(*read));
        BINJSON2_ASSERT(status.has_value()); // a bool always fits bool8
        (void)status;
        return true;
    }

    if (field.type == FieldType::Float32)
    {
        Float32 read = 0;
        if (!readNumberAsSingle(read))
        {
            return false;
        }
        const Status status = layout.setField(record, index, FieldValue::float32(read));
        BINJSON2_ASSERT(status.has_value()); // any number fits a float32 field
        (void)status;
        return true;
    }

    if (field.type == FieldType::Float64)
    {
        Float64 read = 0;
        if (!readNumberAsDouble(read))
        {
            return false;
        }
        const Status status = layout.setField(record, index, FieldValue::float64(read));
        BINJSON2_ASSERT(status.has_value()); // any number fits a float64 field
        (void)status;
        return true;
    }

    const bool isSigned = field.type == FieldType::Int8 || field.type == FieldType::Int16 ||
                          field.type == FieldType::Int32 || field.type == FieldType::Int64;

    Int64 small = 0;
    UInt64 big = 0;
    const IntegerResult read = readIntegerCore(small, big);
    if (read == IntegerResult::Failed)
    {
        return false;
    }

    FieldValue value;
    if (isSigned)
    {
        if (read == IntegerResult::Big)
        {
            // The C# ReadRanged: a value above INT64_MAX fits no signed field.
            _position = at;
            fail(ErrorCode::NumberOutOfRange,
                 std::to_string(big) + " does not fit in a signed field.", at);
            return false;
        }
        value = FieldValue::int64(small);
    }
    else if (read == IntegerResult::Big)
    {
        value = FieldValue::uint64(big);
    }
    else
    {
        if (small < 0)
        {
            _position = at;
            fail(ErrorCode::NumberOutOfRange,
                 std::to_string(small) + " does not fit in an unsigned field.", at);
            return false;
        }
        value = FieldValue::uint64(static_cast<UInt64>(small));
    }

    if (const Status status = layout.setField(record, index, value); !status)
    {
        _position = at;
        fail(status.error().code(), String{status.error().detail()}, at);
        return false;
    }
    return endScalarAt(at);
}

Result<Reader::BlockPlan> Reader::planBlock(const RegisteredType& type)
{
    if (_error.has_value())
    {
        return failed<BlockPlan>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<BlockPlan>();
    }
    if (tag != TagBlock)
    {
        mismatch("a block", tag, _position);
        return failed<BlockPlan>();
    }

    ++_position;
    UInt32 typeId = 0;
    UInt32 recordSize = 0;
    Size count = 0;
    Size total = 0;
    if (!readBlockHeader(typeId, recordSize, count, total))
    {
        return failed<BlockPlan>();
    }
    if (typeId != type.id())
    {
        fail(ErrorCode::CustomTypeMismatch,
             "Expected a block of " + type.toString() + ", found type " +
                 std::to_string(typeId) + ".",
             start);
        return failed<BlockPlan>();
    }
    if (recordSize != type.size())
    {
        fail(ErrorCode::StructSizeMismatch,
             "Block of " + type.toString() + " with records of " + std::to_string(recordSize) +
                 " bytes, the layout has " + std::to_string(type.size()) + ".",
             start);
        return failed<BlockPlan>();
    }

    // The C# BlockOf leaves the position at the block's tag; the caller consumes it.
    const BlockPlan plan{recordSize, count, start, _position, total};
    _position = start;
    return plan;
}

Status Reader::copyBlockRecords(const BlockPlan& plan, MutableBytes destination)
{
    if (_error.has_value())
    {
        return failedStatus();
    }
    BINJSON2_ASSERT(destination.size() >= plan.total);
    if (plan.total != 0)
    {
        std::memcpy(destination.data(), _input.data() + plan.dataStart, plan.total);
    }
    _position = plan.dataStart + plan.total;
    if (!endScalarAt(plan.start))
    {
        return failedStatus();
    }
    return {};
}

Result<Reader::ExtensionPlan> Reader::planExtension(const RegisteredType& type)
{
    if (_error.has_value())
    {
        return failed<ExtensionPlan>();
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return failed<ExtensionPlan>();
    }
    if (tag != TagExtension)
    {
        mismatch("an extension", tag, _position);
        return failed<ExtensionPlan>();
    }

    ++_position;
    UInt32 typeId = 0;
    if (!readTypeId(typeId))
    {
        return failed<ExtensionPlan>();
    }
    if (typeId != type.id())
    {
        fail(ErrorCode::CustomTypeMismatch,
             "Expected extension " + type.toString() + ", found type " +
                 std::to_string(typeId) + ".",
             start);
        return failed<ExtensionPlan>();
    }

    Size length = 0;
    if (!readLength(_limits.maxBinaryBytes(), LimitKind::BinaryBytes, "Extension", length))
    {
        return failed<ExtensionPlan>();
    }

    const Size payloadStart = _position;
    const Size end = payloadStart + length;
    _position = start;
    return ExtensionPlan{_input.subspan(payloadStart, length), start, payloadStart, end};
}

Status Reader::finishExtension(const ExtensionPlan& plan)
{
    _position = plan.end;
    if (!endScalarAt(plan.start))
    {
        return failedStatus();
    }
    return {};
}

Error Reader::destinationTooSmall(Size count, Size room) const
{
    return Error{ErrorCode::None,
                 "The block has " + std::to_string(count) + " records, the destination room for " +
                     std::to_string(room) + ".",
                 position(), buildPath()};
}

bool Reader::readNumberAsSingle(Float32& value)
{
    if (_error.has_value())
    {
        return false;
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return false;
    }

    Float32 result = 0;
    switch (tag)
    {
        case TagFloat32:
        {
            Bytes view{};
            if (!fixed(4, view))
            {
                return false;
            }
            result = std::bit_cast<Float32>(static_cast<UInt32>(loadLittleEndian(view)));
            break;
        }
        case TagFloat32Integral:
        {
            ++_position;
            UInt64 raw = 0;
            if (!readVarint(raw))
            {
                return false;
            }
            result = static_cast<Float32>(detail::unZigzag(raw));
            break;
        }
        case TagFloat64:
        {
            Bytes view{};
            if (!fixed(8, view))
            {
                return false;
            }
            result = static_cast<Float32>(std::bit_cast<Float64>(loadLittleEndian(view)));
            break;
        }
        default:
        {
            if (!isIntegerTag(tag))
            {
                mismatch("a number", tag, _position);
                return false;
            }
            Int64 small = 0;
            UInt64 big = 0;
            const IntegerResult read = readIntegerCore(small, big);
            if (read == IntegerResult::Failed)
            {
                return false;
            }
            result = read == IntegerResult::Big ? static_cast<Float32>(big)
                                                : static_cast<Float32>(small);
            break;
        }
    }

    if (!endScalarAt(start))
    {
        return false;
    }
    value = result;
    return true;
}

bool Reader::readNumberAsDouble(Float64& value)
{
    if (_error.has_value())
    {
        return false;
    }

    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return false;
    }

    Float64 result = 0;
    switch (tag)
    {
        case TagFloat64:
        {
            Bytes view{};
            if (!fixed(8, view))
            {
                return false;
            }
            result = std::bit_cast<Float64>(loadLittleEndian(view));
            break;
        }
        case TagFloat32:
        {
            Bytes view{};
            if (!fixed(4, view))
            {
                return false;
            }
            result = std::bit_cast<Float32>(static_cast<UInt32>(loadLittleEndian(view)));
            break;
        }
        case TagFloat32Integral:
        {
            ++_position;
            UInt64 raw = 0;
            if (!readVarint(raw))
            {
                return false;
            }
            result = static_cast<Float32>(detail::unZigzag(raw));
            break;
        }
        default:
        {
            if (!isIntegerTag(tag))
            {
                mismatch("a number", tag, _position);
                return false;
            }
            Int64 small = 0;
            UInt64 big = 0;
            const IntegerResult read = readIntegerCore(small, big);
            if (read == IntegerResult::Failed)
            {
                return false;
            }
            result = read == IntegerResult::Big ? static_cast<Float64>(big)
                                                : static_cast<Float64>(small);
            break;
        }
    }

    if (!endScalarAt(start))
    {
        return false;
    }
    value = result;
    return true;
}

// ---------------------------------------------------------------------------- skipping

Status Reader::skipValue()
{
    if (_error.has_value())
    {
        return failedStatus();
    }

    // Mirror BJReader.Skip: open one value, then walk every open container until the depth is
    // back where it started, reading keys and skipping children in encoded order.
    const Size baseDepth = _frames.size();
    if (!skipOne())
    {
        return failedStatus();
    }

    while (_frames.size() > baseDepth)
    {
        const Frame& frame = _frames.back();
        if (frame.remaining == 0)
        {
            closeContainer(frame.isObject);
            continue;
        }
        if (frame.isObject && frame.expectingKey)
        {
            StringView key{};
            if (!readKeyIndexCore(_frames.back(), key))
            {
                return failedStatus();
            }
        }
        if (!skipOne())
        {
            return failedStatus();
        }
    }
    return {};
}

bool Reader::skipOne()
{
    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return false;
    }

    if (tag == TagArray || (tag >= TagFixArrayFirst && tag <= TagFixArrayLast))
    {
        Size count = 0;
        return openContainer(false, tag, start, count);
    }
    if (tag == TagObject || (tag >= TagFixObjectFirst && tag <= TagFixObjectLast))
    {
        Size count = 0;
        return openContainer(true, tag, start, count);
    }

    if (!skipScalar(tag, start))
    {
        return false;
    }
    return endScalarAt(start);
}

bool Reader::skipScalar(Byte tag, Size start)
{
    if ((tag >= TagFixIntFirst && tag <= TagFixIntLast) || tag >= TagFixNegFirst)
    {
        ++_position;
        return true;
    }

    if (tag >= TagFixStrFirst && tag <= TagFixStrLast)
    {
        ++_position;
        Size length = 0;
        if (!checkLength(tag - TagFixStrFirst, _limits.maxStringBytes(), LimitKind::StringBytes,
                         "String", start, length))
        {
            return false;
        }
        StringView text{};
        return decode(length, text);
    }

    switch (tag)
    {
        case TagNull:
        case TagFalse:
        case TagTrue:
            ++_position;
            return true;
        case TagInt:
        case TagFloat32Integral:
        case TagTimestamp:
        {
            ++_position;
            UInt64 value = 0;
            return readVarint(value);
        }
        case TagUIntBig:
        {
            // ReadIntegerCore also rejects a UIntBig below 2^63 with BadTag.
            Int64 value = 0;
            UInt64 big = 0;
            return readIntegerCore(value, big) != IntegerResult::Failed;
        }
        case TagFloat32:
        {
            Bytes view{};
            return fixed(4, view);
        }
        case TagFloat64:
        {
            Bytes view{};
            return fixed(8, view);
        }
        case TagGuid:
        {
            Bytes view{};
            return fixed(GuidBytes, view);
        }
        case TagString:
        {
            ++_position;
            Size length = 0;
            if (!readLength(_limits.maxStringBytes(), LimitKind::StringBytes, "String", length))
            {
                return false;
            }
            StringView text{};
            return decode(length, text);
        }
        case TagStringDef:
        case TagStringRef:
        {
            StringView text{};
            return readStringBody(tag, text);
        }
        case TagBinary:
        {
            ++_position;
            Size length = 0;
            if (!readLength(_limits.maxBinaryBytes(), LimitKind::BinaryBytes, "Binary data",
                            length))
            {
                return false;
            }
            _position += length;
            return true;
        }
        case TagTypedArray:
        {
            ++_position;
            ElementType elementType = ElementType::Bool;
            Size count = 0;
            Size dataStart = 0;
            return validateTypedArray(elementType, count, dataStart);
        }
        case TagStruct:
        case TagExtension:
        {
            ++_position;
            UInt32 typeId = 0;
            if (!readTypeId(typeId))
            {
                return false;
            }
            const Size at = _position;
            Size length = 0;
            if (!readLength(_limits.maxBinaryBytes(), LimitKind::BinaryBytes,
                            tag == TagStruct ? "Struct" : "Extension", length))
            {
                return false;
            }
            if (tag == TagStruct && !checkStructSize(typeId, length, at, false))
            {
                return false;
            }
            _position += length;
            return true;
        }
        case TagBlock:
        {
            ++_position;
            UInt32 typeId = 0;
            UInt32 recordSize = 0;
            Size count = 0;
            Size total = 0;
            if (!readBlockHeader(typeId, recordSize, count, total))
            {
                return false;
            }
            _position += total;
            return true;
        }
        default:
            fail(isReservedTag(tag) ? ErrorCode::ReservedTag : ErrorCode::BadTag,
                 reservedTagDetail(tag), start);
            return false;
    }
}

// ---------------------------------------------------------------------------- completion

Status Reader::finish()
{
    if (_error.has_value())
    {
        return failedStatus();
    }

    // C# throws InvalidOperationException here: finish() before the root is complete is a
    // caller bug, not bad data (ADR 0005, section 7).
    BINJSON2_ASSERT(_frames.empty() && _rootRead);
    if (_position != _input.size())
    {
        fail(ErrorCode::TrailingBytes,
             std::to_string(_input.size() - _position) + " bytes after the root value.",
             _position);
        return failedStatus();
    }
    return {};
}

// ---------------------------------------------------------------------------- errors

void Reader::fail(ErrorCode code, String detail, Size at, LimitKind limit)
{
    if (_error.has_value())
    {
        // The first failing check wins (ADR 0005).
        return;
    }
    _error.emplace(code, std::move(detail), _baseOffset + static_cast<Int64>(at), buildPath(),
                   limit);
}

Status Reader::failedStatus() const
{
    BINJSON2_ASSERT(_error.has_value());
    return std::unexpected(*_error);
}

String Reader::buildPath() const
{
    String path{"$"};
    for (const Frame& frame : _frames)
    {
        if (!frame.isObject)
        {
            path.push_back('[');
            path += std::to_string(frame.count - frame.remaining);
            path.push_back(']');
        }
        else if (!frame.expectingKey && frame.keyIndex >= 0)
        {
            appendKey(path, _keys[static_cast<Size>(frame.keyIndex)]);
        }
    }
    return path;
}

void Reader::mismatch(StringView expected, Byte tag, Size at)
{
    if (isReservedTag(tag))
    {
        fail(ErrorCode::ReservedTag, reservedTagDetail(tag), at);
        return;
    }
    fail(ErrorCode::TypeMismatch,
         "Expected " + String{expected} + ", found " + String{tokenName(tag)} + ".", at);
}

// ---------------------------------------------------------------------------- value bookkeeping

bool Reader::startValue(Byte& tag)
{
    if (_error.has_value())
    {
        return false;
    }

    if (_frames.empty())
    {
        BINJSON2_ASSERT(!_rootRead);
    }
    else
    {
        BINJSON2_ASSERT(_frames.back().remaining > 0);
        BINJSON2_ASSERT(!(_frames.back().isObject && _frames.back().expectingKey));
    }

    if (_position >= _input.size())
    {
        fail(ErrorCode::Truncated, "Expected a value, found the end of the data.", _position);
        return false;
    }

    tag = _input[_position];
    return true;
}

bool Reader::endScalar()
{
    return endScalarAt(_position);
}

bool Reader::endScalarAt(Size start)
{
    ++_nodes;
    if (_nodes > _limits.maxNodes())
    {
        fail(ErrorCode::LimitExceeded,
             "More than " + std::to_string(_limits.maxNodes()) + " values.", start,
             LimitKind::Nodes);
        return false;
    }

    consumed();
    return true;
}

void Reader::consumed()
{
    if (_frames.empty())
    {
        _rootRead = true;
        return;
    }

    Frame& frame = _frames.back();
    --frame.remaining;
    if (frame.isObject)
    {
        frame.expectingKey = true;
    }
}

// ---------------------------------------------------------------------------- primitives

bool Reader::readVarint(UInt64& value)
{
    const Size at = _position;
    const auto status = detail::tryReadVarint(_input, _position, value);
    if (status == detail::VarintStatus::Ok)
    {
        return true;
    }

    if (status == detail::VarintStatus::Overflow)
    {
        fail(ErrorCode::VarintOverflow, "Varint longer than 64 bits.", at);
    }
    else
    {
        fail(ErrorCode::Truncated, "Varint cut by the end of the data.", at);
    }
    return false;
}

bool Reader::fixed(Size size, Bytes& out)
{
    const Size at = _position;
    // One byte for the tag plus the payload; `at` is a valid tag position, so it is < size().
    if (_input.size() - at - 1 < size)
    {
        fail(ErrorCode::Truncated,
             "Value needs " + std::to_string(size) + " bytes after its tag.", at);
        return false;
    }

    out = _input.subspan(at + 1, size);
    _position = at + 1 + size;
    return true;
}

bool Reader::readLength(Size max, LimitKind kind, StringView what, Size& length)
{
    const Size at = _position;
    UInt64 value = 0;
    if (!readVarint(value))
    {
        return false;
    }
    return checkLength(value, max, kind, what, at, length);
}

bool Reader::checkLength(UInt64 length, Size max, LimitKind kind, StringView what, Size at,
                         Size& out)
{
    if (length > max)
    {
        fail(ErrorCode::LimitExceeded,
             String{what} + " of " + std::to_string(length) + " bytes, the limit is " +
                 std::to_string(max) + ".",
             at, kind);
        return false;
    }

    const Size remaining = _input.size() - _position;
    if (length > remaining)
    {
        fail(ErrorCode::Truncated,
             String{what} + " of " + std::to_string(length) + " bytes, only " +
                 std::to_string(remaining) + " left.",
             at);
        return false;
    }

    out = static_cast<Size>(length);
    return true;
}

bool Reader::checkCount(UInt64 count, Size at, Size& out)
{
    if (count > _limits.maxContainerCount())
    {
        fail(ErrorCode::LimitExceeded,
             std::to_string(count) + " entries, the limit is " +
                 std::to_string(_limits.maxContainerCount()) + ".",
             at, LimitKind::ContainerCount);
        return false;
    }

    const Size remaining = _input.size() - _position;
    if (count > remaining)
    {
        fail(ErrorCode::Truncated,
             std::to_string(count) + " entries declared, only " + std::to_string(remaining) +
                 " bytes left.",
             at);
        return false;
    }

    out = static_cast<Size>(count);
    return true;
}

bool Reader::readTypeId(UInt32& typeId)
{
    const Size at = _position;
    UInt64 id = 0;
    if (!readVarint(id))
    {
        return false;
    }

    // The C# id space is a positive int, so 0 and anything above TypeRegistry::MaxId are BadTag.
    if (id == 0 || id > static_cast<UInt64>(TypeRegistry::MaxId))
    {
        fail(ErrorCode::BadTag,
             "Registered type id " + std::to_string(id) + " (valid ids are 1 to 2^31-1).", at);
        return false;
    }

    typeId = static_cast<UInt32>(id);
    return true;
}

// ---------------------------------------------------------------------------- strings

bool Reader::decode(Size length, StringView& text)
{
    if (length == 0)
    {
        text = StringView{};
        return true;
    }

    const Bytes bytes = _input.subspan(_position, length);
    if (_limits.validateUtf8() && !detail::isValidUtf8(bytes))
    {
        fail(ErrorCode::InvalidUtf8, "Invalid UTF-8 in " + std::to_string(length) + " bytes.",
             _position);
        return false;
    }

    text = StringView{reinterpret_cast<const char*>(bytes.data()), length};
    _position += length;
    return true;
}

bool Reader::readStringBody(Byte tag, StringView& text)
{
    const Size start = _position;
    ++_position;

    if (tag >= TagFixStrFirst && tag <= TagFixStrLast)
    {
        Size length = 0;
        if (!checkLength(tag - TagFixStrFirst, _limits.maxStringBytes(), LimitKind::StringBytes,
                         "String", start, length))
        {
            return false;
        }
        return decode(length, text);
    }

    if (tag == TagStringRef)
    {
        UInt64 index = 0;
        if (!readVarint(index))
        {
            return false;
        }
        if (index >= _strings.size())
        {
            fail(ErrorCode::StringIndexOutOfRange,
                 "String " + std::to_string(index) + " referenced, the table has " +
                     std::to_string(_strings.size()) + ".",
                 start);
            return false;
        }
        text = _strings[static_cast<Size>(index)];
        return true;
    }

    // 08 String and 0A StringDef carry the text inline.
    Size length = 0;
    if (!readLength(_limits.maxStringBytes(), LimitKind::StringBytes, "String", length))
    {
        return false;
    }
    if (!decode(length, text))
    {
        return false;
    }

    if (tag == TagStringDef)
    {
        if (_strings.size() >= _limits.maxStrings())
        {
            fail(ErrorCode::LimitExceeded,
                 "More than " + std::to_string(_limits.maxStrings()) + " interned strings.",
                 start, LimitKind::Strings);
            return false;
        }
        _strings.push_back(text);
    }
    return true;
}

// ---------------------------------------------------------------------------- integers

Reader::IntegerResult Reader::readIntegerCore(Int64& value, UInt64& big)
{
    const Size start = _position;
    Byte tag = 0;
    if (!startValue(tag))
    {
        return IntegerResult::Failed;
    }

    big = 0;
    if (tag >= TagFixIntFirst && tag <= TagFixIntLast)
    {
        ++_position;
        value = tag - TagFixIntFirst;
        return IntegerResult::Small;
    }
    if (tag >= TagFixNegFirst)
    {
        ++_position;
        value = static_cast<Int64>(tag) - 256;
        return IntegerResult::Small;
    }
    if (tag == TagInt)
    {
        ++_position;
        UInt64 raw = 0;
        if (!readVarint(raw))
        {
            return IntegerResult::Failed;
        }
        value = detail::unZigzag(raw);
        return IntegerResult::Small;
    }
    if (tag == TagUIntBig)
    {
        ++_position;
        if (!readVarint(big))
        {
            return IntegerResult::Failed;
        }
        if (big <= static_cast<UInt64>(0x7FFFFFFFFFFFFFFF))
        {
            fail(ErrorCode::BadTag,
                 "UIntBig with " + std::to_string(big) + ", below 2^63.", start);
            return IntegerResult::Failed;
        }
        value = 0;
        return IntegerResult::Big;
    }

    mismatch("an integer", tag, _position);
    return IntegerResult::Failed;
}

// ---------------------------------------------------------------------------- containers

bool Reader::openContainer(bool isObject, Byte tag, Size start, Size& count)
{
    if (_frames.size() + 1 > _limits.maxDepth())
    {
        fail(ErrorCode::LimitExceeded,
             "Nesting deeper than " + std::to_string(_limits.maxDepth()) + ".", start,
             LimitKind::Depth);
        return false;
    }

    ++_position;
    Size declared = 0;
    if (tag == TagArray || tag == TagObject)
    {
        const Size at = _position;
        UInt64 value = 0;
        if (!readVarint(value))
        {
            return false;
        }
        if (!checkCount(value, at, declared))
        {
            return false;
        }
    }
    else
    {
        const Size fixedCount =
            tag - (isObject ? TagFixObjectFirst : TagFixArrayFirst);
        if (!checkCount(fixedCount, start, declared))
        {
            return false;
        }
    }

    ++_nodes;
    if (_nodes > _limits.maxNodes())
    {
        fail(ErrorCode::LimitExceeded,
             "More than " + std::to_string(_limits.maxNodes()) + " values.", start,
             LimitKind::Nodes);
        return false;
    }

    Frame frame;
    frame.count = declared;
    frame.remaining = declared;
    frame.keyIndex = -1;
    frame.isObject = isObject;
    frame.expectingKey = isObject;
    _frames.push_back(frame);
    if (isObject)
    {
        _keySets.push();
    }

    count = declared;
    return true;
}

void Reader::closeContainer(bool isObject)
{
    BINJSON2_ASSERT(!_frames.empty());
    BINJSON2_ASSERT(_frames.back().isObject == isObject);
    BINJSON2_ASSERT(_frames.back().remaining == 0);

    if (isObject)
    {
        _keySets.pop();
    }
    _frames.pop_back();
    consumed();
}

bool Reader::readKeyIndexCore(Frame& frame, StringView& key)
{
    const Size start = _position;
    UInt64 encoded = 0;
    if (!readVarint(encoded))
    {
        return false;
    }

    Size index = 0;
    if ((encoded & 1) == 0)
    {
        const UInt64 reference = encoded >> 1;
        if (reference >= _keys.size())
        {
            fail(ErrorCode::KeyIndexOutOfRange,
                 "Key " + std::to_string(reference) + " referenced, the table has " +
                     std::to_string(_keys.size()) + ".",
                 start);
            return false;
        }
        index = static_cast<Size>(reference);
    }
    else
    {
        Size length = 0;
        if (!checkLength(encoded >> 1, _limits.maxStringBytes(), LimitKind::StringBytes, "Key",
                         start, length))
        {
            return false;
        }
        if (_keys.size() >= _limits.maxKeys())
        {
            fail(ErrorCode::LimitExceeded,
                 "More than " + std::to_string(_limits.maxKeys()) + " distinct keys.", start,
                 LimitKind::Keys);
            return false;
        }

        StringView definition{};
        if (!decode(length, definition))
        {
            return false;
        }
        if (!tryAddKey(definition))
        {
            fail(ErrorCode::DuplicateKeyDefinition,
                 "Key \"" + String{definition} + "\" defined twice.", start);
            return false;
        }
        index = _keys.size() - 1;
    }

    frame.keyIndex = static_cast<Int64>(index);
    frame.expectingKey = false;

    // KeySetStack stores 32-bit indices, like the C# int index space. A document with more
    // than 2^32-1 keys cannot exist inside maxDecodedBytes in practice.
    BINJSON2_ASSERT(index <= 0xFFFFFFFF);
    if (!_keySets.add(static_cast<UInt32>(index)))
    {
        fail(ErrorCode::DuplicateKey,
             "Key \"" + String{_keys[index]} + "\" appears twice in the object.", start);
        return false;
    }

    key = _keys[index];
    return true;
}

Size Reader::findKey(StringView key) const noexcept
{
    if (_keySlots.empty())
    {
        return Npos;
    }

    const Size mask = _keySlots.size() - 1;
    Size slot = static_cast<Size>(detail::textHash(key)) & mask;
    while (true)
    {
        const Size entry = _keySlots[slot];
        if (entry == 0)
        {
            return Npos;
        }
        if (_keys[entry - 1] == key)
        {
            return entry - 1;
        }
        slot = (slot + 1) & mask;
    }
}

void Reader::placeKeySlot(Size index) noexcept
{
    const Size mask = _keySlots.size() - 1;
    Size slot = static_cast<Size>(detail::textHash(_keys[index])) & mask;
    while (_keySlots[slot] != 0)
    {
        slot = (slot + 1) & mask;
    }
    _keySlots[slot] = index + 1;
}

bool Reader::tryAddKey(StringView key)
{
    if (findKey(key) != Npos)
    {
        return false;
    }

    _keys.push_back(key);
    if (_keySlots.empty() || _keys.size() * 2 > _keySlots.size())
    {
        const Size capacity = _keySlots.empty() ? 32 : _keySlots.size() * 2;
        _keySlots.assign(capacity, 0);
        for (Size index = 0; index < _keys.size(); ++index)
        {
            placeKeySlot(index);
        }
    }
    else
    {
        placeKeySlot(_keys.size() - 1);
    }
    return true;
}

// ---------------------------------------------------------------------------- typed arrays

bool Reader::validateTypedArray(ElementType& elementType, Size& count, Size& dataStart)
{
    const Size elementAt = _position;
    if (_position >= _input.size())
    {
        fail(ErrorCode::Truncated, "Typed array without its element type.", _position);
        return false;
    }
    const Byte element = _input[_position++];
    if (element < ElementTypeBool || element > ElementTypeGuid)
    {
        fail(ErrorCode::BadElementType,
             "Unknown typed array element type " + hexByte(element) + ".", elementAt);
        return false;
    }

    const Size countAt = _position;
    UInt64 declared = 0;
    if (!readVarint(declared))
    {
        return false;
    }
    if (declared > _limits.maxContainerCount())
    {
        fail(ErrorCode::LimitExceeded,
             std::to_string(declared) + " elements, the limit is " +
                 std::to_string(_limits.maxContainerCount()) + ".",
             countAt, LimitKind::ContainerCount);
        return false;
    }

    const Size lengthAt = _position;
    Size length = 0;
    if (!readLength(_limits.maxBinaryBytes(), LimitKind::BinaryBytes, "Typed array", length))
    {
        return false;
    }

    const Size dataAt = _position;
    const Bytes data = _input.subspan(dataAt, length);
    const Size elements = static_cast<Size>(declared);

    const auto lengthMismatch = [&]() {
        fail(ErrorCode::TypedArrayLengthMismatch,
             typedArrayMismatchDetail(elements, length), lengthAt);
        return false;
    };

    switch (element)
    {
        case ElementTypeBool:
        {
            if (length != ceilDiv8(elements))
            {
                return lengthMismatch();
            }
            // Unused high bits of the last byte MUST be 0 (spec/FORMAT.md, section 6).
            if ((elements & 7) != 0 && (data[length - 1] >> (elements & 7)) != 0)
            {
                fail(ErrorCode::TypedArrayLengthMismatch,
                     "Unused bits of the last bool byte are not zero.", dataAt + length - 1);
                return false;
            }
            break;
        }
        case ElementTypeFloat32:
            if (!fixedLengthMatches(elements, 4, length))
            {
                return lengthMismatch();
            }
            break;
        case ElementTypeFloat64:
            if (!fixedLengthMatches(elements, 8, length))
            {
                return lengthMismatch();
            }
            break;
        case ElementTypeGuid:
            if (!fixedLengthMatches(elements, GuidBytes, length))
            {
                return lengthMismatch();
            }
            break;
        case ElementTypeInt:
        {
            Size position = 0;
            for (Size index = 0; index < elements; ++index)
            {
                UInt64 ignored = 0;
                const auto status = detail::tryReadVarint(data, position, ignored);
                if (status == detail::VarintStatus::Overflow)
                {
                    fail(ErrorCode::VarintOverflow,
                         "Varint longer than 64 bits in a typed array.", dataAt + position);
                    return false;
                }
                if (status != detail::VarintStatus::Ok)
                {
                    return lengthMismatch();
                }
            }
            if (position != length)
            {
                return lengthMismatch();
            }
            break;
        }
        case ElementTypeString:
        {
            Size position = 0;
            for (Size index = 0; index < elements; ++index)
            {
                UInt64 size = 0;
                const auto status = detail::tryReadVarint(data, position, size);
                if (status == detail::VarintStatus::Overflow)
                {
                    fail(ErrorCode::VarintOverflow,
                         "Varint longer than 64 bits in a typed array.", dataAt + position);
                    return false;
                }
                if (status != detail::VarintStatus::Ok)
                {
                    return lengthMismatch();
                }
                if (size > _limits.maxStringBytes())
                {
                    fail(ErrorCode::LimitExceeded,
                         "String of " + std::to_string(size) + " bytes, the limit is " +
                             std::to_string(_limits.maxStringBytes()) + ".",
                         dataAt + position, LimitKind::StringBytes);
                    return false;
                }
                if (size > length - position)
                {
                    return lengthMismatch();
                }
                if (_limits.validateUtf8() &&
                    !detail::isValidUtf8(
                        data.subspan(position, static_cast<Size>(size))))
                {
                    fail(ErrorCode::InvalidUtf8, "Invalid UTF-8 in a typed array string.",
                         dataAt + position);
                    return false;
                }
                position += static_cast<Size>(size);
            }
            if (position != length)
            {
                return lengthMismatch();
            }
            break;
        }
        default:
            // Unreachable: the element byte was checked above.
            fail(ErrorCode::BadElementType,
                 "Unknown typed array element type " + hexByte(element) + ".", elementAt);
            return false;
    }

    elementType = static_cast<ElementType>(element);
    count = elements;
    dataStart = dataAt;
    _position += length;
    return true;
}

bool Reader::readBlockHeader(UInt32& typeId, UInt32& recordSize, Size& count, Size& total)
{
    if (!readTypeId(typeId))
    {
        return false;
    }

    const Size at = _position;
    UInt64 size = 0;
    if (!readVarint(size))
    {
        return false;
    }

    const Size countAt = _position;
    UInt64 declared = 0;
    if (!readVarint(declared))
    {
        return false;
    }

    if (declared > _limits.maxContainerCount())
    {
        fail(ErrorCode::LimitExceeded,
             std::to_string(declared) + " records, the limit is " +
                 std::to_string(_limits.maxContainerCount()) + ".",
             countAt, LimitKind::ContainerCount);
        return false;
    }

    // Same two checks as the C# ReadBlockHeader. C# multiplies two ulongs, but both are
    // bounded by int-sized limits there, so the product cannot overflow in practice; the C++
    // division form stays safe even for a larger custom Size limit.
    const UInt64 max = _limits.maxBinaryBytes();
    const bool overLimit =
        size > max || (declared != 0 && size > max / declared);
    if (overLimit)
    {
        fail(ErrorCode::LimitExceeded,
             "Block of " + std::to_string(declared) + " records of " + std::to_string(size) +
                 " bytes, the limit is " + std::to_string(max) + ".",
             at, LimitKind::BinaryBytes);
        return false;
    }

    const UInt64 bytes = size * declared;
    const Size remaining = _input.size() - _position;
    if (bytes > remaining)
    {
        fail(ErrorCode::Truncated,
             "Block of " + std::to_string(bytes) + " bytes, only " + std::to_string(remaining) +
                 " left.",
             at);
        return false;
    }

    // C# ReadBlockHeader ends with CheckStructSize(id, recordSize, at, true): a known struct's
    // record size is checked before the records are read.
    if (!checkStructSize(typeId, static_cast<Size>(size), at, true))
    {
        return false;
    }

    recordSize = static_cast<UInt32>(size);
    count = static_cast<Size>(declared);
    total = static_cast<Size>(bytes);
    return true;
}

bool Reader::checkStructSize(UInt32 typeId, Size size, Size at, bool block)
{
    if (_types == nullptr)
    {
        return true;
    }
    const RegisteredType* type = _types->findStruct(typeId);
    if (type == nullptr || type->layout().size() == size)
    {
        return true;
    }

    fail(ErrorCode::StructSizeMismatch,
         String{block ? "Block of " : "Struct "} + type->toString() + " declares " +
             std::to_string(size) + " bytes per record, the layout has " +
             std::to_string(type->layout().size()) + ".",
         at);
    return false;
}

} // namespace binjson2

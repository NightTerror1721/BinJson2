#include <binjson2/legacy/v1.hpp>

#include <binjson2/dom/array.hpp>
#include <binjson2/dom/block.hpp>
#include <binjson2/dom/extension.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_value.hpp>
#include <binjson2/dom/typed_array.hpp>

#include <dom/tree_ops.hpp>
#include <internal/guid_text.hpp>
#include <internal/little_endian.hpp>
#include <internal/utf8.hpp>

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace binjson2::legacy {

namespace {

// ---------------------------------------------------------------------------- format tables

// The v1 type bytes (spec/FORMAT.md, section 14).
inline constexpr Byte V1Null = 0x00;
inline constexpr Byte V1False = 0x01;
inline constexpr Byte V1True = 0x02;
inline constexpr Byte V1Int8 = 0x03;
inline constexpr Byte V1Int16 = 0x04;
inline constexpr Byte V1Int32 = 0x05;
inline constexpr Byte V1Int64 = 0x06;
inline constexpr Byte V1UInt8 = 0x07;
inline constexpr Byte V1UInt16 = 0x08;
inline constexpr Byte V1UInt32 = 0x09;
inline constexpr Byte V1UInt64 = 0x0A;
inline constexpr Byte V1Float32 = 0x0B;
inline constexpr Byte V1Float64 = 0x0C;
inline constexpr Byte V1String = 0x0D;
inline constexpr Byte V1Array = 0x0E;
inline constexpr Byte V1Object = 0x0F;
inline constexpr Byte V1Binary = 0x10;

// The highest v1 type byte: an object key carries no type byte, so 0x10 is also the last byte
// that can start a document (IsLegacy).
inline constexpr Byte V1LastType = V1Binary;

// A v1 object field takes at least its 4-byte key length plus one type byte; an array element at
// least its type byte. Both bound a declared count before any allocation (the C# ReadCount).
inline constexpr Size MinObjectFieldBytes = 5;
inline constexpr Size MinArrayElementBytes = 1;

// The upper-case two-digit hex of the C# byte.ToString("X2") used by the error details.
[[nodiscard]] String upperHexByte(Byte value)
{
    constexpr char Digits[] = "0123456789ABCDEF";
    String text(2, '0');
    text[0] = Digits[value >> 4];
    text[1] = Digits[value & 0x0F];
    return text;
}

[[nodiscard]] Int64 offsetOf(Size position) noexcept
{
    return static_cast<Int64>(position);
}

} // namespace

bool isLegacy(Bytes data) noexcept
{
    return !data.empty() && data[0] <= V1LastType;
}

// ---------------------------------------------------------------------------- import

namespace {

// The v1 reader, a private equivalent of the C# BJLegacyV1.Importer ref struct. Data errors are
// reported through the ADR 0005 sticky error; the first failing check wins and keeps its offset.
class Importer final {
public:
    Importer(Bytes data, const ReadLimits& limits) noexcept : _data{data}, _limits{limits} {}

    Importer(const Importer&) = delete;
    Importer& operator=(const Importer&) = delete;
    Importer(Importer&&) noexcept = default;
    Importer& operator=(Importer&&) noexcept = default;
    ~Importer() = default;

    // Reads one value. `depth` is 1 for the root; array/object elements are one level deeper.
    [[nodiscard]] bool readValue(Value& value, Size depth);

    [[nodiscard]] Size position() const noexcept { return _position; }
    [[nodiscard]] Int32 duplicateKeys() const noexcept { return _duplicateKeys; }
    // Precondition, asserted: a read has failed.
    [[nodiscard]] const Error& error() const noexcept
    {
        BINJSON2_ASSERT(_error.has_value());
        return *_error;
    }

private:
    // Records the first error only.
    void fail(ErrorCode code, String detail, Int64 offset, LimitKind limit = LimitKind::None);
    // Consumes `size` bytes at `at`, or reports Truncated at `at`.
    [[nodiscard]] bool take(Size size, Size at, Bytes& bytes);
    // Consumes the Int32 length of a String/Binary payload and validates it against its limit
    // and the bytes left (the C# ReadLength). `at` is where the length field starts.
    [[nodiscard]] bool readLength(Size limit, LimitKind kind, StringView what, Size at,
                                  Size& length);
    // Consumes the Int32 count of an array/object (the C# ReadCount).
    [[nodiscard]] bool readCount(Size minBytesPerEntry, Size at, Size& count);
    // Consumes the Int32 length field and returns a view of the UTF-8 body (the C# ReadText).
    [[nodiscard]] bool readText(StringView& text, Size at);
    [[nodiscard]] bool checkDepth(Size depth, Size at);

    Bytes _data{};
    ReadLimits _limits{};
    Size _position = 0;
    UInt64 _nodes = 0;
    Int32 _duplicateKeys = 0;
    std::optional<Error> _error{};
};

void Importer::fail(ErrorCode code, String detail, Int64 offset, LimitKind limit)
{
    if (!_error)
    {
        _error.emplace(code, std::move(detail), offset, String{}, limit);
    }
}

bool Importer::take(Size size, Size at, Bytes& bytes)
{
    if (size > _data.size() - _position)
    {
        fail(ErrorCode::Truncated, "Legacy value cut by the end of the data.", offsetOf(at));
        return false;
    }
    bytes = _data.subspan(_position, size);
    _position += size;
    return true;
}

bool Importer::checkDepth(Size depth, Size at)
{
    if (depth > _limits.maxDepth())
    {
        fail(ErrorCode::LimitExceeded,
             "Nesting deeper than " + std::to_string(_limits.maxDepth()) + ".", offsetOf(at),
             LimitKind::Depth);
        return false;
    }
    return true;
}

bool Importer::readLength(Size limit, LimitKind kind, StringView what, Size at, Size& length)
{
    Bytes field{};
    if (!take(4, at, field))
    {
        return false;
    }
    const auto declared = static_cast<Int32>(static_cast<UInt32>(detail::loadLittleEndian(field)));
    if (declared <= 0)
    {
        // v1 wrote 0 or a negative length for an empty payload (section 14).
        length = 0;
        return true;
    }

    const Size count = static_cast<Size>(declared);
    if (count > limit)
    {
        fail(ErrorCode::LimitExceeded,
             String{what} + " of " + std::to_string(count) + " bytes, the limit is " +
                 std::to_string(limit) + ".",
             offsetOf(at), kind);
        return false;
    }
    if (count > _data.size() - _position)
    {
        fail(ErrorCode::Truncated,
             String{what} + " of " + std::to_string(count) + " bytes, only " +
                 std::to_string(_data.size() - _position) + " left.",
             offsetOf(at));
        return false;
    }
    length = count;
    return true;
}

bool Importer::readCount(Size minBytesPerEntry, Size at, Size& count)
{
    Bytes field{};
    if (!take(4, at, field))
    {
        return false;
    }
    const auto declared = static_cast<Int32>(static_cast<UInt32>(detail::loadLittleEndian(field)));
    if (declared <= 0)
    {
        count = 0;
        return true;
    }

    const Size entries = static_cast<Size>(declared);
    if (entries > _limits.maxContainerCount())
    {
        fail(ErrorCode::LimitExceeded,
             std::to_string(entries) + " entries, the limit is " +
                 std::to_string(_limits.maxContainerCount()) + ".",
             offsetOf(at), LimitKind::ContainerCount);
        return false;
    }
    // 64-bit so a forged count cannot overflow before the comparison.
    const UInt64 needed =
        static_cast<UInt64>(entries) * static_cast<UInt64>(minBytesPerEntry);
    const Size left = _data.size() - _position;
    if (needed > left)
    {
        fail(ErrorCode::Truncated,
             std::to_string(entries) + " entries declared, only " + std::to_string(left) +
                 " bytes left.",
             offsetOf(at));
        return false;
    }
    count = entries;
    return true;
}

bool Importer::readText(StringView& text, Size at)
{
    Size length = 0;
    if (!readLength(_limits.maxStringBytes(), LimitKind::StringBytes, "String", at, length))
    {
        return false;
    }
    if (length == 0)
    {
        text = StringView{};
        return true;
    }

    const Size start = _position;
    Bytes bytes{};
    if (!take(length, at, bytes))
    {
        return false;
    }
    if (_limits.validateUtf8() && !detail::isValidUtf8(bytes))
    {
        // The reference reports the first string byte, not the value start (Q-009: with
        // validation off the port keeps the raw bytes).
        fail(ErrorCode::InvalidUtf8, "Invalid UTF-8 in a legacy string.", offsetOf(start));
        return false;
    }
    text = StringView{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    return true;
}

bool Importer::readValue(Value& value, Size depth)
{
    const Size start = _position;
    if (++_nodes > _limits.maxNodes())
    {
        fail(ErrorCode::LimitExceeded,
             "More than " + std::to_string(_limits.maxNodes()) + " values.", offsetOf(start),
             LimitKind::Nodes);
        return false;
    }

    Bytes tag{};
    if (!take(1, start, tag))
    {
        return false;
    }

    switch (tag[0])
    {
        case V1Null:
            value = Value{};
            return true;
        case V1False:
            value = Value::boolean(false);
            return true;
        case V1True:
            value = Value::boolean(true);
            return true;
        case V1Int8:
        {
            Bytes payload{};
            if (!take(1, start, payload))
            {
                return false;
            }
            value = Value::int64(static_cast<Int64>(static_cast<Int8>(payload[0])));
            return true;
        }
        case V1Int16:
        {
            Bytes payload{};
            if (!take(2, start, payload))
            {
                return false;
            }
            value = Value::int64(static_cast<Int64>(
                static_cast<Int16>(detail::loadLittleEndian(payload))));
            return true;
        }
        case V1Int32:
        {
            Bytes payload{};
            if (!take(4, start, payload))
            {
                return false;
            }
            value = Value::int64(static_cast<Int64>(static_cast<Int32>(
                static_cast<UInt32>(detail::loadLittleEndian(payload)))));
            return true;
        }
        case V1Int64:
        {
            Bytes payload{};
            if (!take(8, start, payload))
            {
                return false;
            }
            value = Value::int64(static_cast<Int64>(detail::loadLittleEndian(payload)));
            return true;
        }
        case V1UInt8:
        {
            Bytes payload{};
            if (!take(1, start, payload))
            {
                return false;
            }
            value = Value::int64(static_cast<Int64>(payload[0]));
            return true;
        }
        case V1UInt16:
        {
            Bytes payload{};
            if (!take(2, start, payload))
            {
                return false;
            }
            value = Value::int64(static_cast<Int64>(detail::loadLittleEndian(payload)));
            return true;
        }
        case V1UInt32:
        {
            Bytes payload{};
            if (!take(4, start, payload))
            {
                return false;
            }
            value = Value::int64(static_cast<Int64>(detail::loadLittleEndian(payload)));
            return true;
        }
        case V1UInt64:
        {
            Bytes payload{};
            if (!take(8, start, payload))
            {
                return false;
            }
            value = Value::uint64(detail::loadLittleEndian(payload));
            return true;
        }
        case V1Float32:
        {
            Bytes payload{};
            if (!take(4, start, payload))
            {
                return false;
            }
            value = Value::float32Bits(static_cast<UInt32>(detail::loadLittleEndian(payload)));
            return true;
        }
        case V1Float64:
        {
            Bytes payload{};
            if (!take(8, start, payload))
            {
                return false;
            }
            value = Value::float64Bits(detail::loadLittleEndian(payload));
            return true;
        }
        case V1String:
        {
            StringView text{};
            if (!readText(text, start))
            {
                return false;
            }
            value = Value::string(text);
            return true;
        }
        case V1Binary:
        {
            Size length = 0;
            if (!readLength(_limits.maxBinaryBytes(), LimitKind::BinaryBytes, "Binary", start,
                            length))
            {
                return false;
            }
            Bytes payload{};
            if (!take(length, start, payload))
            {
                return false;
            }
            value = Value::binary(payload);
            return true;
        }
        case V1Array:
        {
            if (!checkDepth(depth, start))
            {
                return false;
            }
            Size count = 0;
            if (!readCount(MinArrayElementBytes, start, count))
            {
                return false;
            }
            // The count is bounded by the bytes left, so this reservation is safe.
            auto array = std::make_shared<Array>(count);
            for (Size index = 0; index < count; ++index)
            {
                Value element;
                if (!readValue(element, depth + 1))
                {
                    return false;
                }
                array->add(std::move(element));
            }
            value = Value::array(std::move(array));
            return true;
        }
        case V1Object:
        {
            if (!checkDepth(depth, start))
            {
                return false;
            }
            Size count = 0;
            if (!readCount(MinObjectFieldBytes, start, count))
            {
                return false;
            }
            auto object = std::make_shared<Object>(count);
            for (Size index = 0; index < count; ++index)
            {
                StringView key{};
                // The key starts at the current position, the offset the reference reports for
                // a bad key length.
                if (!readText(key, _position))
                {
                    return false;
                }
                Value field;
                if (!readValue(field, depth + 1))
                {
                    return false;
                }
                if (!object->tryAdd(key, field))
                {
                    // v1 kept the last value at the position of the first.
                    object->set(key, std::move(field));
                    ++_duplicateKeys;
                }
            }
            value = Value::object(std::move(object));
            return true;
        }
        default:
            fail(ErrorCode::BadTag, "Unknown legacy type 0x" + upperHexByte(tag[0]) + ".",
                 offsetOf(start));
            return false;
    }
}

} // namespace

Result<Value> import(Bytes data, ReadLimits limits, Int32* duplicateKeys)
{
    BINJSON2_ASSERT(limits.isValid());
    if (data.empty())
    {
        return std::unexpected(Error{ErrorCode::Truncated, "Empty legacy document.", 0});
    }
    if (!isLegacy(data))
    {
        return std::unexpected(Error{
            ErrorCode::LegacyFormat,
            "First byte 0x" + upperHexByte(data[0]) + " is not a legacy BinJson type.", 0});
    }
    if (static_cast<UInt64>(data.size()) > limits.maxDecodedBytes())
    {
        return std::unexpected(Error{
            ErrorCode::LimitExceeded,
            "Legacy document of " + std::to_string(data.size()) + " bytes over the limit.", 0,
            String{}, LimitKind::DecodedBytes});
    }

    Importer importer{data, limits};
    Value value;
    if (!importer.readValue(value, 1))
    {
        return std::unexpected(importer.error());
    }
    if (importer.position() != data.size())
    {
        return std::unexpected(Error{
            ErrorCode::TrailingBytes,
            std::to_string(data.size() - importer.position()) + " bytes after the root value.",
            offsetOf(importer.position())});
    }
    if (duplicateKeys != nullptr)
    {
        *duplicateKeys = importer.duplicateKeys();
    }
    return value;
}

// ---------------------------------------------------------------------------- export

namespace {

// The C# BJValueComparer.CheckDepth: a tree deeper than this (or one that contains itself) is a
// documented precondition, not a data error (ADR 0005, section 7).
void checkTreeDepth([[maybe_unused]] Size depth) noexcept
{
    BINJSON2_ASSERT(depth <= detail::MaxTreeDepth);
}

void writeInt32(ByteVector& output, Int64 value)
{
    detail::appendLittleEndian(output, static_cast<UInt64>(value), 4);
}

// Writes the type byte and the low `size` bytes of `bits` little-endian.
void writeFixed(ByteVector& output, Byte type, UInt64 bits, Size size)
{
    output.push_back(type);
    detail::appendLittleEndian(output, bits, size);
}

void writeText(ByteVector& output, StringView text)
{
    const Size count = text.size();
    BINJSON2_ASSERT(count <= static_cast<Size>(std::numeric_limits<Int32>::max()));
    writeInt32(output, static_cast<Int64>(count));
    if (count == 0)
    {
        return;
    }
    const auto* bytes = reinterpret_cast<const Byte*>(text.data());
    output.insert(output.end(), bytes, bytes + count);
}

void writeBinary(ByteVector& output, Bytes data)
{
    BINJSON2_ASSERT(data.size() <= static_cast<Size>(std::numeric_limits<Int32>::max()));
    output.push_back(V1Binary);
    writeInt32(output, static_cast<Int64>(data.size()));
    output.insert(output.end(), data.begin(), data.end());
}

[[nodiscard]] Status writeV1Value(ByteVector& output, const Value& value, Size depth);

[[nodiscard]] Status writeV1Array(ByteVector& output, const Array& array, Size depth)
{
    checkTreeDepth(depth);
    BINJSON2_ASSERT(array.size() <= static_cast<Size>(std::numeric_limits<Int32>::max()));
    output.push_back(V1Array);
    writeInt32(output, static_cast<Int64>(array.size()));
    for (const Value& element : array.items())
    {
        if (Status status = writeV1Value(output, element, depth + 1); !status)
        {
            return status;
        }
    }
    return {};
}

[[nodiscard]] Status writeV1Object(ByteVector& output, const Object& object, Size depth)
{
    checkTreeDepth(depth);
    BINJSON2_ASSERT(object.size() <= static_cast<Size>(std::numeric_limits<Int32>::max()));
    output.push_back(V1Object);
    writeInt32(output, static_cast<Int64>(object.size()));
    for (const Object::Field& field : object.fields())
    {
        writeText(output, field.key);
        if (Status status = writeV1Value(output, field.value, depth + 1); !status)
        {
            return status;
        }
    }
    return {};
}

Status writeV1Value(ByteVector& output, const Value& value, Size depth)
{
    switch (value.kind())
    {
        case Value::Kind::Null:
            output.push_back(V1Null);
            return {};
        case Value::Kind::Bool:
            output.push_back(value.bits() != 0 ? V1True : V1False);
            return {};
        case Value::Kind::Integer:
            if (value.numberKind() == NumberKind::UInt64)
            {
                writeFixed(output, V1UInt64, value.bits(), 8);
            }
            else
            {
                const Int64 number = static_cast<Int64>(value.bits());
                if (number >= std::numeric_limits<Int32>::min() &&
                    number <= std::numeric_limits<Int32>::max())
                {
                    writeFixed(output, V1Int32, value.bits(), 4);
                }
                else
                {
                    writeFixed(output, V1Int64, value.bits(), 8);
                }
            }
            return {};
        case Value::Kind::Float:
            if (value.numberKind() == NumberKind::Float32)
            {
                writeFixed(output, V1Float32, value.bits(), 4);
            }
            else
            {
                writeFixed(output, V1Float64, value.bits(), 8);
            }
            return {};
        case Value::Kind::Timestamp:
            // v1 has no timestamp type; milliseconds as an Int64 (section 14).
            writeFixed(output, V1Int64, value.bits(), 8);
            return {};
        case Value::Kind::String:
        {
            const auto text = value.asString();
            BINJSON2_ASSERT(text.has_value());
            output.push_back(V1String);
            writeText(output, *text);
            return {};
        }
        case Value::Kind::Guid:
        {
            const auto guid = value.asGuid();
            BINJSON2_ASSERT(guid.has_value());
            output.push_back(V1String);
            writeText(output, detail::formatGuid(*guid));
            return {};
        }
        case Value::Kind::Binary:
        {
            const auto data = value.asBinary();
            BINJSON2_ASSERT(data.has_value());
            writeBinary(output, *data);
            return {};
        }
        case Value::Kind::Array:
        {
            const auto array = value.asArray();
            BINJSON2_ASSERT(array.has_value());
            return writeV1Array(output, **array, depth);
        }
        case Value::Kind::Object:
        {
            const auto object = value.asObject();
            BINJSON2_ASSERT(object.has_value());
            return writeV1Object(output, **object, depth);
        }
        case Value::Kind::TypedArray:
        {
            const auto typed = value.asTypedArray();
            BINJSON2_ASSERT(typed.has_value());
            // A typed array becomes a normal array at the same depth (the C# ToArray()).
            const std::shared_ptr<Array> array = (*typed)->toArray();
            BINJSON2_ASSERT(array != nullptr);
            return writeV1Array(output, *array, depth);
        }
        case Value::Kind::Struct:
        {
            const auto record = value.asStruct();
            BINJSON2_ASSERT(record.has_value());
            if ((*record)->type() == nullptr)
            {
                writeBinary(output, (*record)->data());
                return {};
            }
            auto object = (*record)->toObject();
            if (!object)
            {
                return std::unexpected(object.error());
            }
            return writeV1Object(output, *object, depth);
        }
        case Value::Kind::Block:
        {
            const auto block = value.asBlock();
            BINJSON2_ASSERT(block.has_value());
            if ((*block)->type() == nullptr)
            {
                writeBinary(output, (*block)->data());
                return {};
            }
            auto array = (*block)->toObjects();
            if (!array)
            {
                return std::unexpected(array.error());
            }
            return writeV1Array(output, *array, depth);
        }
        case Value::Kind::Extension:
        {
            checkTreeDepth(depth);
            const auto extension = value.asExtension();
            BINJSON2_ASSERT(extension.has_value());
            const Extension& source = **extension;

            // A converter payload is written as its value; one that does not decode falls back
            // to binary, exactly where the reference catches the format error.
            bool asValue = false;
            Value payload;
            if (source.type() != nullptr && source.type()->payloadIsValue())
            {
                if (auto decoded = source.payloadAsValue(); decoded)
                {
                    payload = std::move(*decoded);
                    asValue = true;
                }
            }
            if (asValue)
            {
                return writeV1Value(output, payload, depth + detail::ExtensionDepthCost);
            }
            writeBinary(output, source.payload());
            return {};
        }
    }
    return {};
}

} // namespace

Result<ByteVector> exportValue(const Value& value)
{
    ByteVector output;
    output.reserve(64);
    if (Status status = writeV1Value(output, value, 0); !status)
    {
        return std::unexpected(status.error());
    }
    return output;
}

} // namespace binjson2::legacy

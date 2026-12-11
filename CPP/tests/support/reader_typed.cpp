#include "reader_typed.hpp"

#include <internal/varint.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace test_support {

namespace {

using binjson2::Byte;
using binjson2::Bytes;
using binjson2::ElementType;
using binjson2::Int64;
using binjson2::Reader;
using binjson2::Size;
using binjson2::StringView;
using binjson2::UInt32;
using binjson2::UInt64;

// Tag bytes of spec/FORMAT.md, section 3, for the dispatch only. The reader owns every rule.
constexpr Byte TagFixIntFirst = 0x40;
constexpr Byte TagFixIntLast = 0x7F;
constexpr Byte TagFixStrFirst = 0x80;
constexpr Byte TagFixStrLast = 0x9F;
constexpr Byte TagFixArrayFirst = 0xA0;
constexpr Byte TagFixArrayLast = 0xAF;
constexpr Byte TagFixObjectFirst = 0xB0;
constexpr Byte TagFixObjectLast = 0xBF;
constexpr Byte TagFixNegFirst = 0xE0;

template <class T>
[[nodiscard]] T require(binjson2::Result<T> result)
{
    if (!result)
    {
        throw ReaderTypedError{result.error()};
    }
    return *std::move(result);
}

void require(binjson2::Status status)
{
    if (!status)
    {
        throw ReaderTypedError{status.error()};
    }
}

// Validates a result whose value is not needed (the consume path). A template is enough for
// both Result<T> and Result<void> because it never dereferences the value.
template <class T>
void requireOk(binjson2::Result<T> result)
{
    if (!result)
    {
        throw ReaderTypedError{result.error()};
    }
}

[[nodiscard]] UInt64 magnitudeOf(Int64 value) noexcept
{
    if (value >= 0)
    {
        return static_cast<UInt64>(value);
    }
    return static_cast<UInt64>(-(value + 1)) + 1;
}

[[nodiscard]] TypedValue intValue(Int64 value)
{
    return TypedValue::integer(value < 0, magnitudeOf(value));
}

[[nodiscard]] TypedValue stringValue(StringView text)
{
    return TypedValue::string(std::string{text});
}

[[nodiscard]] std::vector<std::uint8_t> copyBytes(Bytes data)
{
    if (data.empty())
    {
        return {};
    }
    return std::vector<std::uint8_t>{data.begin(), data.end()};
}

[[nodiscard]] UInt64 loadLittleEndian(Bytes data) noexcept
{
    UInt64 value = 0;
    for (Size index = 0; index < data.size(); ++index)
    {
        value |= static_cast<UInt64>(data[index]) << (8 * index);
    }
    return value;
}

[[nodiscard]] const VectorType& requireType(const VectorSet& set, UInt32 typeId)
{
    for (const VectorType& type : set.registry)
    {
        if (type.id == typeId)
        {
            return type;
        }
    }
    throw std::runtime_error{"type id " + std::to_string(typeId) +
                             " is not in the vector registry"};
}

[[nodiscard]] Size layoutSize(const VectorType& type)
{
    Size size = 0;
    for (const VectorField& field : type.fields)
    {
        size += fieldSize(field.type);
    }
    return size;
}

// Little-endian, no padding (spec/FORMAT.md, section 7.1). The reader only preserved the raw
// record; unpacking it is the vector model's job (the typed registry wrappers are PORT-012c).
[[nodiscard]] TypedValue unpackField(const VectorField& field, Bytes bytes)
{
    const std::string role = "field \"" + field.name + "\"";
    const Size size = fieldSize(field.type);
    if (bytes.size() != size)
    {
        throw std::runtime_error{role + " of type \"" + field.type + "\" needs " +
                                 std::to_string(size) + " bytes, the record has " +
                                 std::to_string(bytes.size())};
    }

    const UInt64 raw = loadLittleEndian(bytes);

    if (field.type == "bool8")
    {
        if (bytes[0] > 1)
        {
            throw std::runtime_error{role + " is a bool8 that is neither 0 nor 1"};
        }
        return TypedValue::boolean(bytes[0] != 0);
    }
    if (field.type == "int8")
    {
        return intValue(static_cast<Int64>(static_cast<std::int8_t>(bytes[0])));
    }
    if (field.type == "uint8")
    {
        return TypedValue::integer(false, raw);
    }
    if (field.type == "int16")
    {
        return intValue(static_cast<Int64>(
            static_cast<std::int16_t>(static_cast<std::uint16_t>(raw))));
    }
    if (field.type == "uint16")
    {
        return TypedValue::integer(false, raw);
    }
    if (field.type == "int32")
    {
        return intValue(static_cast<Int64>(
            static_cast<std::int32_t>(static_cast<std::uint32_t>(raw))));
    }
    if (field.type == "uint32")
    {
        return TypedValue::integer(false, raw);
    }
    if (field.type == "int64")
    {
        return intValue(static_cast<Int64>(raw));
    }
    if (field.type == "uint64")
    {
        return TypedValue::integer(false, raw);
    }
    if (field.type == "float32")
    {
        return TypedValue::float32(static_cast<std::uint32_t>(raw));
    }
    if (field.type == "float64")
    {
        return TypedValue::float64(raw);
    }

    throw std::runtime_error{role + " has an unknown type \"" + field.type + "\""};
}

[[nodiscard]] TypedValue unpackRecord(const VectorType& type, Bytes record)
{
    std::vector<std::string> names;
    std::vector<TypedValue> values;
    names.reserve(type.fields.size());
    values.reserve(type.fields.size());

    Size offset = 0;
    for (const VectorField& field : type.fields)
    {
        const Size size = fieldSize(field.type);
        if (offset > record.size() || record.size() - offset < size)
        {
            throw std::runtime_error{"a record of type \"" + type.name +
                                     "\" is shorter than its registry layout"};
        }
        names.push_back(field.name);
        values.push_back(unpackField(field, record.subspan(offset, size)));
        offset += size;
    }
    if (offset != record.size())
    {
        throw std::runtime_error{"a record of type \"" + type.name +
                                 "\" has bytes beyond its registry layout"};
    }

    return TypedValue::structValue(type.id, std::move(names), std::move(values));
}

[[nodiscard]] std::string elementTypeText(ElementType elementType)
{
    switch (elementType)
    {
        case ElementType::Bool: return "bool";
        case ElementType::Int: return "int";
        case ElementType::Float32: return "float32";
        case ElementType::Float64: return "float64";
        case ElementType::String: return "string";
        case ElementType::Guid: return "guid";
    }
    throw std::logic_error{"unknown typed-array element type"};
}

// Decodes the already-validated element data (spec/FORMAT.md, section 6).
[[nodiscard]] std::vector<TypedValue> unpackTypedData(const Reader::TypedArrayView& view)
{
    std::vector<TypedValue> elements;
    Size position = 0;

    const auto need = [&view, &position](Size bytes, std::string_view role) {
        if (position > view.data.size() || view.data.size() - position < bytes)
        {
            throw std::logic_error{"typed " + std::string{role} +
                                   " data is shorter than the reader reported"};
        }
    };

    switch (view.elementType)
    {
        case ElementType::Bool:
        {
            const Size required = view.count / 8 + (view.count % 8 != 0 ? 1 : 0);
            if (view.data.size() != required)
            {
                throw std::logic_error{"typed bool data does not match its count"};
            }
            for (Size index = 0; index < view.count; ++index)
            {
                const bool bit = ((view.data[index >> 3] >> (index & 7)) & 1) != 0;
                elements.push_back(TypedValue::boolean(bit));
            }
            break;
        }
        case ElementType::Int:
        {
            for (Size index = 0; index < view.count; ++index)
            {
                UInt64 raw = 0;
                if (binjson2::detail::tryReadVarint(view.data, position, raw) !=
                    binjson2::detail::VarintStatus::Ok)
                {
                    throw std::logic_error{"typed int data does not decode"};
                }
                elements.push_back(intValue(binjson2::detail::unZigzag(raw)));
            }
            break;
        }
        case ElementType::Float32:
        {
            for (Size index = 0; index < view.count; ++index)
            {
                need(4, "float32");
                elements.push_back(TypedValue::float32(
                    static_cast<std::uint32_t>(loadLittleEndian(view.data.subspan(position, 4)))));
                position += 4;
            }
            break;
        }
        case ElementType::Float64:
        {
            for (Size index = 0; index < view.count; ++index)
            {
                need(8, "float64");
                elements.push_back(TypedValue::float64(loadLittleEndian(view.data.subspan(position, 8))));
                position += 8;
            }
            break;
        }
        case ElementType::String:
        {
            for (Size index = 0; index < view.count; ++index)
            {
                UInt64 length = 0;
                if (binjson2::detail::tryReadVarint(view.data, position, length) !=
                    binjson2::detail::VarintStatus::Ok)
                {
                    throw std::logic_error{"typed string data does not decode"};
                }
                need(static_cast<Size>(length), "string");
                if (length == 0)
                {
                    elements.push_back(TypedValue::string(std::string{}));
                    continue;
                }
                const auto* text = reinterpret_cast<const char*>(view.data.data() + position);
                elements.push_back(TypedValue::string(std::string{text, static_cast<Size>(length)}));
                position += static_cast<Size>(length);
            }
            break;
        }
        case ElementType::Guid:
        {
            for (Size index = 0; index < view.count; ++index)
            {
                need(16, "guid");
                elements.push_back(TypedValue::guid(
                    copyBytes(view.data.subspan(position, 16))));
                position += 16;
            }
            break;
        }
    }

    return elements;
}

// Reads one tag through the public reader API and builds the typed model.
[[nodiscard]] TypedValue readValue(Reader& reader, const VectorSet& set);

[[nodiscard]] TypedValue readArrayValue(Reader& reader, const VectorSet& set)
{
    const Size count = require(reader.beginArray());
    std::vector<TypedValue> elements;
    for (Size index = 0; index < count; ++index)
    {
        elements.push_back(readValue(reader, set));
    }
    require(reader.endArray());
    return TypedValue::array(std::move(elements));
}

[[nodiscard]] TypedValue readObjectValue(Reader& reader, const VectorSet& set)
{
    const Size count = require(reader.beginObject());
    std::vector<std::string> keys;
    std::vector<TypedValue> values;
    for (Size index = 0; index < count; ++index)
    {
        keys.emplace_back(require(reader.readKey()));
        values.push_back(readValue(reader, set));
    }
    require(reader.endObject());
    return TypedValue::object(std::move(keys), std::move(values));
}

[[nodiscard]] TypedValue readTypedArrayValue(Reader& reader)
{
    const auto view = require(reader.readTypedArray());
    return TypedValue::typedArray(elementTypeText(view.elementType),
                                  unpackTypedData(view));
}

[[nodiscard]] TypedValue readStructValue(Reader& reader, const VectorSet& set)
{
    const auto view = require(reader.readStruct());
    const VectorType& type = requireType(set, view.typeId);
    return unpackRecord(type, view.record);
}

[[nodiscard]] TypedValue readBlockValue(Reader& reader, const VectorSet& set)
{
    const auto view = require(reader.readBlock());
    const VectorType& type = requireType(set, view.typeId);
    const Size layout = layoutSize(type);
    if (view.recordSize != layout)
    {
        throw std::runtime_error{"a block of type \"" + type.name + "\" declares " +
                                 std::to_string(view.recordSize) +
                                 " bytes per record, the layout has " +
                                 std::to_string(layout)};
    }

    std::vector<TypedValue> records;
    Size offset = 0;
    for (Size index = 0; index < view.count; ++index)
    {
        if (layout == 0)
        {
            records.push_back(unpackRecord(type, Bytes{}));
            continue;
        }
        if (offset > view.data.size() || view.data.size() - offset < layout)
        {
            throw std::runtime_error{"a block of type \"" + type.name +
                                     "\" is shorter than its declared records"};
        }
        records.push_back(unpackRecord(type, view.data.subspan(offset, layout)));
        offset += layout;
    }
    if (offset != view.data.size())
    {
        throw std::runtime_error{"a block of type \"" + type.name +
                                 "\" has bytes beyond its declared records"};
    }

    return TypedValue::block(type.id, std::move(records));
}

// Reserved tags are not a value. Route them through the reader so the test sees the reader's
// own ReservedTag error (code, offset and path), then fail loudly if it accepted the tag.
[[noreturn]] void throwReservedTag(Reader& reader, Byte tag)
{
    const binjson2::Status status = reader.readNull();
    if (!status)
    {
        throw ReaderTypedError{status.error()};
    }
    throw std::logic_error{"the reader accepted reserved tag " + std::to_string(tag)};
}

[[nodiscard]] TypedValue readValue(Reader& reader, const VectorSet& set)
{
    const Byte tag = require(reader.peekTag());

    if (tag >= TagFixIntFirst && tag <= TagFixIntLast)
    {
        return intValue(require(reader.readInt64()));
    }
    if (tag >= TagFixNegFirst)
    {
        return intValue(require(reader.readInt64()));
    }
    if (tag >= TagFixStrFirst && tag <= TagFixStrLast)
    {
        return stringValue(require(reader.readStringView()));
    }
    if (tag >= TagFixArrayFirst && tag <= TagFixArrayLast)
    {
        return readArrayValue(reader, set);
    }
    if (tag >= TagFixObjectFirst && tag <= TagFixObjectLast)
    {
        return readObjectValue(reader, set);
    }

    switch (tag)
    {
        case 0x00:
            require(reader.readNull());
            return TypedValue::null();
        case 0x01:
        case 0x02:
            return TypedValue::boolean(require(reader.readBool()));
        case 0x03:
            return intValue(require(reader.readInt64()));
        case 0x04:
            return TypedValue::integer(false, require(reader.readUInt64()));
        case 0x05:
        case 0x07:
            return TypedValue::float32(require(reader.readFloat32Bits()));
        case 0x06:
            return TypedValue::float64(require(reader.readFloat64Bits()));
        case 0x08:
        case 0x09:
        case 0x0A:
            return stringValue(require(reader.readStringView()));
        case 0x0B:
            return TypedValue::binary(copyBytes(require(reader.readBinaryView())));
        case 0x0C:
            return readArrayValue(reader, set);
        case 0x0D:
            return readObjectValue(reader, set);
        case 0x0E:
            return readTypedArrayValue(reader);
        case 0x0F:
            return readBlockValue(reader, set);
        case 0x10:
            return readStructValue(reader, set);
        case 0x11:
        {
            const auto view = require(reader.readExtension());
            return TypedValue::extension(view.typeId, copyBytes(view.payload));
        }
        case 0x12:
        {
            const auto guid = require(reader.readGuid());
            return TypedValue::guid(std::vector<std::uint8_t>{guid.begin(), guid.end()});
        }
        case 0x13:
        {
            const Int64 value = require(reader.readTimestamp());
            return TypedValue::timestamp(value < 0, magnitudeOf(value));
        }
        default:
            throwReservedTag(reader, tag);
    }
}

// Same dispatch as readValue, without building a model. Used for the invalid vectors.
void consumeValue(Reader& reader)
{
    const Byte tag = require(reader.peekTag());

    if (tag >= TagFixIntFirst && tag <= TagFixIntLast)
    {
        requireOk(reader.readInt64());
        return;
    }
    if (tag >= TagFixNegFirst)
    {
        requireOk(reader.readInt64());
        return;
    }
    if (tag >= TagFixStrFirst && tag <= TagFixStrLast)
    {
        requireOk(reader.readStringView());
        return;
    }
    if (tag >= TagFixArrayFirst && tag <= TagFixArrayLast)
    {
        const Size count = require(reader.beginArray());
        for (Size index = 0; index < count; ++index)
        {
            consumeValue(reader);
        }
        requireOk(reader.endArray());
        return;
    }
    if (tag >= TagFixObjectFirst && tag <= TagFixObjectLast)
    {
        const Size count = require(reader.beginObject());
        for (Size index = 0; index < count; ++index)
        {
            requireOk(reader.readKey());
            consumeValue(reader);
        }
        requireOk(reader.endObject());
        return;
    }

    switch (tag)
    {
        case 0x00: requireOk(reader.readNull()); return;
        case 0x01:
        case 0x02: requireOk(reader.readBool()); return;
        case 0x03: requireOk(reader.readInt64()); return;
        case 0x04: requireOk(reader.readUInt64()); return;
        case 0x05:
        case 0x07: requireOk(reader.readFloat32Bits()); return;
        case 0x06: requireOk(reader.readFloat64Bits()); return;
        case 0x08:
        case 0x09:
        case 0x0A: requireOk(reader.readStringView()); return;
        case 0x0B: requireOk(reader.readBinaryView()); return;
        case 0x0C:
        {
            const Size count = require(reader.beginArray());
            for (Size index = 0; index < count; ++index)
            {
                consumeValue(reader);
            }
            requireOk(reader.endArray());
            return;
        }
        case 0x0D:
        {
            const Size count = require(reader.beginObject());
            for (Size index = 0; index < count; ++index)
            {
                requireOk(reader.readKey());
                consumeValue(reader);
            }
            requireOk(reader.endObject());
            return;
        }
        case 0x0E: requireOk(reader.readTypedArray()); return;
        case 0x0F: requireOk(reader.readBlock()); return;
        case 0x10: requireOk(reader.readStruct()); return;
        case 0x11: requireOk(reader.readExtension()); return;
        case 0x12: requireOk(reader.readGuid()); return;
        case 0x13: requireOk(reader.readTimestamp()); return;
        default: throwReservedTag(reader, tag);
    }
}

} // namespace

ReaderTypedError::ReaderTypedError(binjson2::Error error)
    : std::runtime_error{error.to_string()}, _error{std::move(error)}
{
}

TypedValue readTypedValue(Reader& reader, const VectorSet& set)
{
    return readValue(reader, set);
}

void consumeTypedValue(Reader& reader)
{
    consumeValue(reader);
}

} // namespace test_support

#include "writer_typed.hpp"

#include <internal/varint.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace test_support {

namespace {

using binjson2::Bytes;
using binjson2::ElementType;
using binjson2::Int64;
using binjson2::MutableBytes;
using binjson2::UInt32;
using binjson2::UInt64;
using binjson2::Writer;

constexpr std::uint64_t Int64Magnitude = std::uint64_t{1} << 63;

[[nodiscard]] const VectorType& requireType(const VectorSet& set, std::uint32_t typeId,
                                            std::string_view role)
{
    for (const VectorType& type : set.registry)
    {
        if (type.id == typeId)
        {
            return type;
        }
    }
    throw std::runtime_error{std::string{role} + ": type id " + std::to_string(typeId) +
                             " is not in the vector registry"};
}

[[nodiscard]] Int64 asSigned(const TypedValue& value, std::string_view role)
{
    const std::uint64_t magnitude = value.integerMagnitude();
    if (!value.integerIsNegative())
    {
        if (magnitude > static_cast<std::uint64_t>(std::numeric_limits<Int64>::max()))
        {
            throw std::runtime_error{std::string{role} + ": " + std::to_string(magnitude) +
                                     " does not fit in a signed 64-bit value"};
        }
        return static_cast<Int64>(magnitude);
    }
    if (magnitude > Int64Magnitude)
    {
        throw std::runtime_error{std::string{role} + ": -" + std::to_string(magnitude) +
                                 " does not fit in a signed 64-bit value"};
    }
    if (magnitude == Int64Magnitude)
    {
        return std::numeric_limits<Int64>::min();
    }
    return -static_cast<Int64>(magnitude);
}

void appendVarint(std::vector<std::uint8_t>& out, std::uint64_t value)
{
    const std::size_t size = binjson2::detail::varintSize(value);
    const std::size_t start = out.size();
    out.resize(start + size);
    binjson2::detail::writeVarint(MutableBytes{out.data() + start, size}, value);
}

void appendLittleEndian(std::vector<std::uint8_t>& out, std::uint64_t bits,
                        std::size_t byteCount)
{
    for (std::size_t index = 0; index < byteCount; ++index)
    {
        out.push_back(static_cast<std::uint8_t>((bits >> (8 * index)) & 0xFF));
    }
}

[[nodiscard]] std::size_t fieldSize(std::string_view type)
{
    if (type == "int8" || type == "uint8" || type == "bool8")
    {
        return 1;
    }
    if (type == "int16" || type == "uint16")
    {
        return 2;
    }
    if (type == "int32" || type == "uint32" || type == "float32")
    {
        return 4;
    }
    if (type == "int64" || type == "uint64" || type == "float64")
    {
        return 8;
    }
    throw std::runtime_error{"unknown registry field type \"" + std::string{type} + "\""};
}

[[nodiscard]] bool isSignedIntegerField(std::string_view type)
{
    return type == "int8" || type == "int16" || type == "int32" || type == "int64";
}

[[nodiscard]] bool isUnsignedIntegerField(std::string_view type)
{
    return type == "uint8" || type == "uint16" || type == "uint32" || type == "uint64";
}

// Little-endian, no padding (spec/FORMAT.md, section 7.1).
void packField(std::vector<std::uint8_t>& out, const TypedValue& value, const VectorField& field)
{
    const std::string role = "field \"" + field.name + "\"";
    const std::size_t size = fieldSize(field.type);

    if (field.type == "bool8")
    {
        if (value.kind() != TypedValue::Kind::Bool)
        {
            throw std::runtime_error{role + " is not a bool value"};
        }
        out.push_back(value.boolValue() ? static_cast<std::uint8_t>(1)
                                        : static_cast<std::uint8_t>(0));
        return;
    }

    if (isSignedIntegerField(field.type))
    {
        if (value.kind() != TypedValue::Kind::Int)
        {
            throw std::runtime_error{role + " is not an integer value"};
        }
        appendLittleEndian(out, static_cast<std::uint64_t>(asSigned(value, role)), size);
        return;
    }

    if (isUnsignedIntegerField(field.type))
    {
        if (value.kind() != TypedValue::Kind::Int || value.integerIsNegative())
        {
            throw std::runtime_error{role + " is not an unsigned integer value"};
        }
        appendLittleEndian(out, value.integerMagnitude(), size);
        return;
    }

    if (field.type == "float32")
    {
        if (value.kind() != TypedValue::Kind::Float32)
        {
            throw std::runtime_error{role + " is not a float32 value"};
        }
        appendLittleEndian(out, value.float32Bits(), size);
        return;
    }

    if (field.type == "float64")
    {
        if (value.kind() != TypedValue::Kind::Float64)
        {
            throw std::runtime_error{role + " is not a float64 value"};
        }
        appendLittleEndian(out, value.float64Bits(), size);
        return;
    }

    throw std::runtime_error{role + " has an unknown type \"" + field.type + "\""};
}

[[nodiscard]] std::size_t recordSize(const VectorType& type)
{
    std::size_t size = 0;
    for (const VectorField& field : type.fields)
    {
        size += fieldSize(field.type);
    }
    return size;
}

void packRecord(std::vector<std::uint8_t>& out, const TypedValue& record, const VectorType& type)
{
    if (record.kind() != TypedValue::Kind::Struct)
    {
        throw std::runtime_error{"a record of type \"" + type.name + "\" is not a struct value"};
    }

    const auto& names = record.memberNames();
    const auto& values = record.elements();
    if (names.size() != type.fields.size() || values.size() != type.fields.size())
    {
        throw std::runtime_error{"a record of type \"" + type.name +
                                 "\" does not have the registry fields"};
    }

    for (std::size_t index = 0; index < type.fields.size(); ++index)
    {
        if (names[index] != type.fields[index].name)
        {
            throw std::runtime_error{"a record of type \"" + type.name + "\" is out of registry order"};
        }
        packField(out, values[index], type.fields[index]);
    }
}

[[nodiscard]] ElementType toElementType(std::string_view name)
{
    if (name == "bool")
    {
        return ElementType::Bool;
    }
    if (name == "int")
    {
        return ElementType::Int;
    }
    if (name == "float32")
    {
        return ElementType::Float32;
    }
    if (name == "float64")
    {
        return ElementType::Float64;
    }
    if (name == "string")
    {
        return ElementType::String;
    }
    if (name == "guid")
    {
        return ElementType::Guid;
    }
    throw std::runtime_error{"unknown typed-array element type \"" + std::string{name} + "\""};
}

// The element data of a typed array (spec/FORMAT.md, section 6). The writer still writes the
// tag, the element type, the count and the byte length.
[[nodiscard]] std::vector<std::uint8_t> buildTypedArrayData(ElementType elementType,
                                                            const TypedValue& value)
{
    const auto& elements = value.elements();
    const std::size_t count = elements.size();

    std::vector<std::uint8_t> data;
    switch (elementType)
    {
        case ElementType::Bool:
        {
            data.assign((count + 7) / 8, static_cast<std::uint8_t>(0));
            for (std::size_t index = 0; index < count; ++index)
            {
                if (elements[index].kind() != TypedValue::Kind::Bool)
                {
                    throw std::runtime_error{"a bool typed-array element is not a bool value"};
                }
                if (elements[index].boolValue())
                {
                    data[index >> 3] |= static_cast<std::uint8_t>(1u << (index & 7));
                }
            }
            return data;
        }
        case ElementType::Int:
        {
            data.reserve(count * 2);
            for (const TypedValue& element : elements)
            {
                if (element.kind() != TypedValue::Kind::Int)
                {
                    throw std::runtime_error{"an int typed-array element is not an integer value"};
                }
                appendVarint(data,
                             binjson2::detail::zigzag(asSigned(element, "int typed-array element")));
            }
            return data;
        }
        case ElementType::Float32:
        {
            data.reserve(count * 4);
            for (const TypedValue& element : elements)
            {
                if (element.kind() != TypedValue::Kind::Float32)
                {
                    throw std::runtime_error{"a float32 typed-array element is not a float32 value"};
                }
                appendLittleEndian(data, element.float32Bits(), 4);
            }
            return data;
        }
        case ElementType::Float64:
        {
            data.reserve(count * 8);
            for (const TypedValue& element : elements)
            {
                if (element.kind() != TypedValue::Kind::Float64)
                {
                    throw std::runtime_error{"a float64 typed-array element is not a float64 value"};
                }
                appendLittleEndian(data, element.float64Bits(), 8);
            }
            return data;
        }
        case ElementType::String:
        {
            for (const TypedValue& element : elements)
            {
                if (element.kind() != TypedValue::Kind::String)
                {
                    throw std::runtime_error{"a string typed-array element is not a string value"};
                }
                const std::string& text = element.text();
                appendVarint(data, text.size());
                for (const char raw : text)
                {
                    data.push_back(static_cast<std::uint8_t>(raw));
                }
            }
            return data;
        }
        case ElementType::Guid:
        {
            data.reserve(count * 16);
            for (const TypedValue& element : elements)
            {
                if (element.kind() != TypedValue::Kind::Guid || element.bytes().size() != 16)
                {
                    throw std::runtime_error{"a guid typed-array element is not a 16-byte guid"};
                }
                data.insert(data.end(), element.bytes().begin(), element.bytes().end());
            }
            return data;
        }
    }

    throw std::runtime_error{"unknown typed-array element type"};
}

void writeStruct(Writer& writer, const TypedValue& value, const VectorSet& set)
{
    const VectorType& type = requireType(set, value.typeId(), "struct");
    std::vector<std::uint8_t> record;
    record.reserve(recordSize(type));
    packRecord(record, value, type);
    writer.writeStructRaw(static_cast<UInt32>(value.typeId()),
                          Bytes{record.data(), record.size()});
}

void writeBlock(Writer& writer, const TypedValue& value, const VectorSet& set)
{
    const VectorType& type = requireType(set, value.typeId(), "block");
    const std::size_t size = recordSize(type);
    const auto& records = value.elements();

    std::vector<std::uint8_t> data;
    data.reserve(size * records.size());
    for (const TypedValue& record : records)
    {
        packRecord(data, record, type);
    }

    writer.writeBlockRaw(static_cast<UInt32>(value.typeId()), static_cast<UInt32>(size),
                         records.size(), Bytes{data.data(), data.size()});
}

} // namespace

void writeTypedValue(Writer& writer, const TypedValue& value, const VectorSet& set)
{
    switch (value.kind())
    {
        case TypedValue::Kind::Null:
            writer.writeNull();
            return;
        case TypedValue::Kind::Bool:
            writer.writeBool(value.boolValue());
            return;
        case TypedValue::Kind::Int:
            if (value.integerIsNegative())
            {
                writer.writeInt64(asSigned(value, "integer"));
            }
            else
            {
                writer.writeUInt64(value.integerMagnitude());
            }
            return;
        case TypedValue::Kind::Float32:
            writer.writeFloat32(std::bit_cast<binjson2::Float32>(value.float32Bits()));
            return;
        case TypedValue::Kind::Float64:
            writer.writeFloat64(std::bit_cast<binjson2::Float64>(value.float64Bits()));
            return;
        case TypedValue::Kind::String:
            writer.writeString(value.text());
            return;
        case TypedValue::Kind::Binary:
            writer.writeBinary(Bytes{value.bytes().data(), value.bytes().size()});
            return;
        case TypedValue::Kind::Array:
        {
            writer.beginArray(value.elements().size());
            for (const TypedValue& element : value.elements())
            {
                writeTypedValue(writer, element, set);
            }
            writer.endArray();
            return;
        }
        case TypedValue::Kind::Object:
        {
            writer.beginObject(value.memberNames().size());
            for (std::size_t index = 0; index < value.memberNames().size(); ++index)
            {
                writer.key(value.memberNames()[index]);
                writeTypedValue(writer, value.elements()[index], set);
            }
            writer.endObject();
            return;
        }
        case TypedValue::Kind::TypedArray:
        {
            const ElementType elementType = toElementType(value.text());
            const std::vector<std::uint8_t> data = buildTypedArrayData(elementType, value);
            writer.writeTypedArrayRaw(elementType, value.elements().size(),
                                      Bytes{data.data(), data.size()});
            return;
        }
        case TypedValue::Kind::Struct:
            writeStruct(writer, value, set);
            return;
        case TypedValue::Kind::Block:
            writeBlock(writer, value, set);
            return;
        case TypedValue::Kind::Extension:
            writer.writeExtensionRaw(static_cast<UInt32>(value.typeId()),
                                     Bytes{value.bytes().data(), value.bytes().size()});
            return;
        case TypedValue::Kind::Guid:
            writer.writeGuid(Bytes{value.bytes().data(), value.bytes().size()});
            return;
        case TypedValue::Kind::Timestamp:
            writer.writeTimestamp(asSigned(value, "timestamp"));
            return;
    }
}

} // namespace test_support

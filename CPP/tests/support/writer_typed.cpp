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
using binjson2::MutableBytes;
using binjson2::UInt32;
using binjson2::Writer;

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
                             binjson2::detail::zigzag(typedInt64(element, "int typed-array element")));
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
    const VectorType& type = requireVectorType(set, value.typeId(), "struct");
    const std::vector<std::uint8_t> record = packRecord(value, type);
    writer.writeStructRaw(static_cast<UInt32>(value.typeId()),
                          Bytes{record.data(), record.size()});
}

void writeBlock(Writer& writer, const TypedValue& value, const VectorSet& set)
{
    const VectorType& type = requireVectorType(set, value.typeId(), "block");
    const std::size_t size = recordSize(type);
    const auto& records = value.elements();

    std::vector<std::uint8_t> data;
    data.reserve(size * records.size());
    for (const TypedValue& record : records)
    {
        const std::vector<std::uint8_t> bytes = packRecord(record, type);
        data.insert(data.end(), bytes.begin(), bytes.end());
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
                writer.writeInt64(typedInt64(value, "integer"));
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
            writer.writeTimestamp(typedInt64(value, "timestamp"));
            return;
    }
}

} // namespace test_support

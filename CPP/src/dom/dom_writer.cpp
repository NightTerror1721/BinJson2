#include <binjson2/dom/dom_writer.hpp>

#include <binjson2/dom/array.hpp>
#include <binjson2/dom/block.hpp>
#include <binjson2/dom/extension.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_value.hpp>
#include <binjson2/dom/typed_array.hpp>
#include <binjson2/io/writer.hpp>

#include <internal/little_endian.hpp>
#include <internal/varint.hpp>

#include <array>
#include <bit>
#include <utility>

namespace binjson2 {

namespace {

void appendVarint(ByteVector& out, UInt64 value)
{
    const Size size = detail::varintSize(value);
    const Size start = out.size();
    out.resize(start + size);
    detail::writeVarint(MutableBytes{out.data() + start, size}, value);
}

void appendBytes(ByteVector& out, Bytes data)
{
    out.insert(out.end(), data.begin(), data.end());
}

// Writes the already-encoded element stream of a typed array, exactly like the C#
// BJWriter.WriteTypedArray. The Writer's raw entry point takes that stream by contract, so the
// packing lives here and not in a second copy of the format rules.
void writeTypedArray(Writer& writer, const TypedArray& array)
{
    const Size count = array.size();

    switch (array.elementType())
    {
        case ElementType::Bool:
        {
            const auto values = array.boolValues();
            BINJSON2_ASSERT(values.has_value());
            ByteVector packed((count + 7) / 8, 0);
            for (Size index = 0; index < count; ++index)
            {
                if ((*values)[index] != 0)
                {
                    packed[index >> 3] |= static_cast<Byte>(1u << (index & 7));
                }
            }
            writer.writeBoolArray(Bytes{packed.data(), packed.size()}, count);
            return;
        }
        case ElementType::Int:
        {
            const auto values = array.int64Values();
            BINJSON2_ASSERT(values.has_value());
            ByteVector data;
            data.reserve(count);
            for (const Int64 value : *values)
            {
                appendVarint(data, detail::zigzag(value));
            }
            writer.writeTypedArrayRaw(ElementType::Int, count, Bytes{data.data(), data.size()});
            return;
        }
        case ElementType::Float32:
        {
            const auto values = array.float32Values();
            BINJSON2_ASSERT(values.has_value());
            ByteVector data;
            data.reserve(count * 4);
            for (const Float32 value : *values)
            {
                detail::appendLittleEndian(data, std::bit_cast<UInt32>(value), 4);
            }
            writer.writeTypedArrayRaw(ElementType::Float32, count,
                                      Bytes{data.data(), data.size()});
            return;
        }
        case ElementType::Float64:
        {
            const auto values = array.float64Values();
            BINJSON2_ASSERT(values.has_value());
            ByteVector data;
            data.reserve(count * 8);
            for (const Float64 value : *values)
            {
                detail::appendLittleEndian(data, std::bit_cast<UInt64>(value), 8);
            }
            writer.writeTypedArrayRaw(ElementType::Float64, count,
                                      Bytes{data.data(), data.size()});
            return;
        }
        case ElementType::String:
        {
            const auto values = array.stringValues();
            BINJSON2_ASSERT(values.has_value());
            ByteVector data;
            for (const String& value : *values)
            {
                appendVarint(data, value.size());
                for (const char character : value)
                {
                    data.push_back(static_cast<Byte>(character));
                }
            }
            writer.writeTypedArrayRaw(ElementType::String, count, Bytes{data.data(), data.size()});
            return;
        }
        case ElementType::Guid:
        {
            const auto values = array.guidValues();
            BINJSON2_ASSERT(values.has_value());
            ByteVector data;
            data.reserve(count * Guid::ByteCount);
            for (const Guid& value : *values)
            {
                const auto bytes = value.bytes();
                appendBytes(data, Bytes{bytes.data(), bytes.size()});
            }
            writer.writeTypedArrayRaw(ElementType::Guid, count, Bytes{data.data(), data.size()});
            return;
        }
    }
}

} // namespace

void writeValue(Writer& writer, const Value& value)
{
    switch (value.kind())
    {
        case Value::Kind::Null:
            writer.writeNull();
            return;
        case Value::Kind::Bool:
            writer.writeBool(value.bits() != 0);
            return;
        case Value::Kind::Integer:
            if (value.numberKind() == NumberKind::UInt64)
            {
                writer.writeUInt64(value.bits());
            }
            else
            {
                writer.writeInt64(std::bit_cast<Int64>(value.bits()));
            }
            return;
        case Value::Kind::Float:
            if (value.numberKind() == NumberKind::Float32)
            {
                writer.writeFloat32(
                    std::bit_cast<Float32>(static_cast<UInt32>(value.bits())));
            }
            else
            {
                writer.writeFloat64(std::bit_cast<Float64>(value.bits()));
            }
            return;
        case Value::Kind::String:
        {
            const auto text = value.asString();
            BINJSON2_ASSERT(text.has_value());
            writer.writeString(*text);
            return;
        }
        case Value::Kind::Binary:
        {
            const auto data = value.asBinary();
            BINJSON2_ASSERT(data.has_value());
            writer.writeBinary(*data);
            return;
        }
        case Value::Kind::Guid:
        {
            const auto guid = value.asGuid();
            BINJSON2_ASSERT(guid.has_value());
            writer.writeGuid(guid->bytes());
            return;
        }
        case Value::Kind::Timestamp:
            writer.writeTimestamp(std::bit_cast<Int64>(value.bits()));
            return;
        case Value::Kind::Array:
        {
            const Array* array = *value.asArray();
            writer.beginArray(array->size());
            for (const Value& item : array->items())
            {
                writeValue(writer, item);
            }
            writer.endArray();
            return;
        }
        case Value::Kind::Object:
        {
            const Object* object = *value.asObject();
            writer.beginObject(object->size());
            for (const Object::Field& field : object->fields())
            {
                writer.key(field.key);
                writeValue(writer, field.value);
            }
            writer.endObject();
            return;
        }
        case Value::Kind::TypedArray:
            writeTypedArray(writer, **value.asTypedArray());
            return;
        case Value::Kind::Struct:
        {
            const StructValue* record = *value.asStruct();
            writer.writeStructRaw(record->typeId(), record->data());
            return;
        }
        case Value::Kind::Block:
        {
            const Block* block = *value.asBlock();
            writer.writeBlockRaw(block->typeId(), block->recordSize(), block->count(),
                                 block->data());
            return;
        }
        case Value::Kind::Extension:
        {
            const Extension* extension = *value.asExtension();
            writer.writeExtensionRaw(extension->typeId(), extension->payload());
            return;
        }
    }
}

ByteVector encodeValue(const Value& value, WriterOptions options)
{
    Writer writer{std::move(options)};
    writeValue(writer, value);
    return writer.takeBytes();
}

} // namespace binjson2

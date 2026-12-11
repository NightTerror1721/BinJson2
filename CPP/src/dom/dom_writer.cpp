#include <binjson2/dom/dom_writer.hpp>

#include <binjson2/dom/array.hpp>
#include <binjson2/dom/block.hpp>
#include <binjson2/dom/extension.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_value.hpp>
#include <binjson2/dom/typed_array.hpp>
#include <binjson2/io/writer.hpp>

#include <bit>
#include <utility>

namespace binjson2 {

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
            writer.writeTypedArray(**value.asTypedArray());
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

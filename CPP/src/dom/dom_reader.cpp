#include <binjson2/dom/dom_reader.hpp>

#include <binjson2/dom/array.hpp>
#include <binjson2/dom/block.hpp>
#include <binjson2/dom/extension.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_value.hpp>
#include <binjson2/dom/typed_array.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/types/registry.hpp>

#include <internal/little_endian.hpp>
#include <internal/tags.hpp>
#include <internal/varint.hpp>

#include <bit>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace binjson2 {

namespace {

[[nodiscard]] Result<Value> reservedTag(Reader& reader)
{
    // The reader owns the ReservedTag detail and offset; a null read on a reserved tag reports
    // exactly that error (ADR 0005: one implementation of every format check).
    const Status status = reader.readNull();
    BINJSON2_ASSERT(!status.has_value());
    return std::unexpected(status.error());
}

[[nodiscard]] Result<Value> readStringValue(Reader& reader, Byte tag)
{
    const auto text = reader.readStringView(tag);
    if (!text)
    {
        return std::unexpected(text.error());
    }
    return Value::string(*text);
}

[[nodiscard]] Result<Value> readArrayValue(Reader& reader)
{
    const auto count = reader.beginArray();
    if (!count)
    {
        return std::unexpected(count.error());
    }

    auto array = std::make_shared<Array>(*count);
    for (Size index = 0; index < *count; ++index)
    {
        auto item = readValue(reader);
        if (!item)
        {
            return std::unexpected(item.error());
        }
        array->add(std::move(*item));
    }

    if (const Status status = reader.endArray(); !status)
    {
        return std::unexpected(status.error());
    }
    return Value::array(std::move(array));
}

[[nodiscard]] Result<Value> readObjectValue(Reader& reader)
{
    const auto count = reader.beginObject();
    if (!count)
    {
        return std::unexpected(count.error());
    }

    auto object = std::make_shared<Object>(*count);
    for (Size index = 0; index < *count; ++index)
    {
        const auto key = reader.readKey();
        if (!key)
        {
            return std::unexpected(key.error());
        }
        auto value = readValue(reader);
        if (!value)
        {
            return std::unexpected(value.error());
        }
        // The reader rejects a duplicate key, so the append path is safe (section 4).
        object->append(*key, std::move(*value));
    }

    if (const Status status = reader.endObject(); !status)
    {
        return std::unexpected(status.error());
    }
    return Value::object(std::move(object));
}

// ---------------------------------------------------------------------------- typed arrays

[[nodiscard]] std::vector<UInt8> decodeBools(Bytes data, Size count)
{
    std::vector<UInt8> values(count);
    for (Size index = 0; index < count; ++index)
    {
        values[index] = static_cast<UInt8>((data[index >> 3] >> (index & 7)) & 1u);
    }
    return values;
}

[[nodiscard]] std::vector<Int64> decodeInts(Bytes data, Size count)
{
    std::vector<Int64> values;
    values.reserve(count);
    Size position = 0;
    for (Size index = 0; index < count; ++index)
    {
        UInt64 raw = 0;
        const auto status = detail::tryReadVarint(data, position, raw);
        BINJSON2_ASSERT(status == detail::VarintStatus::Ok);
        (void)status;
        values.push_back(detail::unZigzag(raw));
    }
    return values;
}

[[nodiscard]] std::vector<Float32> decodeFloat32s(Bytes data, Size count)
{
    std::vector<Float32> values;
    values.reserve(count);
    for (Size index = 0; index < count; ++index)
    {
        const auto bits = static_cast<UInt32>(detail::loadLittleEndianAt(data, index * 4, 4));
        values.push_back(std::bit_cast<Float32>(bits));
    }
    return values;
}

[[nodiscard]] std::vector<Float64> decodeFloat64s(Bytes data, Size count)
{
    std::vector<Float64> values;
    values.reserve(count);
    for (Size index = 0; index < count; ++index)
    {
        const UInt64 bits = detail::loadLittleEndianAt(data, index * 8, 8);
        values.push_back(std::bit_cast<Float64>(bits));
    }
    return values;
}

[[nodiscard]] std::vector<String> decodeStrings(Bytes data, Size count)
{
    std::vector<String> values;
    values.reserve(count);
    Size position = 0;
    for (Size index = 0; index < count; ++index)
    {
        UInt64 length = 0;
        const auto status = detail::tryReadVarint(data, position, length);
        BINJSON2_ASSERT(status == detail::VarintStatus::Ok);
        (void)status;
        BINJSON2_ASSERT(length <= data.size() - position);
        const auto* text = reinterpret_cast<const char*>(data.data() + position);
        values.emplace_back(text, static_cast<Size>(length));
        position += static_cast<Size>(length);
    }
    return values;
}

[[nodiscard]] std::vector<Guid> decodeGuids(Bytes data, Size count)
{
    std::vector<Guid> values;
    values.reserve(count);
    for (Size index = 0; index < count; ++index)
    {
        values.push_back(Guid::fromBytes(data.subspan(index * Guid::ByteCount, Guid::ByteCount)));
    }
    return values;
}

[[nodiscard]] Result<Value> readTypedArrayValue(Reader& reader)
{
    const auto view = reader.readTypedArray();
    if (!view)
    {
        return std::unexpected(view.error());
    }

    switch (view->elementType)
    {
        case ElementType::Bool:
            return Value::typedArray(std::make_shared<TypedArray>(
                TypedArray::fromBools(decodeBools(view->data, view->count))));
        case ElementType::Int:
            return Value::typedArray(std::make_shared<TypedArray>(
                TypedArray::fromInt64(decodeInts(view->data, view->count))));
        case ElementType::Float32:
            return Value::typedArray(std::make_shared<TypedArray>(
                TypedArray::fromFloat32(decodeFloat32s(view->data, view->count))));
        case ElementType::Float64:
            return Value::typedArray(std::make_shared<TypedArray>(
                TypedArray::fromFloat64(decodeFloat64s(view->data, view->count))));
        case ElementType::String:
            return Value::typedArray(std::make_shared<TypedArray>(
                TypedArray::fromStrings(decodeStrings(view->data, view->count))));
        case ElementType::Guid:
            return Value::typedArray(std::make_shared<TypedArray>(
                TypedArray::fromGuids(decodeGuids(view->data, view->count))));
    }
    return std::unexpected(Error{ErrorCode::BadElementType, "Unknown typed-array element type."});
}

// ---------------------------------------------------------------------------- registered types

[[nodiscard]] const RegisteredType* registeredType(const Reader& reader, UInt32 typeId,
                                                   bool extension)
{
    const TypeRegistry* registry = reader.types();
    if (registry == nullptr)
    {
        return nullptr;
    }
    return extension ? registry->findExtension(typeId) : registry->findStruct(typeId);
}

[[nodiscard]] Result<Value> readStructValue(Reader& reader)
{
    const auto view = reader.readStruct();
    if (!view)
    {
        return std::unexpected(view.error());
    }
    auto value = std::make_shared<StructValue>(
        StructValue::fromRaw(view->typeId, view->record, registeredType(reader, view->typeId,
                                                                        false)));
    return Value::structValue(std::move(value));
}

[[nodiscard]] Result<Value> readBlockValue(Reader& reader)
{
    const auto view = reader.readBlock();
    if (!view)
    {
        return std::unexpected(view.error());
    }
    auto value = std::make_shared<Block>(Block::fromRaw(
        view->typeId, view->recordSize, view->count, view->data,
        registeredType(reader, view->typeId, false)));
    return Value::block(std::move(value));
}

[[nodiscard]] Result<Value> readExtensionValue(Reader& reader)
{
    const auto view = reader.readExtension();
    if (!view)
    {
        return std::unexpected(view.error());
    }
    auto value = std::make_shared<Extension>(Extension::fromRaw(
        view->typeId, view->payload, registeredType(reader, view->typeId, true)));
    return Value::extension(std::move(value));
}

} // namespace

// ---------------------------------------------------------------------------- readValue

Result<Value> readValue(Reader& reader)
{
    const auto peeked = reader.peekTag();
    if (!peeked)
    {
        return std::unexpected(peeked.error());
    }
    const Byte tag = *peeked;

    if (tag >= TagFixIntFirst)
    {
        if (tag <= TagFixIntLast || tag >= TagFixNegFirst)
        {
            const auto value = reader.readInt64();
            if (!value)
            {
                return std::unexpected(value.error());
            }
            return Value::int64(*value);
        }
        if (tag <= TagFixStrLast)
        {
            return readStringValue(reader, tag);
        }
        if (tag <= TagFixArrayLast)
        {
            return readArrayValue(reader);
        }
        if (tag <= TagFixObjectLast)
        {
            return readObjectValue(reader);
        }
        return reservedTag(reader);
    }

    switch (tag)
    {
        case TagNull:
        {
            const Status status = reader.readNull();
            if (!status)
            {
                return std::unexpected(status.error());
            }
            return Value::nullValue();
        }
        case TagFalse:
        case TagTrue:
        {
            const auto value = reader.readBool();
            if (!value)
            {
                return std::unexpected(value.error());
            }
            return Value::boolean(*value);
        }
        case TagInt:
        {
            const auto value = reader.readInt64();
            if (!value)
            {
                return std::unexpected(value.error());
            }
            return Value::int64(*value);
        }
        case TagUIntBig:
        {
            const auto value = reader.readUInt64();
            if (!value)
            {
                return std::unexpected(value.error());
            }
            return Value::uint64(*value);
        }
        case TagFloat32:
        case TagFloat32Integral:
        {
            const auto bits = reader.readFloat32Bits();
            if (!bits)
            {
                return std::unexpected(bits.error());
            }
            return Value::float32Bits(*bits);
        }
        case TagFloat64:
        {
            const auto bits = reader.readFloat64Bits();
            if (!bits)
            {
                return std::unexpected(bits.error());
            }
            return Value::float64Bits(*bits);
        }
        case TagString:
        case TagStringRef:
        case TagStringDef:
            return readStringValue(reader, tag);
        case TagBinary:
        {
            const auto bytes = reader.readBinaryView();
            if (!bytes)
            {
                return std::unexpected(bytes.error());
            }
            return Value::binary(*bytes);
        }
        case TagArray:
            return readArrayValue(reader);
        case TagObject:
            return readObjectValue(reader);
        case TagTypedArray:
            return readTypedArrayValue(reader);
        case TagBlock:
            return readBlockValue(reader);
        case TagStruct:
            return readStructValue(reader);
        case TagExtension:
            return readExtensionValue(reader);
        case TagGuid:
        {
            const auto bytes = reader.readGuid();
            if (!bytes)
            {
                return std::unexpected(bytes.error());
            }
            return Value::guid(Guid{*bytes});
        }
        case TagTimestamp:
        {
            const auto milliseconds = reader.readTimestamp();
            if (!milliseconds)
            {
                return std::unexpected(milliseconds.error());
            }
            return Value::timestamp(*milliseconds);
        }
        default:
            return reservedTag(reader);
    }
}

Result<Value> decodeValue(Bytes data, ReadLimits limits, const TypeRegistry* types)
{
    Reader reader{data, limits, 0, types};
    auto value = readValue(reader);
    if (!value)
    {
        return std::unexpected(value.error());
    }
    if (const Status status = reader.finish(); !status)
    {
        return std::unexpected(status.error());
    }
    return std::move(*value);
}

} // namespace binjson2

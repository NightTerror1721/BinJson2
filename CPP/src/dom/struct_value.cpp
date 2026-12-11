#include <binjson2/dom/struct_value.hpp>

#include <binjson2/dom/object.hpp>
#include <binjson2/types/registry.hpp>

#include <algorithm>

namespace binjson2 {

namespace {

[[nodiscard]] Value fieldValue(const FieldValue& field)
{
    switch (field.kind())
    {
        case FieldValue::Kind::Bool:
            return Value::boolean(field.asBool());
        case FieldValue::Kind::Int64:
        {
            Int64 value = 0;
            (void)field.tryGetInt64(value);
            return Value::int64(value);
        }
        case FieldValue::Kind::UInt64:
        {
            UInt64 value = 0;
            (void)field.tryGetUInt64(value);
            return Value::uint64(value);
        }
        case FieldValue::Kind::Float32:
        {
            UInt32 bits = 0;
            (void)field.tryGetFloat32Bits(bits);
            return Value::float32Bits(bits);
        }
        case FieldValue::Kind::Float64:
        {
            UInt64 bits = 0;
            (void)field.tryGetFloat64Bits(bits);
            return Value::float64Bits(bits);
        }
    }
    return Value{};
}

[[nodiscard]] UInt64 hashBytes(UInt32 typeId, Bytes data) noexcept
{
    UInt64 hash = static_cast<UInt64>(typeId) * 397 ^ data.size();
    for (const Byte byte : data)
    {
        hash = hash * 31 + byte;
    }
    return hash;
}

[[nodiscard]] Error unknownType(UInt32 typeId)
{
    return Error{ErrorCode::UnknownType,
                 "Struct " + std::to_string(typeId) +
                     " was read without its type registered."};
}

} // namespace

StructValue::StructValue(UInt32 typeId, ByteVector data, const RegisteredType* type) noexcept
    : _typeId{typeId}, _data{std::move(data)}, _type{type}
{
}

StructValue StructValue::fromRaw(UInt32 typeId, Bytes record, const RegisteredType* type)
{
    BINJSON2_ASSERT(typeId != 0 && typeId <= TypeRegistry::MaxId);
    if (type != nullptr)
    {
        BINJSON2_ASSERT(type->kind() == RegisteredKind::Struct);
        BINJSON2_ASSERT(type->id() == typeId);
        BINJSON2_ASSERT(type->size() == record.size());
    }

    ByteVector data;
    if (!record.empty())
    {
        data.assign(record.begin(), record.end());
    }
    return StructValue{typeId, std::move(data), type};
}

Result<Value> StructValue::field(StringView name) const
{
    if (_type == nullptr)
    {
        return std::unexpected(unknownType(_typeId));
    }
    const Size index = _type->layout().indexOf(name);
    BINJSON2_ASSERT(index != StructLayout::Npos);
    return fieldValue(_type->layout().getField(data(), index));
}

Result<Object> StructValue::toObject() const
{
    if (_type == nullptr)
    {
        return std::unexpected(unknownType(_typeId));
    }

    const StructLayout& layout = _type->layout();
    Object object{layout.fieldCount()};
    for (Size index = 0; index < layout.fieldCount(); ++index)
    {
        object.append(layout.field(index).name, fieldValue(layout.getField(data(), index)));
    }
    return object;
}

bool StructValue::equals(const StructValue& other) const noexcept
{
    return this == &other ||
           (other._typeId == _typeId && other._data.size() == _data.size() &&
            std::equal(_data.begin(), _data.end(), other._data.begin()));
}

UInt64 StructValue::hash() const noexcept
{
    return hashBytes(_typeId, data());
}

} // namespace binjson2

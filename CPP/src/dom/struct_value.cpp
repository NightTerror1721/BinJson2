#include <binjson2/dom/struct_value.hpp>

#include <binjson2/dom/object.hpp>
#include <binjson2/types/registry.hpp>

#include <dom/struct_fields.hpp>

#include <algorithm>

namespace binjson2 {

namespace detail {

Value fieldToValue(const FieldValue& field)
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

Object recordToObject(const StructLayout& layout, Bytes record)
{
    Object object{layout.fieldCount()};
    for (Size index = 0; index < layout.fieldCount(); ++index)
    {
        object.append(layout.field(index).name, fieldToValue(layout.getField(record, index)));
    }
    return object;
}

} // namespace detail

namespace {

[[nodiscard]] UInt64 hashBytes(UInt32 typeId, Bytes data) noexcept
{
    UInt64 hash = static_cast<UInt64>(typeId) * 397 ^ data.size();
    for (const Byte byte : data)
    {
        hash = hash * 31 + byte;
    }
    return hash;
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
        return std::unexpected(unknownTypeError());
    }
    const Size index = _type->layout().indexOf(name);
    BINJSON2_ASSERT(index != StructLayout::Npos);
    return detail::fieldToValue(_type->layout().getField(data(), index));
}

Result<Object> StructValue::toObject() const
{
    if (_type == nullptr)
    {
        return std::unexpected(unknownTypeError());
    }
    return detail::recordToObject(_type->layout(), data());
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

// ---------------------------------------------------------------------------- typed errors

Error StructValue::unknownTypeError() const
{
    return Error{ErrorCode::UnknownType,
                 "Struct " + std::to_string(_typeId) +
                     " was read without its type registered; use as<T>(registry)."};
}

Error StructValue::typeMismatchError() const
{
    return Error{ErrorCode::CustomTypeMismatch,
                 "Struct " + std::to_string(_typeId) + " is " + _type->toString() +
                     ", not the requested C++ type."};
}

Error StructValue::registryMismatchError(const RegisteredType& type) const
{
    return Error{ErrorCode::CustomTypeMismatch,
                 "Struct " + std::to_string(_typeId) + " is not " + type.toString() + "."};
}

Error StructValue::recordSizeMismatchError(const RegisteredType& type) const
{
    return Error{ErrorCode::StructSizeMismatch,
                 "Struct " + std::to_string(_typeId) + " has " + std::to_string(_data.size()) +
                     " bytes, " + type.toString() + " " + std::to_string(type.size()) + "."};
}

} // namespace binjson2

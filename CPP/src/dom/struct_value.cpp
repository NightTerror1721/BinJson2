#include <binjson2/dom/struct_value.hpp>

#include <binjson2/dom/array.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_conversion.hpp>
#include <binjson2/types/registry.hpp>

#include <dom/struct_fields.hpp>

#include <algorithm>
#include <bit>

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

// The C# BJType spelling of a kind, used in the field error details.
[[nodiscard]] constexpr StringView valueKindName(Value::Kind kind) noexcept
{
    switch (kind)
    {
        case Value::Kind::Null: return "Null";
        case Value::Kind::Bool: return "Bool";
        case Value::Kind::Integer: return "Integer";
        case Value::Kind::Float: return "Float";
        case Value::Kind::String: return "String";
        case Value::Kind::Binary: return "Binary";
        case Value::Kind::Array: return "Array";
        case Value::Kind::Object: return "Object";
        case Value::Kind::TypedArray: return "TypedArray";
        case Value::Kind::Struct: return "Struct";
        case Value::Kind::Block: return "Block";
        case Value::Kind::Extension: return "Extension";
        case Value::Kind::Guid: return "Guid";
        case Value::Kind::Timestamp: return "Timestamp";
    }
    return {};
}

[[nodiscard]] const Value* findField(const Object& object, StringView key) noexcept
{
    const Size index = object.indexOf(key);
    return index == Object::Npos ? nullptr : &object.valueAt(index);
}

// One DOM field value as the type-erased FieldValue StructLayout::setField consumes. A value
// that is not a bool/integer/float is the TypeMismatch the C# SetField reports.
[[nodiscard]] Status setRecordField(const StructLayout& layout, MutableBytes record, Size index,
                                    const Value& value)
{
    FieldValue field;
    switch (value.kind())
    {
        case Value::Kind::Bool:
            field = FieldValue::boolean(value.bits() != 0);
            break;
        case Value::Kind::Integer:
            field = value.numberKind() == NumberKind::UInt64
                        ? FieldValue::uint64(value.bits())
                        : FieldValue::int64(std::bit_cast<Int64>(value.bits()));
            break;
        case Value::Kind::Float:
            field = value.numberKind() == NumberKind::Float32
                        ? FieldValue::float32Bits(static_cast<UInt32>(value.bits()))
                        : FieldValue::float64Bits(value.bits());
            break;
        default:
        {
            const Field& current = layout.field(index);
            return std::unexpected(Error{
                ErrorCode::TypeMismatch,
                "Field \"" + current.name + "\" (" + String{fieldTypeName(current.type)} +
                    ") cannot hold a " + String{valueKindName(value.kind())} + "."});
        }
    }
    return layout.setField(record, index, field);
}

} // namespace

Status fillRecord(const StructLayout& layout, const Value& value, MutableBytes record)
{
    BINJSON2_ASSERT(record.size() >= layout.size());

    Object* object = nullptr;
    if (value.tryGetObject(object))
    {
        if (object->size() != layout.fieldCount())
        {
            return std::unexpected(Error{ErrorCode::CustomTypeMismatch,
                                         "The object has " + std::to_string(object->size()) +
                                             " fields, the struct " +
                                             std::to_string(layout.fieldCount()) + "."});
        }
        for (Size index = 0; index < layout.fieldCount(); ++index)
        {
            const Value* field = findField(*object, layout.field(index).name);
            if (field == nullptr)
            {
                return std::unexpected(Error{ErrorCode::CustomTypeMismatch,
                                             "The object has no field \"" +
                                                 layout.field(index).name + "\"."});
            }
            if (const Status status = setRecordField(layout, record, index, *field); !status)
            {
                return status;
            }
        }
        return {};
    }

    Array* array = nullptr;
    if (value.tryGetArray(array))
    {
        if (array->size() != layout.fieldCount())
        {
            return std::unexpected(Error{ErrorCode::CustomTypeMismatch,
                                         "The array has " + std::to_string(array->size()) +
                                             " elements, the struct " +
                                             std::to_string(layout.fieldCount()) + " fields."});
        }
        for (Size index = 0; index < layout.fieldCount(); ++index)
        {
            if (const Status status = setRecordField(layout, record, index, array->at(index));
                !status)
            {
                return status;
            }
        }
        return {};
    }

    return std::unexpected(Error{ErrorCode::CustomTypeMismatch,
                                 "A struct is read from an object with its fields or an array of "
                                 "numbers, not a " +
                                     String{valueKindName(value.kind())} + "."});
}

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

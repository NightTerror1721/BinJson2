#include <binjson2/types/struct_layout.hpp>

#include <bit>
#include <limits>
#include <string>
#include <utility>

namespace binjson2 {

namespace {

// Little-endian load/store of 1, 2, 4 or 8 bytes, independent of host endianness.
[[nodiscard]] UInt64 loadLittleEndian(Bytes data) noexcept
{
    UInt64 bits = 0;
    for (Size index = 0; index < data.size(); ++index)
    {
        bits |= static_cast<UInt64>(data[index]) << (8 * index);
    }
    return bits;
}

void storeLittleEndian(MutableBytes data, UInt64 bits) noexcept
{
    for (Size index = 0; index < data.size(); ++index)
    {
        data[index] = static_cast<Byte>(bits >> (8 * index));
    }
}

[[nodiscard]] constexpr StringView valueKindName(FieldValue::Kind kind) noexcept
{
    switch (kind)
    {
        case FieldValue::Kind::Bool: return "bool";
        case FieldValue::Kind::Int64: return "int64";
        case FieldValue::Kind::UInt64: return "uint64";
        case FieldValue::Kind::Float32: return "float32";
        case FieldValue::Kind::Float64: return "float64";
    }
    return {};
}

// Text of a value for an error detail (the C# SetField message includes the value).
[[nodiscard]] String describeValue(const FieldValue& value)
{
    switch (value.kind())
    {
        case FieldValue::Kind::Bool: return value.asBool() ? "true" : "false";
        case FieldValue::Kind::Int64:
        {
            Int64 integer = 0;
            return value.tryGetInt64(integer) ? std::to_string(integer) : String{};
        }
        case FieldValue::Kind::UInt64:
        {
            UInt64 integer = 0;
            return value.tryGetUInt64(integer) ? std::to_string(integer) : String{};
        }
        case FieldValue::Kind::Float32:
        {
            Float32 number = 0;
            return value.tryGetFloat32(number) ? std::to_string(number) : String{};
        }
        case FieldValue::Kind::Float64:
        {
            Float64 number = 0;
            return value.tryGetFloat64(number) ? std::to_string(number) : String{};
        }
    }
    return {};
}

[[nodiscard]] Error mismatch(const Field& field, const FieldValue& value)
{
    return Error{ErrorCode::TypeMismatch,
                 "Field \"" + field.name + "\" (" + String{fieldTypeName(field.type)} +
                     ") cannot hold a " + String{valueKindName(value.kind())} + "."};
}

[[nodiscard]] Error outOfRange(const Field& field, const FieldValue& value)
{
    return Error{ErrorCode::NumberOutOfRange,
                 "Field \"" + field.name + "\" (" + String{fieldTypeName(field.type)} +
                     ") cannot hold " + describeValue(value) + "."};
}

// The C# Integer() helper: an integer in [min, max] as an Int64.
[[nodiscard]] Status integerValue(const Field& field, const FieldValue& value, Int64 min,
                                  Int64 max, Int64& out)
{
    if (!value.isInteger())
    {
        return std::unexpected(mismatch(field, value));
    }
    if (!value.tryGetInt64(out) || out < min || out > max)
    {
        return std::unexpected(outOfRange(field, value));
    }
    return {};
}

} // namespace

// ---------------------------------------------------------------------------- FieldValue

FieldValue FieldValue::boolean(bool value) noexcept
{
    return FieldValue{value ? UInt64{1} : UInt64{0}, Kind::Bool};
}

FieldValue FieldValue::int64(Int64 value) noexcept
{
    return FieldValue{std::bit_cast<UInt64>(value), Kind::Int64};
}

FieldValue FieldValue::uint64(UInt64 value) noexcept
{
    if (value <= static_cast<UInt64>(std::numeric_limits<Int64>::max()))
    {
        return FieldValue{value, Kind::Int64};
    }
    return FieldValue{value, Kind::UInt64};
}

FieldValue FieldValue::float32(Float32 value) noexcept
{
    return FieldValue{std::bit_cast<UInt32>(value), Kind::Float32};
}

FieldValue FieldValue::float32Bits(UInt32 bits) noexcept
{
    return FieldValue{bits, Kind::Float32};
}

FieldValue FieldValue::float64(Float64 value) noexcept
{
    return FieldValue{std::bit_cast<UInt64>(value), Kind::Float64};
}

FieldValue FieldValue::float64Bits(UInt64 bits) noexcept
{
    return FieldValue{bits, Kind::Float64};
}

bool FieldValue::asBool() const noexcept
{
    BINJSON2_ASSERT(isBool());
    return _bits != 0;
}

bool FieldValue::tryGetInt64(Int64& value) const noexcept
{
    if (_kind != Kind::Int64)
    {
        return false;
    }
    value = std::bit_cast<Int64>(_bits);
    return true;
}

bool FieldValue::tryGetUInt64(UInt64& value) const noexcept
{
    if (_kind == Kind::UInt64)
    {
        value = _bits;
        return true;
    }
    if (_kind == Kind::Int64 && std::bit_cast<Int64>(_bits) >= 0)
    {
        value = _bits;
        return true;
    }
    return false;
}

bool FieldValue::tryGetFloat32(Float32& value) const noexcept
{
    switch (_kind)
    {
        case Kind::Int64: value = static_cast<Float32>(std::bit_cast<Int64>(_bits)); return true;
        case Kind::UInt64: value = static_cast<Float32>(_bits); return true;
        case Kind::Float32: value = std::bit_cast<Float32>(static_cast<UInt32>(_bits)); return true;
        case Kind::Float64:
            value = static_cast<Float32>(std::bit_cast<Float64>(_bits));
            return true;
        case Kind::Bool: return false;
    }
    return false;
}

bool FieldValue::tryGetFloat64(Float64& value) const noexcept
{
    switch (_kind)
    {
        case Kind::Int64: value = static_cast<Float64>(std::bit_cast<Int64>(_bits)); return true;
        case Kind::UInt64: value = static_cast<Float64>(_bits); return true;
        case Kind::Float32:
            value = static_cast<Float64>(std::bit_cast<Float32>(static_cast<UInt32>(_bits)));
            return true;
        case Kind::Float64: value = std::bit_cast<Float64>(_bits); return true;
        case Kind::Bool: return false;
    }
    return false;
}

bool FieldValue::tryGetFloat32Bits(UInt32& bits) const noexcept
{
    if (_kind != Kind::Float32)
    {
        return false;
    }
    bits = static_cast<UInt32>(_bits);
    return true;
}

bool FieldValue::tryGetFloat64Bits(UInt64& bits) const noexcept
{
    if (_kind != Kind::Float64)
    {
        return false;
    }
    bits = _bits;
    return true;
}

// ---------------------------------------------------------------------------- StructLayout

bool StructLayout::isValidFieldName(StringView name) noexcept
{
    if (name.empty() || name.size() > MaxFieldNameLength)
    {
        return false;
    }
    if (name[0] >= '0' && name[0] <= '9')
    {
        return false;
    }
    for (const char character : name)
    {
        const auto value = static_cast<UInt8>(character);
        if (!((value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
              (value >= '0' && value <= '9') || value == '_'))
        {
            return false;
        }
    }
    return true;
}

bool StructLayout::isValid(std::span<const FieldSpec> fields) noexcept
{
    if (fields.empty() || fields.size() > MaxFields)
    {
        return false;
    }
    for (Size index = 0; index < fields.size(); ++index)
    {
        const FieldSpec& field = fields[index];
        if (!isValidFieldName(field.name) || !isValidFieldType(field.type))
        {
            return false;
        }
        for (Size previous = 0; previous < index; ++previous)
        {
            if (fields[previous].name == field.name)
            {
                return false;
            }
        }
    }
    return true;
}

StructLayout StructLayout::create(std::span<const FieldSpec> fields)
{
    BINJSON2_ASSERT(isValid(fields));

    StructLayout layout;
    layout._fields.reserve(fields.size());
    Size offset = 0;
    for (const FieldSpec& spec : fields)
    {
        layout._fields.push_back(Field{String{spec.name}, spec.type, offset});
        offset += fieldTypeSize(spec.type);
    }
    layout._size = offset;
    return layout;
}

StructLayout StructLayout::create(std::initializer_list<FieldSpec> fields)
{
    return create(std::span<const FieldSpec>{fields.begin(), fields.size()});
}

const Field& StructLayout::field(Size index) const noexcept
{
    BINJSON2_ASSERT(index < _fields.size());
    return _fields[index];
}

Size StructLayout::indexOf(StringView name) const noexcept
{
    for (Size index = 0; index < _fields.size(); ++index)
    {
        if (StringView{_fields[index].name} == name)
        {
            return index;
        }
    }
    return Npos;
}

FieldValue StructLayout::getField(Bytes record, Size index) const
{
    BINJSON2_ASSERT(record.size() >= _size);
    const Field& current = field(index);
    const Bytes bytes = record.subspan(current.offset, current.size());
    const UInt64 bits = loadLittleEndian(bytes);

    switch (current.type)
    {
        case FieldType::Int8:
            return FieldValue::int64(static_cast<Int64>(static_cast<Int8>(bytes[0])));
        case FieldType::UInt8:
            return FieldValue::int64(static_cast<Int64>(bytes[0]));
        case FieldType::Bool8:
            return FieldValue::boolean(bytes[0] != 0);
        case FieldType::Int16:
            return FieldValue::int64(static_cast<Int64>(static_cast<Int16>(
                static_cast<UInt16>(bits))));
        case FieldType::UInt16:
            return FieldValue::int64(static_cast<Int64>(bits));
        case FieldType::Int32:
            return FieldValue::int64(static_cast<Int64>(static_cast<Int32>(
                static_cast<UInt32>(bits))));
        case FieldType::UInt32:
            return FieldValue::int64(static_cast<Int64>(bits));
        case FieldType::Int64:
            return FieldValue::int64(std::bit_cast<Int64>(bits));
        case FieldType::UInt64:
            return FieldValue::uint64(bits);
        case FieldType::Float32:
            return FieldValue::float32Bits(static_cast<UInt32>(bits));
        case FieldType::Float64:
            return FieldValue::float64Bits(bits);
    }

    // Unreachable: a layout validates its field types when it is created.
    BINJSON2_ASSERT(false);
    return FieldValue{};
}

Status StructLayout::setField(MutableBytes record, Size index, const FieldValue& value) const
{
    BINJSON2_ASSERT(record.size() >= _size);
    const Field& current = field(index);
    const MutableBytes bytes = record.subspan(current.offset, current.size());

    switch (current.type)
    {
        case FieldType::Int8:
        {
            Int64 converted = 0;
            if (const Status status = integerValue(current, value, std::numeric_limits<Int8>::min(),
                                                   std::numeric_limits<Int8>::max(), converted);
                !status)
            {
                return status;
            }
            bytes[0] = static_cast<Byte>(static_cast<Int8>(converted));
            return {};
        }
        case FieldType::UInt8:
        {
            Int64 converted = 0;
            if (const Status status = integerValue(current, value, 0,
                                                   std::numeric_limits<UInt8>::max(), converted);
                !status)
            {
                return status;
            }
            bytes[0] = static_cast<Byte>(converted);
            return {};
        }
        case FieldType::Bool8:
            if (!value.isBool())
            {
                return std::unexpected(mismatch(current, value));
            }
            bytes[0] = value.asBool() ? Byte{1} : Byte{0};
            return {};
        case FieldType::Int16:
        {
            Int64 converted = 0;
            if (const Status status = integerValue(current, value, std::numeric_limits<Int16>::min(),
                                                   std::numeric_limits<Int16>::max(), converted);
                !status)
            {
                return status;
            }
            storeLittleEndian(bytes,
                              static_cast<UInt16>(static_cast<Int16>(converted)));
            return {};
        }
        case FieldType::UInt16:
        {
            Int64 converted = 0;
            if (const Status status = integerValue(current, value, 0,
                                                   std::numeric_limits<UInt16>::max(), converted);
                !status)
            {
                return status;
            }
            storeLittleEndian(bytes, static_cast<UInt16>(converted));
            return {};
        }
        case FieldType::Int32:
        {
            Int64 converted = 0;
            if (const Status status = integerValue(current, value, std::numeric_limits<Int32>::min(),
                                                   std::numeric_limits<Int32>::max(), converted);
                !status)
            {
                return status;
            }
            storeLittleEndian(bytes,
                              static_cast<UInt32>(static_cast<Int32>(converted)));
            return {};
        }
        case FieldType::UInt32:
        {
            Int64 converted = 0;
            if (const Status status = integerValue(current, value, 0,
                                                   std::numeric_limits<UInt32>::max(), converted);
                !status)
            {
                return status;
            }
            storeLittleEndian(bytes, static_cast<UInt32>(converted));
            return {};
        }
        case FieldType::Int64:
        {
            Int64 converted = 0;
            if (const Status status = integerValue(current, value, std::numeric_limits<Int64>::min(),
                                                   std::numeric_limits<Int64>::max(), converted);
                !status)
            {
                return status;
            }
            storeLittleEndian(bytes, std::bit_cast<UInt64>(converted));
            return {};
        }
        case FieldType::UInt64:
        {
            if (!value.isInteger())
            {
                return std::unexpected(mismatch(current, value));
            }
            UInt64 converted = 0;
            if (!value.tryGetUInt64(converted))
            {
                return std::unexpected(outOfRange(current, value));
            }
            storeLittleEndian(bytes, converted);
            return {};
        }
        case FieldType::Float32:
        {
            Float32 converted = 0;
            if (!value.tryGetFloat32(converted))
            {
                return std::unexpected(mismatch(current, value));
            }
            storeLittleEndian(bytes, std::bit_cast<UInt32>(converted));
            return {};
        }
        case FieldType::Float64:
        {
            Float64 converted = 0;
            if (!value.tryGetFloat64(converted))
            {
                return std::unexpected(mismatch(current, value));
            }
            storeLittleEndian(bytes, std::bit_cast<UInt64>(converted));
            return {};
        }
    }

    // Unreachable: a layout validates its field types when it is created.
    BINJSON2_ASSERT(false);
    return {};
}

} // namespace binjson2

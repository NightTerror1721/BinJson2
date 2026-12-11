#include <binjson2/dom/typed_array.hpp>

#include <binjson2/dom/array.hpp>
#include <binjson2/dom/value.hpp>

#include <algorithm>
#include <bit>
#include <limits>
#include <utility>

namespace binjson2 {

namespace {

constexpr Size HashElements = 16;

[[nodiscard]] Error elementTypeMismatch(ElementType actual, ElementType expected)
{
    return Error{ErrorCode::TypeMismatch,
                 "The typed array holds " + String{elementTypeName(actual)} + ", not " +
                     String{elementTypeName(expected)} + "."};
}

[[nodiscard]] UInt64 hashText(StringView text) noexcept
{
    UInt64 hash = text.size();
    for (const char character : text)
    {
        hash = hash * 31 + static_cast<UInt64>(static_cast<Byte>(character));
    }
    return hash;
}

} // namespace

TypedArray::TypedArray(ElementType elementType, Storage data) noexcept
    : _elementType{elementType}, _data{std::move(data)}
{
}

// ---------------------------------------------------------------------------- construction

TypedArray TypedArray::fromBools(std::span<const bool> values)
{
    BoolStorage data;
    if (!values.empty())
    {
        data.reserve(values.size());
        for (const bool value : values)
        {
            data.push_back(value ? UInt8{1} : UInt8{0});
        }
    }
    return TypedArray{ElementType::Bool, std::move(data)};
}

TypedArray TypedArray::fromInt32(std::span<const Int32> values)
{
    IntStorage data;
    if (!values.empty())
    {
        data.reserve(values.size());
        for (const Int32 value : values)
        {
            data.push_back(static_cast<Int64>(value));
        }
    }
    return TypedArray{ElementType::Int, std::move(data)};
}

TypedArray TypedArray::fromInt64(std::span<const Int64> values)
{
    IntStorage data;
    if (!values.empty())
    {
        data.assign(values.begin(), values.end());
    }
    return TypedArray{ElementType::Int, std::move(data)};
}

TypedArray TypedArray::fromFloat32(std::span<const Float32> values)
{
    Float32Storage data;
    if (!values.empty())
    {
        data.assign(values.begin(), values.end());
    }
    return TypedArray{ElementType::Float32, std::move(data)};
}

TypedArray TypedArray::fromFloat64(std::span<const Float64> values)
{
    Float64Storage data;
    if (!values.empty())
    {
        data.assign(values.begin(), values.end());
    }
    return TypedArray{ElementType::Float64, std::move(data)};
}

TypedArray TypedArray::fromStrings(std::span<const StringView> values)
{
    StringStorage data;
    if (!values.empty())
    {
        data.reserve(values.size());
        for (const StringView value : values)
        {
            data.emplace_back(value);
        }
    }
    return TypedArray{ElementType::String, std::move(data)};
}

TypedArray TypedArray::fromGuids(std::span<const Guid> values)
{
    GuidStorage data;
    if (!values.empty())
    {
        data.assign(values.begin(), values.end());
    }
    return TypedArray{ElementType::Guid, std::move(data)};
}

TypedArray TypedArray::fromBools(std::vector<UInt8> values)
{
    for ([[maybe_unused]] const UInt8 value : values)
    {
        BINJSON2_ASSERT(value <= 1);
    }
    return TypedArray{ElementType::Bool, std::move(values)};
}

TypedArray TypedArray::fromInt64(std::vector<Int64> values)
{
    return TypedArray{ElementType::Int, std::move(values)};
}

TypedArray TypedArray::fromFloat32(std::vector<Float32> values)
{
    return TypedArray{ElementType::Float32, std::move(values)};
}

TypedArray TypedArray::fromFloat64(std::vector<Float64> values)
{
    return TypedArray{ElementType::Float64, std::move(values)};
}

TypedArray TypedArray::fromStrings(std::vector<String> values)
{
    return TypedArray{ElementType::String, std::move(values)};
}

TypedArray TypedArray::fromGuids(std::vector<Guid> values)
{
    return TypedArray{ElementType::Guid, std::move(values)};
}

// ---------------------------------------------------------------------------- access

Size TypedArray::size() const noexcept
{
    return std::visit([](const auto& values) { return values.size(); }, _data);
}

Value TypedArray::at(Size index) const
{
    BINJSON2_ASSERT(index < size());
    switch (_elementType)
    {
        case ElementType::Bool:
            return Value::boolean(std::get<BoolStorage>(_data)[index] != 0);
        case ElementType::Int:
            return Value::int64(std::get<IntStorage>(_data)[index]);
        case ElementType::Float32:
            return Value::float32Bits(
                std::bit_cast<UInt32>(std::get<Float32Storage>(_data)[index]));
        case ElementType::Float64:
            return Value::float64Bits(
                std::bit_cast<UInt64>(std::get<Float64Storage>(_data)[index]));
        case ElementType::String:
            return Value::string(std::get<StringStorage>(_data)[index]);
        case ElementType::Guid:
            return Value::guid(std::get<GuidStorage>(_data)[index]);
    }
    return Value{};
}

std::shared_ptr<Array> TypedArray::toArray() const
{
    auto array = std::make_shared<Array>(size());
    for (Size index = 0; index < size(); ++index)
    {
        array->add(at(index));
    }
    return array;
}

Result<std::span<const UInt8>> TypedArray::boolValues() const
{
    if (_elementType != ElementType::Bool)
    {
        return std::unexpected(elementTypeMismatch(_elementType, ElementType::Bool));
    }
    const auto& values = std::get<BoolStorage>(_data);
    return std::span<const UInt8>{values.data(), values.size()};
}

Result<std::span<const Int64>> TypedArray::int64Values() const
{
    if (_elementType != ElementType::Int)
    {
        return std::unexpected(elementTypeMismatch(_elementType, ElementType::Int));
    }
    const auto& values = std::get<IntStorage>(_data);
    return std::span<const Int64>{values.data(), values.size()};
}

Result<std::span<const Float32>> TypedArray::float32Values() const
{
    if (_elementType != ElementType::Float32)
    {
        return std::unexpected(elementTypeMismatch(_elementType, ElementType::Float32));
    }
    const auto& values = std::get<Float32Storage>(_data);
    return std::span<const Float32>{values.data(), values.size()};
}

Result<std::span<const Float64>> TypedArray::float64Values() const
{
    if (_elementType != ElementType::Float64)
    {
        return std::unexpected(elementTypeMismatch(_elementType, ElementType::Float64));
    }
    const auto& values = std::get<Float64Storage>(_data);
    return std::span<const Float64>{values.data(), values.size()};
}

Result<std::span<const String>> TypedArray::stringValues() const
{
    if (_elementType != ElementType::String)
    {
        return std::unexpected(elementTypeMismatch(_elementType, ElementType::String));
    }
    const auto& values = std::get<StringStorage>(_data);
    return std::span<const String>{values.data(), values.size()};
}

Result<std::span<const Guid>> TypedArray::guidValues() const
{
    if (_elementType != ElementType::Guid)
    {
        return std::unexpected(elementTypeMismatch(_elementType, ElementType::Guid));
    }
    const auto& values = std::get<GuidStorage>(_data);
    return std::span<const Guid>{values.data(), values.size()};
}

// ---------------------------------------------------------------------------- equality

bool TypedArray::equals(const TypedArray& other) const noexcept
{
    if (this == &other)
    {
        return true;
    }
    if (_elementType != other._elementType || size() != other.size())
    {
        return false;
    }

    switch (_elementType)
    {
        case ElementType::Bool:
        {
            const auto& a = std::get<BoolStorage>(_data);
            const auto& b = std::get<BoolStorage>(other._data);
            return std::equal(a.begin(), a.end(), b.begin());
        }
        case ElementType::Int:
        {
            const auto& a = std::get<IntStorage>(_data);
            const auto& b = std::get<IntStorage>(other._data);
            return std::equal(a.begin(), a.end(), b.begin());
        }
        case ElementType::Float32:
        {
            const auto& a = std::get<Float32Storage>(_data);
            const auto& b = std::get<Float32Storage>(other._data);
            for (Size index = 0; index < a.size(); ++index)
            {
                if (std::bit_cast<UInt32>(a[index]) != std::bit_cast<UInt32>(b[index]))
                {
                    return false;
                }
            }
            return true;
        }
        case ElementType::Float64:
        {
            const auto& a = std::get<Float64Storage>(_data);
            const auto& b = std::get<Float64Storage>(other._data);
            for (Size index = 0; index < a.size(); ++index)
            {
                if (std::bit_cast<UInt64>(a[index]) != std::bit_cast<UInt64>(b[index]))
                {
                    return false;
                }
            }
            return true;
        }
        case ElementType::String:
        {
            const auto& a = std::get<StringStorage>(_data);
            const auto& b = std::get<StringStorage>(other._data);
            for (Size index = 0; index < a.size(); ++index)
            {
                if (StringView{a[index]} != StringView{b[index]})
                {
                    return false;
                }
            }
            return true;
        }
        case ElementType::Guid:
        {
            const auto& a = std::get<GuidStorage>(_data);
            const auto& b = std::get<GuidStorage>(other._data);
            return std::equal(a.begin(), a.end(), b.begin());
        }
    }
    return false;
}

UInt64 TypedArray::hash() const noexcept
{
    UInt64 hash = static_cast<UInt64>(_elementType) * 31 + size();
    const Size checked = std::min(size(), HashElements);

    for (Size index = 0; index < checked; ++index)
    {
        UInt64 element = 0;
        switch (_elementType)
        {
            case ElementType::Bool:
                element = std::get<BoolStorage>(_data)[index];
                break;
            case ElementType::Int:
                element = std::bit_cast<UInt64>(std::get<IntStorage>(_data)[index]);
                break;
            case ElementType::Float32:
                element = std::bit_cast<UInt32>(std::get<Float32Storage>(_data)[index]);
                break;
            case ElementType::Float64:
                element = std::bit_cast<UInt64>(std::get<Float64Storage>(_data)[index]);
                break;
            case ElementType::String:
                element = hashText(std::get<StringStorage>(_data)[index]);
                break;
            case ElementType::Guid:
                element = std::get<GuidStorage>(_data)[index].hash();
                break;
        }
        hash = hash * 31 + element;
    }
    return hash;
}

} // namespace binjson2

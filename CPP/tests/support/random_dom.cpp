#include "random_dom.hpp"

#include <binjson2/dom/array.hpp>
#include <binjson2/dom/block.hpp>
#include <binjson2/dom/extension.hpp>
#include <binjson2/dom/guid.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_value.hpp>
#include <binjson2/dom/typed_array.hpp>

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace test_support {

namespace {

using binjson2::Array;
using binjson2::Block;
using binjson2::Byte;
using binjson2::Bytes;
using binjson2::ByteVector;
using binjson2::Extension;
using binjson2::Float32;
using binjson2::Float64;
using binjson2::Guid;
using binjson2::Int32;
using binjson2::Int64;
using binjson2::Object;
using binjson2::Size;
using binjson2::String;
using binjson2::StringView;
using binjson2::StructValue;
using binjson2::TypedArray;
using binjson2::UInt8;
using binjson2::UInt32;
using binjson2::UInt64;
using binjson2::Value;

[[nodiscard]] Bytes asBytes(const ByteVector& data) noexcept
{
    return Bytes{data.data(), data.size()};
}

[[nodiscard]] std::span<const StringView> keys() noexcept
{
    static constexpr std::array<StringView, 12> Values{
        "x",   "y", "id", "name", "",  "ñandú",
        "日本", "with space", "$ref", "$$x", "quote\"", "line\nbreak",
    };
    return std::span<const StringView>{Values.data(), Values.size()};
}

[[nodiscard]] std::span<const StringView> texts() noexcept
{
    static constexpr std::array<StringView, 10> Values{
        "",         "a",           "stone", "grass block", "😀",
        "tab\there", "back\\slash", "\x01" "ctl", "wwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwww",
        "ñ",
    };
    return std::span<const StringView>{Values.data(), Values.size()};
}

} // namespace

RandomDom::RandomDom(UInt64 seed, bool finiteOnly) noexcept
    : _state{seed * 0x9E3779B97F4A7C15ULL + 0x2545F4914F6CDD1DULL}, _finiteOnly{finiteOnly}
{
}

Value RandomDom::next(Size depth)
{
    --_budget;
    const bool shallow = depth > 5 || _budget <= 0;
    const UInt32 kind = static_cast<UInt32>(nextRandom() % (shallow ? 14 : 16));
    switch (kind)
    {
        case 0:
            return Value{};
        case 1:
            return Value::boolean(nextRandom() % 2 == 1);
        case 2:
            switch (nextRandom() % 4)
            {
                case 0:
                    return Value::int64(static_cast<Int64>(nextRandom() % 200) - 100);
                case 1:
                    return Value::int64(static_cast<Int64>(nextRandom() & 0x7FFFFFFF)
                                        << (nextRandom() % 32));
                case 2:
                    return Value::int64(std::numeric_limits<Int64>::min());
                default:
                    return Value::uint64(std::numeric_limits<UInt64>::max() - nextRandom() % 10);
            }
        case 3:
        {
            Float32 number = 0;
            switch (nextRandom() % 3)
            {
                case 0:
                    number =
                        static_cast<Float32>(static_cast<Int64>(nextRandom() % 2000) - 1000) /
                        4.0f;
                    break;
                case 1:
                    number = static_cast<Float32>(nextUnit() * 1e7);
                    break;
                default:
                    number = std::bit_cast<Float32>(static_cast<UInt32>(nextRandom()));
                    break;
            }
            if (_finiteOnly && !std::isfinite(number))
            {
                number = 1.25f;
            }
            return Value::float32(number);
        }
        case 4:
        {
            Float64 number = 0;
            switch (nextRandom() % 3)
            {
                case 0:
                    number =
                        static_cast<Float64>(static_cast<Int64>(nextRandom() % 2000) - 1000) /
                        8.0;
                    break;
                case 1:
                    number = nextUnit() * std::pow(10.0, static_cast<Int32>(nextRandom() % 40) -
                                                             20);
                    break;
                default:
                    number = std::bit_cast<Float64>(nextRandom());
                    break;
            }
            if (_finiteOnly && !std::isfinite(number))
            {
                number = 0.1;
            }
            return Value::float64(number);
        }
        case 5:
        case 6:
            return Value::string(texts()[nextRandom() % std::size(texts())]);
        case 7:
        {
            ByteVector data(nextRandom() % 40);
            for (Byte& item : data)
            {
                item = static_cast<Byte>(nextRandom());
            }
            return Value::binary(asBytes(data));
        }
        case 8:
        {
            std::array<Byte, Guid::ByteCount> bytes{};
            for (Byte& item : bytes)
            {
                item = static_cast<Byte>(nextRandom());
            }
            return Value::guid(Guid::fromBytes(Bytes{bytes.data(), bytes.size()}));
        }
        case 9:
            return Value::timestamp(
                nextRandom() % 3 == 0
                    ? std::numeric_limits<Int64>::max() - static_cast<Int64>(nextRandom() % 10)
                    : static_cast<Int64>(nextUnit() * 4e12) - 1000000000000LL);
        case 10:
            return typedArray();
        case 11:
        {
            ByteVector data(nextRandom() % 20);
            for (Byte& item : data)
            {
                item = static_cast<Byte>(nextRandom());
            }
            const auto id = static_cast<UInt32>(nextRandom() % 299 + 1);
            return Value::structValue(std::make_shared<StructValue>(
                StructValue::fromRaw(id, asBytes(data), nullptr)));
        }
        case 12:
        {
            const Size recordSize = nextRandom() % 9;
            const Size count = nextRandom() % 6;
            ByteVector data(recordSize * count);
            for (Byte& item : data)
            {
                item = static_cast<Byte>(nextRandom());
            }
            const auto id = static_cast<UInt32>(nextRandom() % 299 + 1);
            return Value::block(std::make_shared<Block>(Block::fromRaw(
                id, static_cast<UInt32>(recordSize), count, asBytes(data), nullptr)));
        }
        case 13:
        {
            ByteVector data(nextRandom() % 20);
            for (Byte& item : data)
            {
                item = static_cast<Byte>(nextRandom());
            }
            const auto id = static_cast<UInt32>(nextRandom() % 0x7FFFFFFE + 1);
            return Value::extension(std::make_shared<Extension>(
                Extension::fromRaw(id, asBytes(data), nullptr)));
        }
        case 14:
        {
            const Size count = nextRandom() % 3 == 0 ? nextRandom() % 40 : nextRandom() % 6;
            auto array = std::make_shared<Array>(count);
            for (Size index = 0; index < count; ++index)
            {
                array->add(next(depth + 1));
            }
            return Value::array(std::move(array));
        }
        default:
        {
            const Size count = nextRandom() % 14;
            auto object = std::make_shared<Object>(count);
            for (Size index = 0; index < count; ++index)
            {
                String key = nextRandom() % 3 == 0
                                 ? "f" + std::to_string(nextRandom() % 50)
                                 : String{keys()[nextRandom() % std::size(keys())]};
                object->set(key, next(depth + 1));
            }
            return Value::object(std::move(object));
        }
    }
}

UInt64 RandomDom::nextRandom() noexcept
{
    _state += 0x9E3779B97F4A7C15ULL;
    UInt64 value = _state;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

Float64 RandomDom::nextUnit() noexcept
{
    return static_cast<Float64>(nextRandom() >> 11) / 9007199254740992.0;
}

Value RandomDom::typedArray()
{
    const Size count = nextRandom() % 12;
    switch (nextRandom() % 6)
    {
        case 0:
        {
            std::vector<UInt8> values;
            values.reserve(count);
            for (Size index = 0; index < count; ++index)
            {
                values.push_back(nextRandom() % 2 == 1 ? UInt8{1} : UInt8{0});
            }
            return Value::typedArray(
                std::make_shared<TypedArray>(TypedArray::fromBools(std::move(values))));
        }
        case 1:
        {
            std::vector<Int64> values;
            values.reserve(count);
            for (Size index = 0; index < count; ++index)
            {
                Int64 value = static_cast<Int64>(nextRandom() & 0x7FFFFFFF)
                              << (nextRandom() % 33);
                if (nextRandom() % 2 == 0)
                {
                    value = -value;
                }
                values.push_back(value);
            }
            return Value::typedArray(
                std::make_shared<TypedArray>(TypedArray::fromInt64(std::move(values))));
        }
        case 2:
        {
            std::vector<Float32> values;
            values.reserve(count);
            for (Size index = 0; index < count; ++index)
            {
                Float32 value =
                    _finiteOnly
                        ? static_cast<Float32>(static_cast<Int64>(nextRandom() % 2000) - 1000) /
                              8.0f
                        : std::bit_cast<Float32>(static_cast<UInt32>(nextRandom()));
                values.push_back(value);
            }
            return Value::typedArray(
                std::make_shared<TypedArray>(TypedArray::fromFloat32(std::move(values))));
        }
        case 3:
        {
            std::vector<Float64> values;
            values.reserve(count);
            for (Size index = 0; index < count; ++index)
            {
                values.push_back(_finiteOnly ? nextUnit() * 1e6
                                             : std::bit_cast<Float64>(nextRandom()));
            }
            return Value::typedArray(
                std::make_shared<TypedArray>(TypedArray::fromFloat64(std::move(values))));
        }
        case 4:
        {
            std::vector<String> values;
            values.reserve(count);
            for (Size index = 0; index < count; ++index)
            {
                values.emplace_back(texts()[nextRandom() % std::size(texts())]);
            }
            return Value::typedArray(
                std::make_shared<TypedArray>(TypedArray::fromStrings(std::move(values))));
        }
        default:
        {
            std::vector<Guid> values;
            values.reserve(count);
            std::array<Byte, Guid::ByteCount> bytes{};
            for (Size index = 0; index < count; ++index)
            {
                for (Byte& item : bytes)
                {
                    item = static_cast<Byte>(nextRandom());
                }
                values.push_back(Guid::fromBytes(Bytes{bytes.data(), bytes.size()}));
            }
            return Value::typedArray(
                std::make_shared<TypedArray>(TypedArray::fromGuids(std::move(values))));
        }
    }
}

} // namespace test_support

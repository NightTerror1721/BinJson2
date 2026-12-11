#include <binjson2/container/container.hpp>
#include <binjson2/container/document.hpp>
#include <binjson2/container/integrity_key.hpp>
#include <binjson2/dom/array.hpp>
#include <binjson2/dom/block.hpp>
#include <binjson2/dom/dom_reader.hpp>
#include <binjson2/dom/dom_writer.hpp>
#include <binjson2/dom/extension.hpp>
#include <binjson2/dom/guid.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_value.hpp>
#include <binjson2/dom/typed_array.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/io/writer.hpp>
#include <binjson2/json/json.hpp>
#include <binjson2/json/json_options.hpp>
#include <binjson2/types/registry.hpp>
#include <binjson2/types/struct_layout.hpp>

#include "support/conformance_cases.hpp"
#include "support/test_support.hpp"
#include "support/vectors.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using binjson2::Array;
using binjson2::Block;
using binjson2::Byte;
using binjson2::Bytes;
using binjson2::ByteVector;
using binjson2::Document;
using binjson2::ElementType;
using binjson2::Error;
using binjson2::ErrorCode;
using binjson2::Extension;
using binjson2::FieldType;
using binjson2::FieldValue;
using binjson2::Float32;
using binjson2::Float64;
using binjson2::Guid;
using binjson2::Int32;
using binjson2::Int64;
using binjson2::JsonOptions;
using binjson2::LimitKind;
using binjson2::MutableBytes;
using binjson2::NonFinite;
using binjson2::NumberKind;
using binjson2::Object;
using binjson2::ReadLimits;
using binjson2::Reader;
using binjson2::RegisteredType;
using binjson2::Result;
using binjson2::Size;
using binjson2::String;
using binjson2::StringView;
using binjson2::StructLayout;
using binjson2::StructValue;
using binjson2::TypeRegistry;
using binjson2::TypedArray;
using binjson2::UInt8;
using binjson2::UInt32;
using binjson2::UInt64;
using binjson2::Value;
using binjson2::WriterOptions;
using test_support::ContainerCase;
using test_support::ValueCase;

[[nodiscard]] Bytes asBytes(const ByteVector& data) noexcept
{
    return Bytes{data.data(), data.size()};
}

[[nodiscard]] bool sameBytes(Bytes left, Bytes right) noexcept
{
    if (left.size() != right.size())
    {
        return false;
    }
    for (Size index = 0; index < left.size(); ++index)
    {
        if (left[index] != right[index])
        {
            return false;
        }
    }
    return true;
}

template <class T>
void expectError(const Result<T>& result, ErrorCode code, std::string_view what)
{
    if (result.has_value())
    {
        BINJSON2_CHECK_MSG(false, std::string{what} + ": expected an error, but the call succeeded");
        return;
    }
    BINJSON2_CHECK_MSG(result.error().code() == code,
                       std::string{what} + ": expected " + std::string{binjson2::codeName(code)} +
                           ", got " + std::string{result.error().to_string()});
}

void expectJsonError(StringView json, ErrorCode code, std::string_view what,
                     const ReadLimits& limits = {}, const JsonOptions& options = {})
{
    const Result<Value> result = binjson2::parseJson(json, limits, options);
    expectError(result, code, what);
}

[[nodiscard]] Value intValue(Int64 value)
{
    return Value::int64(value);
}

[[nodiscard]] const Value& field(const Object& object, StringView key)
{
    return object.at(key);
}

// ---------------------------------------------------------------------------- layouts

[[nodiscard]] StructLayout pointLayout()
{
    return StructLayout::create({
        {"x", FieldType::Float32},
        {"y", FieldType::Float32},
        {"z", FieldType::Float32},
    });
}

[[nodiscard]] ByteVector pointRecord(Float32 x, Float32 y, Float32 z)
{
    const StructLayout layout = pointLayout();
    ByteVector record(layout.size());
    const MutableBytes view{record.data(), record.size()};
    BINJSON2_CHECK(layout.setField(view, 0, FieldValue::float32(x)).has_value());
    BINJSON2_CHECK(layout.setField(view, 1, FieldValue::float32(y)).has_value());
    BINJSON2_CHECK(layout.setField(view, 2, FieldValue::float32(z)).has_value());
    return record;
}

// ---------------------------------------------------------------------------- non-finite scan

[[nodiscard]] bool isNonFiniteFloat(const Value& value) noexcept
{
    if (value.kind() != Value::Kind::Float)
    {
        return false;
    }
    if (value.numberKind() == NumberKind::Float32)
    {
        return !std::isfinite(std::bit_cast<Float32>(static_cast<UInt32>(value.bits())));
    }
    return !std::isfinite(std::bit_cast<Float64>(value.bits()));
}

[[nodiscard]] bool containsNonFinite(const Value& value, Size depth = 0)
{
    if (depth > 1000)
    {
        return false;
    }
    if (isNonFiniteFloat(value))
    {
        return true;
    }
    if (const auto array = value.asArray(); array.has_value())
    {
        for (const Value& item : (*array)->items())
        {
            if (containsNonFinite(item, depth + 1))
            {
                return true;
            }
        }
    }
    if (const auto object = value.asObject(); object.has_value())
    {
        for (const Object::Field& entry : (*object)->fields())
        {
            if (containsNonFinite(entry.value, depth + 1))
            {
                return true;
            }
        }
    }
    if (const auto typed = value.asTypedArray(); typed.has_value())
    {
        const TypedArray& array = **typed;
        if (array.elementType() == ElementType::Float32)
        {
            const auto values = array.float32Values();
            for (const Float32 item : *values)
            {
                if (!std::isfinite(item))
                {
                    return true;
                }
            }
        }
        else if (array.elementType() == ElementType::Float64)
        {
            const auto values = array.float64Values();
            for (const Float64 item : *values)
            {
                if (!std::isfinite(item))
                {
                    return true;
                }
            }
        }
    }
    if (const auto structValue = value.asStruct(); structValue.has_value())
    {
        const StructValue& payload = **structValue;
        if (payload.type() != nullptr)
        {
            const StructLayout& layout = payload.type()->layout();
            for (Size index = 0; index < layout.fieldCount(); ++index)
            {
                const FieldValue item = layout.getField(payload.data(), index);
                if (item.kind() == FieldValue::Kind::Float32)
                {
                    Float32 number = 0;
                    if (item.tryGetFloat32(number) && !std::isfinite(number))
                    {
                        return true;
                    }
                }
                else if (item.kind() == FieldValue::Kind::Float64)
                {
                    Float64 number = 0;
                    if (item.tryGetFloat64(number) && !std::isfinite(number))
                    {
                        return true;
                    }
                }
            }
        }
    }
    if (const auto block = value.asBlock(); block.has_value())
    {
        const Block& payload = **block;
        if (payload.type() != nullptr)
        {
            const StructLayout& layout = payload.type()->layout();
            for (Size record = 0; record < payload.count(); ++record)
            {
                const Bytes data = payload.record(record);
                for (Size index = 0; index < layout.fieldCount(); ++index)
                {
                    const FieldValue item = layout.getField(data, index);
                    if (item.kind() == FieldValue::Kind::Float32)
                    {
                        Float32 number = 0;
                        if (item.tryGetFloat32(number) && !std::isfinite(number))
                        {
                            return true;
                        }
                    }
                    else if (item.kind() == FieldValue::Kind::Float64)
                    {
                        Float64 number = 0;
                        if (item.tryGetFloat64(number) && !std::isfinite(number))
                        {
                            return true;
                        }
                    }
                }
            }
        }
    }
    return false;
}

// ---------------------------------------------------------------------------- random trees

// A seeded tree covering every logical type, like the C# RandomDom. Registered types are
// opaque (no registry), so text JSON uses the raw $struct/$block/$ext forms. Bools, NaN and
// infinities are avoided in finiteOnly mode because JSON cannot carry them.
class RandomDom final {
public:
    RandomDom(UInt64 seed, bool finiteOnly) noexcept
        : _state{seed * 0x9E3779B97F4A7C15ULL + 0x2545F4914F6CDD1DULL},
          _finiteOnly{finiteOnly}
    {
    }

    RandomDom(const RandomDom&) = delete;
    RandomDom& operator=(const RandomDom&) = delete;
    RandomDom(RandomDom&&) = delete;
    RandomDom& operator=(RandomDom&&) = delete;
    ~RandomDom() = default;

    [[nodiscard]] Value next(Size depth = 0)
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
                        return Value::int64(
                            static_cast<Int64>(nextRandom() & 0x7FFFFFFF)
                            << (nextRandom() % 32));
                    case 2:
                        return Value::int64(std::numeric_limits<Int64>::min());
                    default:
                        return Value::uint64(std::numeric_limits<UInt64>::max() -
                                              nextRandom() % 10);
                }
            case 3:
            {
                Float32 number = 0;
                switch (nextRandom() % 3)
                {
                    case 0:
                        number = static_cast<Float32>(static_cast<Int64>(nextRandom() % 2000) -
                                                       1000) /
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
                        number = static_cast<Float64>(static_cast<Int64>(nextRandom() % 2000) -
                                                       1000) /
                                 8.0;
                        break;
                    case 1:
                        number = nextUnit() * std::pow(10.0, static_cast<Int32>(nextRandom() %
                                                                                 40) -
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
                return Value::timestamp(nextRandom() % 3 == 0
                                            ? std::numeric_limits<Int64>::max() -
                                                  static_cast<Int64>(nextRandom() % 10)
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
                return Value::block(std::make_shared<Block>(
                    Block::fromRaw(id, static_cast<UInt32>(recordSize), count, asBytes(data),
                                   nullptr)));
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

private:
    [[nodiscard]] UInt64 nextRandom() noexcept
    {
        _state += 0x9E3779B97F4A7C15ULL;
        UInt64 value = _state;
        value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
        value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
        return value ^ (value >> 31);
    }

    [[nodiscard]] Float64 nextUnit() noexcept
    {
        return static_cast<Float64>(nextRandom() >> 11) / 9007199254740992.0;
    }

    [[nodiscard]] static std::span<const StringView> keys() noexcept
    {
        static constexpr std::array<StringView, 12> Values{
            "x",   "y", "id", "name", "",  "ñandú",
            "日本", "with space", "$ref", "$$x", "quote\"", "line\nbreak",
        };
        return std::span<const StringView>{Values.data(), Values.size()};
    }

    [[nodiscard]] static std::span<const StringView> texts() noexcept
    {
        static constexpr std::array<StringView, 10> Values{
            "",         "a",           "stone", "grass block", "😀",
            "tab\there", "back\\slash", "\x01" "ctl", "wwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwww",
            "ñ",
        };
        return std::span<const StringView>{Values.data(), Values.size()};
    }

    [[nodiscard]] Value typedArray()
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
                    Float32 value = _finiteOnly
                                        ? static_cast<Float32>(static_cast<Int64>(
                                              nextRandom() % 2000) -
                                                              1000) /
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

    UInt64 _state = 0;
    bool _finiteOnly = true;
    Int32 _budget = 3000;
};

// ---------------------------------------------------------------------------- writer

BINJSON2_TEST(text_json_writes_compact)
{
    auto object = std::make_shared<Object>();
    object->set("i", intValue(3));
    object->set("f", Value::float32(3.0f));
    object->set("h", Value::float32(0.5f));
    object->set("d", Value::float64(0.30000000000000004));
    object->set("s", Value::string("a\"b\\c\n\x01"));
    object->set("n", Value{});
    object->set("t", Value::boolean(true));
    object->set("arr", Value::array());
    object->set("obj", Value::object());
    object->set("$k", intValue(1));

    BINJSON2_CHECK_MSG(
        binjson2::serializeJson(Value::object(object)) ==
            "{\"i\":3,\"f\":3.0,\"h\":0.5,\"d\":0.30000000000000004,"
            "\"s\":\"a\\\"b\\\\c\\n\\u0001\",\"n\":null,\"t\":true,\"arr\":[],\"obj\":{},"
            "\"$$k\":1}",
        binjson2::serializeJson(Value::object(object)));
}

BINJSON2_TEST(text_json_extended_types_are_tagged)
{
    const std::array<Byte, 16> canonical{0x33, 0x22, 0x11, 0x00, 0x55, 0x44, 0x77, 0x66,
                                         0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    const Guid guid = Guid::fromBytes(Bytes{canonical.data(), canonical.size()});
    const std::array<Byte, 3> bytes{1, 2, 3};

    BINJSON2_CHECK(binjson2::serializeJson(Value::binary(Bytes{bytes.data(), bytes.size()})) ==
                   "{\"$bin\":\"AQID\"}");
    BINJSON2_CHECK(binjson2::serializeJson(Value::guid(guid)) ==
                   "{\"$guid\":\"00112233-4455-6677-8899-aabbccddeeff\"}");
    BINJSON2_CHECK(binjson2::serializeJson(Value::timestamp(1793440800000)) ==
                   "{\"$time\":\"2026-10-31T10:00:00.000Z\"}");
    BINJSON2_CHECK(
        binjson2::serializeJson(Value::timestamp(std::numeric_limits<Int64>::max())) ==
        "{\"$time\":9223372036854775807}");
    BINJSON2_CHECK(binjson2::serializeJson(Value::float64(0.1)) == "{\"$f64\":0.1}");
    BINJSON2_CHECK(binjson2::serializeJson(Value::float32(0.1f)) == "0.1");
    BINJSON2_CHECK(binjson2::serializeJson(Value::float64(0.1),
                                          JsonOptions{}.withTaggedExtendedTypes(false)) == "0.1");
    BINJSON2_CHECK(binjson2::serializeJson(Value::binary(Bytes{bytes.data(), bytes.size()}),
                                          JsonOptions{}.withTaggedExtendedTypes(false)) ==
                   "\"AQID\"");
}

BINJSON2_TEST(text_json_numbers_keep_their_types)
{
    const auto expectKind = [](StringView text, NumberKind kind) {
        const auto parsed = binjson2::parseJson(text);
        BINJSON2_REQUIRE(parsed.has_value());
        BINJSON2_CHECK_MSG(parsed->numberKind() == kind,
                           std::string{text} + ": wrong number kind");
    };

    expectKind("42", NumberKind::Int64);
    expectKind("18446744073709551615", NumberKind::UInt64);
    expectKind("18446744073709551616", NumberKind::Float64);
    expectKind("3.0", NumberKind::Float32);
    expectKind("0.1", NumberKind::Float32);
    expectKind("-1e3", NumberKind::Float32);
    expectKind("0.30000000000000004", NumberKind::Float64);
    expectKind("1e300", NumberKind::Float64);
    expectKind("{\"$f64\":0.1}", NumberKind::Float64);

    const auto forced = binjson2::parseJson("{\"$f64\":0.1}");
    BINJSON2_REQUIRE(forced.has_value());
    Float64 doubleValue = 0;
    BINJSON2_CHECK(forced->tryGetFloat64(doubleValue));
    BINJSON2_CHECK(doubleValue == 0.1);

    const auto negativeZero = binjson2::parseJson("-0.0");
    BINJSON2_REQUIRE(negativeZero.has_value());
    Float32 singleValue = 0;
    BINJSON2_CHECK(negativeZero->tryGetFloat32(singleValue));
    BINJSON2_CHECK(std::bit_cast<UInt32>(singleValue) == 0x80000000u);

    // A huge integer text becomes a float, and an underflowing float becomes zero.
    const auto underflow = binjson2::parseJson("1e-999");
    BINJSON2_REQUIRE(underflow.has_value());
    BINJSON2_CHECK(underflow->numberKind() == NumberKind::Float32);
    Float64 zero = 1;
    BINJSON2_CHECK(underflow->tryGetFloat64(zero) && zero == 0.0);
}

BINJSON2_TEST(text_json_parses_hand_written)
{
    const StringView json =
        "\xEF\xBB\xBF// level\n{\n  \"name\": \"Nivel 1\", /* inline */\n"
        "  \"blocks\": [1, 2, 3,],\n  \"$$weird\": true,\n"
        "  \"esc\": \"\\u00f1\\ud83d\\ude00\\/\",\n}\n";
    const auto parsed = binjson2::parseJson(json);
    BINJSON2_REQUIRE(parsed.has_value());
    Object* object = nullptr;
    BINJSON2_REQUIRE(parsed->tryGetObject(object));

    StringView text;
    BINJSON2_REQUIRE(field(*object, "name").tryGetString(text));
    BINJSON2_CHECK(text == "Nivel 1");

    Array* blocks = nullptr;
    BINJSON2_REQUIRE(field(*object, "blocks").tryGetArray(blocks));
    BINJSON2_CHECK(blocks->size() == 3);

    bool weird = false;
    BINJSON2_REQUIRE(field(*object, "$weird").tryGetBool(weird));
    BINJSON2_CHECK(weird);

    StringView escape;
    BINJSON2_REQUIRE(field(*object, "esc").tryGetString(escape));
    BINJSON2_CHECK(escape == "\xC3\xB1\xF0\x9F\x98\x80/");
}

BINJSON2_TEST(text_json_strict_options)
{
    const JsonOptions strict =
        JsonOptions{}.withAllowComments(false).withAllowTrailingCommas(false);
    expectJsonError("[1,]", ErrorCode::JsonSyntax, "trailing comma with strict options", {},
                    strict);
    expectJsonError("// x\n1", ErrorCode::JsonSyntax, "comment with strict options", {}, strict);
}

BINJSON2_TEST(text_json_line_and_column)
{
    const auto wrongWord = binjson2::parseJson("{\n  \"a\": 1,\n  \"b\": tru\n}");
    BINJSON2_REQUIRE(!wrongWord.has_value());
    BINJSON2_CHECK(wrongWord.error().code() == ErrorCode::JsonSyntax);
    BINJSON2_CHECK(wrongWord.error().line() == 3);
    BINJSON2_CHECK(wrongWord.error().column() == 8);

    const auto duplicate = binjson2::parseJson("{\"a\":1,\"a\":2}");
    BINJSON2_REQUIRE(!duplicate.has_value());
    BINJSON2_CHECK(duplicate.error().code() == ErrorCode::DuplicateKey);
    BINJSON2_CHECK(duplicate.error().line() == 1);
    BINJSON2_CHECK(duplicate.error().column() == 8);
    BINJSON2_CHECK(duplicate.error().offset() == 7);
}

BINJSON2_TEST(text_json_line_and_column_count_utf16_units)
{
    // An astral character is two UTF-16 code units, so the trailing '1' is unit 5, not byte 7.
    const auto astral = binjson2::parseJson("\"\xF0\x9F\x98\x80\" 1");
    BINJSON2_REQUIRE(!astral.has_value());
    BINJSON2_CHECK(astral.error().code() == ErrorCode::JsonSyntax);
    BINJSON2_CHECK(astral.error().offset() == 5);
    BINJSON2_CHECK(astral.error().line() == 1);
    BINJSON2_CHECK(astral.error().column() == 6);

    // The same rule for a column after an astral character.
    const auto nested = binjson2::parseJson("[\"\xF0\x9F\x98\x80\",tru]");
    BINJSON2_REQUIRE(!nested.has_value());
    BINJSON2_CHECK(nested.error().code() == ErrorCode::JsonSyntax);
    BINJSON2_CHECK(nested.error().offset() == 6);
    BINJSON2_CHECK(nested.error().line() == 1);
    BINJSON2_CHECK(nested.error().column() == 7);

    // A multi-byte character before a newline counts as one column.
    const auto multibyte = binjson2::parseJson("[\"\xC3\xB1\",\n 1 2]");
    BINJSON2_REQUIRE(!multibyte.has_value());
    BINJSON2_CHECK(multibyte.error().line() == 2);
    BINJSON2_CHECK(multibyte.error().column() == 4);

    // Invalid UTF-8 is JsonSyntax at the offending code point.
    const auto truncated = binjson2::parseJson("\"\xC3");
    BINJSON2_REQUIRE(!truncated.has_value());
    BINJSON2_CHECK(truncated.error().code() == ErrorCode::JsonSyntax);
    BINJSON2_CHECK(truncated.error().offset() == 1);
    BINJSON2_CHECK(truncated.error().column() == 2);

    const auto stray = binjson2::parseJson("ab\xFF");
    BINJSON2_REQUIRE(!stray.has_value());
    BINJSON2_CHECK(stray.error().code() == ErrorCode::JsonSyntax);
    BINJSON2_CHECK(stray.error().offset() == 2);
    BINJSON2_CHECK(stray.error().column() == 3);
}

BINJSON2_TEST(text_json_rejects_bad_json)
{
    constexpr std::array<StringView, 24> Bad{
        "",
        "[1 2]",
        "{\"a\" 1}",
        "01",
        "1.",
        "-",
        "1e",
        "\"abc",
        "\"a\tb\"",
        "\"\\x\"",
        "\"\\ud800\"",
        "nul",
        "[1] 2",
        "{\"$unknown\":1}",
        "{\"a\":1,\"$b\":2}",
        "{\"$bin\":\"***\"}",
        "{\"$guid\":\"nope\"}",
        "{\"$time\":\"yesterday\"}",
        "{\"$bin\":\"AA==\",\"x\":1}",
        "{\"$arr\":{\"t\":\"nope\",\"v\":[]}}",
        "1e999",
        "/* open",
        // Two cases the C# suite exercises elsewhere; kept here for the wire parser.
        "{\"$struct\":{\"id\":0,\"data\":\"\"}}",
        "{\"$block\":{\"id\":1,\"size\":0,\"data\":\"\"}}",
    };
    for (const StringView json : Bad)
    {
        expectJsonError(json, ErrorCode::JsonSyntax, std::string{"bad json: "} + std::string{json});
    }

    // A trailing comma inside the changed JSON without the option is a syntax error.
    expectJsonError("[1,]", ErrorCode::JsonSyntax, "trailing comma", {},
                    JsonOptions{}.withAllowTrailingCommas(false));
}

BINJSON2_TEST(text_json_limits)
{
    expectJsonError("[[[[1]]]]", ErrorCode::LimitExceeded, "depth",
                    ReadLimits{}.withMaxDepth(3));
    BINJSON2_CHECK(binjson2::parseJson("[[[1]]]", ReadLimits{}.withMaxDepth(3)).has_value());

    expectJsonError("[1,2,3]", ErrorCode::LimitExceeded, "container count",
                    ReadLimits{}.withMaxContainerCount(2));
    expectJsonError("\"\xC3\xB1\xC3\xB1\xC3\xB1\"", ErrorCode::LimitExceeded, "string bytes",
                    ReadLimits{}.withMaxStringBytes(5));
    expectJsonError("[1,2,3]", ErrorCode::LimitExceeded, "nodes",
                    ReadLimits{}.withMaxNodes(3));
    expectJsonError("[1,2,3]", ErrorCode::LimitExceeded, "decoded bytes",
                    ReadLimits{}.withMaxDecodedBytes(3));

    const auto depth = binjson2::parseJson("[[[[1]]]]", ReadLimits{}.withMaxDepth(3));
    BINJSON2_REQUIRE(!depth.has_value());
    BINJSON2_CHECK(depth.error().limit() == LimitKind::Depth);

    const auto container =
        binjson2::parseJson("[1,2,3]", ReadLimits{}.withMaxContainerCount(2));
    BINJSON2_REQUIRE(!container.has_value());
    BINJSON2_CHECK(container.error().limit() == LimitKind::ContainerCount);

    const auto stringBytes =
        binjson2::parseJson("\"\xC3\xB1\xC3\xB1\xC3\xB1\"", ReadLimits{}.withMaxStringBytes(5));
    BINJSON2_REQUIRE(!stringBytes.has_value());
    BINJSON2_CHECK(stringBytes.error().limit() == LimitKind::StringBytes);
    // The C# parser reports the string limit at the opening quote.
    BINJSON2_CHECK(stringBytes.error().offset() == 0);

    const auto nodes = binjson2::parseJson("[1,2,3]", ReadLimits{}.withMaxNodes(3));
    BINJSON2_REQUIRE(!nodes.has_value());
    BINJSON2_CHECK(nodes.error().limit() == LimitKind::Nodes);

    const auto decoded = binjson2::parseJson("[1,2,3]", ReadLimits{}.withMaxDecodedBytes(3));
    BINJSON2_REQUIRE(!decoded.has_value());
    BINJSON2_CHECK(decoded.error().limit() == LimitKind::DecodedBytes);
    BINJSON2_CHECK(decoded.error().offset() == 0);
    BINJSON2_CHECK(decoded.error().line() == 1);
    BINJSON2_CHECK(decoded.error().column() == 1);

    // A declared binary size over the limit is rejected before anything is allocated.
    expectJsonError("{\"$bin\":\"AQID\"}", ErrorCode::LimitExceeded, "binary bytes",
                    ReadLimits{}.withMaxBinaryBytes(2));
    const auto binary =
        binjson2::parseJson("{\"$bin\":\"AQID\"}", ReadLimits{}.withMaxBinaryBytes(2));
    BINJSON2_REQUIRE(!binary.has_value());
    BINJSON2_CHECK(binary.error().limit() == LimitKind::BinaryBytes);
}

BINJSON2_TEST(text_json_non_finite)
{
    const auto nanString =
        binjson2::serializeJson(Value::float64(std::numeric_limits<Float64>::quiet_NaN()),
                                JsonOptions{}.withNonFinite(NonFinite::AsString));
    BINJSON2_CHECK(nanString == "\"NaN\"");

    auto signs = std::make_shared<Array>();
    signs->add(Value::float32(std::numeric_limits<Float32>::quiet_NaN()));
    signs->add(Value::float64(std::numeric_limits<Float64>::infinity()));
    signs->add(Value::float32(-std::numeric_limits<Float32>::infinity()));
    BINJSON2_CHECK(
        binjson2::serializeJson(Value::array(signs),
                                JsonOptions{}.withNonFinite(NonFinite::AsString)) ==
        "[\"NaN\",\"Infinity\",\"-Infinity\"]");

    BINJSON2_CHECK(binjson2::serializeJson(
                       Value::array(signs), JsonOptions{}.withNonFinite(NonFinite::AsNull)) ==
                   "[null,null,null]");

    // Reading those lossy forms back yields a string or null, as section 13 says.
    const auto asString = binjson2::parseJson("\"NaN\"");
    BINJSON2_REQUIRE(asString.has_value());
    BINJSON2_CHECK(asString->isString());
    const auto asNull = binjson2::parseJson("null");
    BINJSON2_REQUIRE(asNull.has_value());
    BINJSON2_CHECK(asNull->isNull());

    // NonFinite::Throw is a documented precondition, not a data error: a debug build asserts,
    // so the throwing path is not executed here (ADR 0005 section 7).
    BINJSON2_CHECK(binjson2::serializeJson(Value::float32(1.5f)) == "1.5");
}

BINJSON2_TEST(text_json_pretty_print)
{
    auto list = std::make_shared<Array>();
    list->add(intValue(1));
    list->add(intValue(2));
    auto object = std::make_shared<Object>();
    object->set("a", Value::array(list));
    object->set("b", Value::object());
    const std::array<Byte, 1> zero{0};
    object->set("c", Value::binary(Bytes{zero.data(), zero.size()}));

    const String expected =
        "{\n  \"a\": [\n    1,\n    2\n  ],\n  \"b\": {},\n  \"c\": {\"$bin\": \"AA==\"}\n}";
    const String actual = binjson2::serializeJson(Value::object(object),
                                                  JsonOptions{}.withIndent(2));
    BINJSON2_CHECK_MSG(actual == expected, actual);

    // Indent 0 is compact; indent 1 is one space per level. Nothing out of range is accepted.
    BINJSON2_CHECK(binjson2::serializeJson(Value::array(list), JsonOptions{}) == "[1,2]");
    BINJSON2_CHECK(binjson2::serializeJson(Value::array(list), JsonOptions{}.withIndent(1)) ==
                   "[\n 1,\n 2\n]");
    BINJSON2_CHECK(JsonOptions{}.withIndent(16).indent() == 16);
}

BINJSON2_TEST(text_json_random_trees)
{
    const JsonOptions pretty = JsonOptions{}.withIndent(1);
    for (int seed = 0; seed < 300; ++seed)
    {
        RandomDom generator{static_cast<UInt64>(seed), true};
        const Value value = generator.next();
        for (const JsonOptions& options : {JsonOptions{}, pretty})
        {
            const String json = binjson2::serializeJson(value, options);
            const auto back = binjson2::parseJson(json, ReadLimits{}, options);
            if (!back.has_value())
            {
                BINJSON2_CHECK_MSG(false, "seed " + std::to_string(seed) + ": parse failed: " +
                                              std::string{back.error().to_string()} + "\n" + json);
                continue;
            }
            if (!(*back == value))
            {
                BINJSON2_CHECK_MSG(false, "seed " + std::to_string(seed) +
                                              ": trees differ\n" + json + "\n" +
                                              binjson2::serializeJson(*back));
                continue;
            }
            // Canonical text is stable: serializing the parsed tree gives the same text.
            BINJSON2_CHECK_MSG(binjson2::serializeJson(*back, options) == json,
                               "seed " + std::to_string(seed) + ": text is not canonical");
        }
    }
}

BINJSON2_TEST(text_json_try_parse)
{
    Value value;
    Error error;
    BINJSON2_CHECK(binjson2::tryParseJson("[1]", value, error));
    BINJSON2_CHECK(error.code() == ErrorCode::None);
    Array* array = nullptr;
    BINJSON2_REQUIRE(value.tryGetArray(array));
    BINJSON2_CHECK(array->size() == 1);

    BINJSON2_CHECK(!binjson2::tryParseJson("[1", value, error));
    BINJSON2_CHECK(value.isNull());
    BINJSON2_CHECK(error.code() == ErrorCode::JsonSyntax);
}

BINJSON2_TEST(text_json_float_text)
{
    const auto check64 = [](Float64 value, StringView expected) {
        BINJSON2_CHECK_MSG(binjson2::serializeJson(Value::float64(value)) == expected,
                           "double text: " + std::string{expected});
    };
    const auto check32 = [](Float32 value, StringView expected) {
        BINJSON2_CHECK_MSG(binjson2::serializeJson(Value::float32(value)) == expected,
                           "float text: " + std::string{expected});
    };

    check64(0.0, "{\"$f64\":0.0}");
    check64(-0.0, "{\"$f64\":-0.0}");
    check64(0.1, "{\"$f64\":0.1}");
    check64(0.30000000000000004, "0.30000000000000004");
    check64(1e16, "{\"$f64\":10000000000000000.0}");
    check64(1e17, "{\"$f64\":1E+17}");
    check64(1e300, "1E+300");
    check64(1e-5, "{\"$f64\":1E-05}");
    check64(1e-4, "{\"$f64\":0.0001}");
    check64(5e-324, "5E-324");
    check64(std::numeric_limits<Float64>::max(), "1.7976931348623157E+308");
    check64(std::numeric_limits<Float64>::lowest(), "-1.7976931348623157E+308");

    check32(0.0f, "0.0");
    check32(-0.0f, "-0.0");
    check32(0.1f, "0.1");
    check32(3.0f, "3.0");
    check32(1e8f, "100000000.0");
    check32(1e9f, "1E+09");
    check32(1.4e-45f, "1E-45");
    check32(std::numeric_limits<Float32>::max(), "3.4028235E+38");

    // $f64 keeps a double a double; a plain float text reads back as a float32.
    const auto doubleValue = binjson2::parseJson("{\"$f64\":2.0}");
    BINJSON2_REQUIRE(doubleValue.has_value());
    BINJSON2_CHECK(doubleValue->numberKind() == NumberKind::Float64);
    const auto singleValue = binjson2::parseJson("2.0");
    BINJSON2_REQUIRE(singleValue.has_value());
    BINJSON2_CHECK(singleValue->numberKind() == NumberKind::Float32);

    // -0 survives both widths.
    const auto negativeZero = binjson2::parseJson("-0.0");
    BINJSON2_REQUIRE(negativeZero.has_value());
    Float32 single = 1;
    BINJSON2_CHECK(negativeZero->tryGetFloat32(single));
    BINJSON2_CHECK(std::bit_cast<UInt32>(single) == 0x80000000u);
    for (const StringView text : {"-0.0", "1E+20", "1E-07", "12345678901234568.0"})
    {
        const auto parsed = binjson2::parseJson(text);
        BINJSON2_CHECK_MSG(parsed.has_value(), std::string{text});
    }
}

BINJSON2_TEST(text_json_guid_formats_and_byte_order)
{
    const std::array<Byte, 16> canonical{0x33, 0x22, 0x11, 0x00, 0x55, 0x44, 0x77, 0x66,
                                         0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    const Guid expected = Guid::fromBytes(Bytes{canonical.data(), canonical.size()});

    constexpr std::array<StringView, 8> Forms{
        "00112233-4455-6677-8899-aabbccddeeff",
        "00112233445566778899AABBCCDDEEFF",
        "{00112233-4455-6677-8899-aabbccddeeff}",
        "(00112233-4455-6677-8899-aabbccddeeff)",
        "{0x00112233,0x4455,0x6677,{0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff}}",
        "{0X00112233,0X4455,0X6677,{0X88,0X99,0XAA,0XBB,0XCC,0XDD,0XEE,0XFF}}",
        "  00112233-4455-6677-8899-aabbccddeeff  ",
        "{ 0x00112233, 0x4455, 0x6677, { 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff } }",
    };
    for (const StringView form : Forms)
    {
        const String json = "{\"$guid\":\"" + String{form} + "\"}";
        const auto parsed = binjson2::parseJson(json);
        BINJSON2_REQUIRE_MSG(parsed.has_value(), json);
        const auto guid = parsed->asGuid();
        BINJSON2_REQUIRE(guid.has_value());
        BINJSON2_CHECK_MSG(*guid == expected, json);
    }

    // The X form allows one to eight hex digits per field.
    const auto shortX =
        binjson2::parseJson("{\"$guid\":\"{0x1,0x2,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0xb}}\"}");
    BINJSON2_REQUIRE(shortX.has_value());
    const auto shortGuid = shortX->asGuid();
    BINJSON2_REQUIRE(shortGuid.has_value());
    const std::array<Byte, 16> shortBytes{0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x03, 0x00,
                                          0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B};
    BINJSON2_CHECK(*shortGuid == Guid::fromBytes(Bytes{shortBytes.data(), shortBytes.size()}));

    // The X form accepts any number of leading zero hex digits as long as the field value
    // fits; only a value that exceeds the field width is rejected (qa-parity F4).
    {
        const auto zeroX = binjson2::parseJson(
            "{\"$guid\":\"{0x000112233,0x4455,0x6677,"
            "{0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff}}\"}");
        BINJSON2_REQUIRE(zeroX.has_value());
        BINJSON2_CHECK(zeroX->asGuid().has_value() && *zeroX->asGuid() == expected);

        const auto zeroFields = binjson2::parseJson(
            "{\"$guid\":\"{0x1,0x00002,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0xb}}\"}");
        BINJSON2_REQUIRE(zeroFields.has_value());
        BINJSON2_CHECK(zeroFields->asGuid().has_value() &&
                       *zeroFields->asGuid() ==
                           Guid::fromBytes(Bytes{shortBytes.data(), shortBytes.size()}));

        const auto zeroTail = binjson2::parseJson(
            "{\"$guid\":\"{0x1,0x2,0x3,{0x0004,0x0005,0x0006,0x0007,0x0008,0x0009,0x000a,"
            "0x000000000ff}}\"}");
        BINJSON2_REQUIRE(zeroTail.has_value());
        const std::array<Byte, 16> tailBytes{0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x03, 0x00,
                                             0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0xFF};
        BINJSON2_CHECK(zeroTail->asGuid().has_value() &&
                       *zeroTail->asGuid() ==
                           Guid::fromBytes(Bytes{tailBytes.data(), tailBytes.size()}));
    }

    // C# accepts spaces between "0x" and the digits, and around the X tokens (R2).
    {
        const auto spacedX = binjson2::parseJson(
            "{\"$guid\":\"{0x 1,0x2,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0xb}}\"}");
        BINJSON2_REQUIRE(spacedX.has_value());
        BINJSON2_CHECK(spacedX->asGuid().has_value() &&
                       *spacedX->asGuid() ==
                           Guid::fromBytes(Bytes{shortBytes.data(), shortBytes.size()}));

        const auto paddedX = binjson2::parseJson(
            "{\"$guid\":\"{ 0x 0001 , 0x 2 , 0x 3 , "
            "{ 0x 4 , 0x 5 , 0x 6 , 0x 7 , 0x 8 , 0x 9 , 0x a , 0x b } }\"}");
        BINJSON2_REQUIRE(paddedX.has_value());
        BINJSON2_CHECK(paddedX->asGuid().has_value() &&
                       *paddedX->asGuid() ==
                           Guid::fromBytes(Bytes{shortBytes.data(), shortBytes.size()}));

        // Whitespace (a tab here, through a JSON escape) is accepted inside the X form.
        const auto tabX = binjson2::parseJson(
            "{\"$guid\":\"{0x\\t1,0x2,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0xb}}\"}");
        BINJSON2_REQUIRE(tabX.has_value());
        BINJSON2_CHECK(tabX->asGuid().has_value() &&
                       *tabX->asGuid() ==
                           Guid::fromBytes(Bytes{shortBytes.data(), shortBytes.size()}));
    }

    // ASCII whitespace is allowed between the X tokens and between hex digits (R4).
    {
        const auto expectBytes = [](StringView json, std::span<const Byte> bytes) {
            const auto parsed = binjson2::parseJson(json);
            BINJSON2_REQUIRE_MSG(parsed.has_value(), json);
            const auto guid = parsed->asGuid();
            BINJSON2_REQUIRE(guid.has_value());
            BINJSON2_CHECK_MSG(*guid == Guid::fromBytes(bytes), json);
        };

        const std::array<Byte, 16> first12{0x12, 0x00, 0x00, 0x00, 0x02, 0x00, 0x03, 0x00,
                                           0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B};
        const std::array<Byte, 16> first01{0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x03, 0x00,
                                           0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B};
        const std::array<Byte, 16> tail12{0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x03, 0x00,
                                          0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x12};
        const std::array<Byte, 16> firstBig{0x78, 0x56, 0x34, 0x12, 0x02, 0x00, 0x03, 0x00,
                                            0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B};
        const std::array<Byte, 16> firstFF{0xFF, 0x00, 0x00, 0x00, 0x02, 0x00, 0x03, 0x00,
                                           0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B};

        expectBytes("{\"$guid\":\"{0x1 2,0x2,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0xb}}\"}",
                    Bytes{first12.data(), first12.size()});
        expectBytes("{\"$guid\":\"{0x 1 2,0x2,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0xb}}\"}",
                    Bytes{first12.data(), first12.size()});
        // A newline or tab between digits arrives through the JSON escape.
        expectBytes("{\"$guid\":\"{0x1\\n2,0x2,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0xb}}\"}",
                    Bytes{first12.data(), first12.size()});
        expectBytes("{\"$guid\":\"{0x1\\t2,0x2,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0xb}}\"}",
                    Bytes{first12.data(), first12.size()});
        expectBytes("{\"$guid\":\"{0 x1,0x2,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0xb}}\"}",
                    Bytes{first01.data(), first01.size()});
        expectBytes("{\"$guid\":\"{0x1,0x2,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0x1 2}}\"}",
                    Bytes{tail12.data(), tail12.size()});
        expectBytes(
            "{\"$guid\":\"{0x12 34 56 78,0x2,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0xb}}\"}",
            Bytes{firstBig.data(), firstBig.size()});
        expectBytes(
            "{\"$guid\":\"{0x1 2 3 4 5 6 7 8,0x2,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0xb}}\"}",
            Bytes{firstBig.data(), firstBig.size()});
        expectBytes(
            "{\"$guid\":\"{0x 0000 00f f,0x2,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0xb}}\"}",
            Bytes{firstFF.data(), firstFF.size()});

        // Whitespace does not widen a field: the bounded accumulation still rejects.
        expectJsonError("{\"$guid\":\"{0x1,0x2,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0x12 34}}\"}",
                        ErrorCode::JsonSyntax, "whitespace does not widen a byte field");
        expectJsonError(
            "{\"$guid\":\"{0x1 2 3 4 5 6 7 8 9,0x2,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0xb}}\"}",
            ErrorCode::JsonSyntax, "whitespace does not widen the first field");
    }

    // A value that does not fit the field is rejected, and B/P allow no inner whitespace.
    expectJsonError("{\"$guid\":\"{0x100000001,0x2,0x3,{0x4,0x5,0x6,0x7,0x8,0x9,0xa,0xb}}\"}",
                    ErrorCode::JsonSyntax, "X field over 32 bits");
    expectJsonError("{\"$guid\":\"{0x1,0x2,0x3,{0x100,0x5,0x6,0x7,0x8,0x9,0xa,0xb}}\"}",
                    ErrorCode::JsonSyntax, "X byte over 8 bits");
    expectJsonError("{\"$guid\":\"{ 00112233-4455-6677-8899-aabbccddeeff }\"}",
                    ErrorCode::JsonSyntax, "space inside the B form");
    expectJsonError("{\"$guid\":\"(00112233-4455-6677-8899-aabbccddeeff )\"}",
                    ErrorCode::JsonSyntax, "space inside the P form");

    // Lower-case D is the writer's only form.
    BINJSON2_CHECK(binjson2::serializeJson(Value::guid(expected)) ==
                   "{\"$guid\":\"00112233-4455-6677-8899-aabbccddeeff\"}");

    // Every 16-byte value survives text -> bytes -> text.
    for (UInt64 seed = 0; seed < 64; ++seed)
    {
        std::array<Byte, 16> bytes{};
        UInt64 state = seed * 0x9E3779B97F4A7C15ULL + 7;
        for (Byte& item : bytes)
        {
            state = state * 6364136223846793005ULL + 1442695040888963407ULL;
            item = static_cast<Byte>(state >> 56);
        }
        const Guid guid = Guid::fromBytes(Bytes{bytes.data(), bytes.size()});
        const String json = binjson2::serializeJson(Value::guid(guid));
        const auto parsed = binjson2::parseJson(json);
        BINJSON2_REQUIRE(parsed.has_value());
        const auto back = parsed->asGuid();
        BINJSON2_REQUIRE(back.has_value());
        BINJSON2_CHECK(*back == guid);
    }

    expectJsonError("{\"$guid\":\"00112233-4455-6677-8899-aabbccddee\"}", ErrorCode::JsonSyntax,
                    "short guid");
    expectJsonError("{\"$guid\":\"00112233-4455-6677-8899-aabbccddeez\"}", ErrorCode::JsonSyntax,
                    "bad hex guid");
}

BINJSON2_TEST(text_json_timestamps)
{
    const auto checkText = [](Int64 milliseconds, StringView expected) {
        BINJSON2_CHECK_MSG(binjson2::serializeJson(Value::timestamp(milliseconds)) == expected,
                           "timestamp text: " + std::to_string(milliseconds));
    };

    checkText(0, "{\"$time\":\"1970-01-01T00:00:00.000Z\"}");
    checkText(-1, "{\"$time\":\"1969-12-31T23:59:59.999Z\"}");
    checkText(1793440800000, "{\"$time\":\"2026-10-31T10:00:00.000Z\"}");
    checkText(-62135596800000, "{\"$time\":\"0001-01-01T00:00:00.000Z\"}");
    checkText(253402300799999, "{\"$time\":\"9999-12-31T23:59:59.999Z\"}");
    checkText(-62135596800001, "{\"$time\":-62135596800001}");
    checkText(253402300800000, "{\"$time\":253402300800000}");
    checkText(std::numeric_limits<Int64>::min(),
              "{\"$time\":-9223372036854775808}");
    checkText(std::numeric_limits<Int64>::max(), "{\"$time\":9223372036854775807}");

    const auto parse = [](StringView json) {
        return binjson2::parseJson(json);
    };
    {
        const auto parsed = parse("{\"$time\":\"2026-10-31T10:00:00.123456789Z\"}");
        BINJSON2_REQUIRE(parsed.has_value());
        BINJSON2_CHECK(parsed->asTimestamp().has_value());
        BINJSON2_CHECK(*parsed->asTimestamp() == 1793440800123);
    }
    {
        const auto parsed = parse("{\"$time\":\"2026-10-31T10:00:00+02:00\"}");
        BINJSON2_REQUIRE(parsed.has_value());
        BINJSON2_CHECK(*parsed->asTimestamp() == 1793433600000);
    }
    {
        const auto parsed = parse("{\"$time\":\"2026-10-31T10:00:00-02:00\"}");
        BINJSON2_REQUIRE(parsed.has_value());
        BINJSON2_CHECK(*parsed->asTimestamp() == 1793448000000);
    }
    {
        // The C# DateTime parser accepts a date alone and a space separator; the port accepts
        // the ISO subset documented in ADR 0009.
        const auto parsed = parse("{\"$time\":\"2026-10-31\"}");
        BINJSON2_REQUIRE(parsed.has_value());
        BINJSON2_CHECK(*parsed->asTimestamp() == 1793404800000);
        const auto spaced = parse("{\"$time\":\"2026-10-31 10:00:00\"}");
        BINJSON2_REQUIRE(spaced.has_value());
        BINJSON2_CHECK(*spaced->asTimestamp() == 1793440800000);
    }
    {
        // The fraction is rounded to ticks and then floored to milliseconds (BJTime), so
        // 1969-12-31T23:59:59.9999Z (999.9 ms) is -1.
        const auto parsed = parse("{\"$time\":\"1969-12-31T23:59:59.9999Z\"}");
        BINJSON2_REQUIRE(parsed.has_value());
        BINJSON2_CHECK(*parsed->asTimestamp() == -1);
    }
    {
        const auto parsed = parse("{\"$time\":-9223372036854775808}");
        BINJSON2_REQUIRE(parsed.has_value());
        BINJSON2_CHECK(*parsed->asTimestamp() == std::numeric_limits<Int64>::min());
    }

    // Fractional seconds are rounded to ticks (seven digits, half up on the eighth) and then
    // floored to milliseconds, matching DateTime.TryParse + BJTime (qa-parity F1).
    {
        const auto accept = [](StringView json, Int64 expected) {
            const auto parsed = binjson2::parseJson(json);
            BINJSON2_REQUIRE_MSG(parsed.has_value(), json);
            BINJSON2_CHECK_MSG(*parsed->asTimestamp() == expected, json);
        };

        accept("{\"$time\":\"2026-10-31T10:00:00.99999995Z\"}", 1793440801000);
        accept("{\"$time\":\"2026-10-31T10:00:00.00099995Z\"}", 1793440800001);
        accept("{\"$time\":\"2026-10-31T10:00:00.999999949Z\"}", 1793440800999);
        accept("{\"$time\":\"2026-10-31T10:00:00.999999950Z\"}", 1793440801000);
        accept("{\"$time\":\"2026-10-31T10:00:00.000000050Z\"}", 1793440800000);
        accept("{\"$time\":\"2026-10-31T10:00:00.5Z\"}", 1793440800500);
        accept("{\"$time\":\"2026-10-31T10:00:00.05Z\"}", 1793440800050);
        accept("{\"$time\":\"2026-10-31T10:00:00.005Z\"}", 1793440800005);

        // Time fields are exactly two digits; the date fields stay one or two (F2).
        accept("{\"$time\":\"2026-1-1T01:02:03Z\"}", 1767229323000);

        // The offset is at most ±14:00, with one- or two-digit fields (F3, F6).
        accept("{\"$time\":\"2026-10-31T10:00:00+14:00\"}", 1793390400000);
        accept("{\"$time\":\"2026-10-31T10:00:00-14:00\"}", 1793491200000);
        accept("{\"$time\":\"2026-10-31T10:00:00+02:0\"}", 1793433600000);
        accept("{\"$time\":\"2026-10-31T10:00:00+2:0\"}", 1793433600000);
        accept("{\"$time\":\"2026-10-31T10:00:00+0200\"}", 1793433600000);
        // No colon: .NET reads a three/four-digit token as HHMM.
        accept("{\"$time\":\"2026-10-31T10:00:00+020\"}", 1793439600000);
        accept("{\"$time\":\"2026-10-31T10:00:00+123\"}", 1793435820000);
        accept("{\"$time\":\"2026-10-31T10:00:00+200\"}", 1793433600000);
    }

    expectJsonError("{\"$time\":\"2026-10-31T1:02:03Z\"}", ErrorCode::JsonSyntax,
                    "one-digit hour");
    expectJsonError("{\"$time\":\"2026-10-31T01:2:03Z\"}", ErrorCode::JsonSyntax,
                    "one-digit minute");
    expectJsonError("{\"$time\":\"2026-10-31T01:02:3Z\"}", ErrorCode::JsonSyntax,
                    "one-digit second");
    expectJsonError("{\"$time\":\"2026-1-1T1:2:3Z\"}", ErrorCode::JsonSyntax,
                    "one-digit time fields");
    expectJsonError("{\"$time\":\"2026-10-31T10:00:00+14:01\"}", ErrorCode::JsonSyntax,
                    "offset over 14:00");
    expectJsonError("{\"$time\":\"2026-10-31T10:00:00+15:00\"}", ErrorCode::JsonSyntax,
                    "offset 15 hours");
    expectJsonError("{\"$time\":\"2026-10-31T10:00:00+23:59\"}", ErrorCode::JsonSyntax,
                    "offset 23:59");

    // A fraction follows the seconds; C# rejects one after minutes only (R1).
    expectJsonError("{\"$time\":\"2026-10-31T10:00.5Z\"}", ErrorCode::JsonSyntax,
                    "fraction without seconds");
    expectJsonError("{\"$time\":\"2026-10-31T10:00.5\"}", ErrorCode::JsonSyntax,
                    "fraction without seconds and without a zone");
    expectJsonError("{\"$time\":\"2026-10-31T10:00.5+02:00\"}", ErrorCode::JsonSyntax,
                    "fraction without seconds with an offset");
    expectJsonError("{\"$time\":\"2026-10-31 10:00.5Z\"}", ErrorCode::JsonSyntax,
                    "fraction without seconds after a space separator");

    // A positive offset that takes the UTC instant before year 1 is rejected; .NET wraps it
    // (Q-013). The writer never emits such a value (R3).
    expectJsonError("{\"$time\":\"0001-01-01T00:00:00+00:01\"}", ErrorCode::JsonSyntax,
                    "UTC instant before year 1");

    // Outside the .NET year range and malformed strings are syntax errors.
    expectJsonError("{\"$time\":\"0000-01-01T00:00:00Z\"}", ErrorCode::JsonSyntax, "year zero");
    expectJsonError("{\"$time\":\"10000-01-01T00:00:00Z\"}", ErrorCode::JsonSyntax, "year 10000");
    expectJsonError("{\"$time\":\"2026-02-30T00:00:00Z\"}", ErrorCode::JsonSyntax, "bad day");
    expectJsonError("{\"$time\":1.5}", ErrorCode::JsonSyntax, "fractional milliseconds");

    // Every timestamp value survives JSON -> value -> JSON.
    for (const Int64 milliseconds :
         {std::numeric_limits<Int64>::min(), Int64{-62135596800001}, Int64{-62135596800000},
          Int64{-1}, Int64{0}, Int64{1}, Int64{1793440800123},
          Int64{253402300799999}, Int64{253402300800000},
          std::numeric_limits<Int64>::max()})
    {
        const String json = binjson2::serializeJson(Value::timestamp(milliseconds));
        const auto parsed = parse(json);
        BINJSON2_REQUIRE_MSG(parsed.has_value(), json);
        BINJSON2_REQUIRE(parsed->asTimestamp().has_value());
        BINJSON2_CHECK(*parsed->asTimestamp() == milliseconds);
        BINJSON2_CHECK(binjson2::serializeJson(*parsed) == json);
    }
}

// ---------------------------------------------------------------------------- typed arrays

BINJSON2_TEST(text_json_typed_arrays)
{
    const auto roundTrip = [](const TypedArray& array, StringView expected) {
        const Value value = Value::typedArray(std::make_shared<TypedArray>(array));
        const String json = binjson2::serializeJson(value);
        BINJSON2_CHECK_MSG(json == expected, json);
        const auto parsed = binjson2::parseJson(json);
        BINJSON2_REQUIRE_MSG(parsed.has_value(), json);
        BINJSON2_CHECK_MSG(*parsed == value, json);
        const ByteVector bytes = binjson2::encodeValue(value);
        const ByteVector again = binjson2::encodeValue(*parsed);
        BINJSON2_CHECK(again == bytes);
    };

    const std::array<bool, 2> bools{true, false};
    roundTrip(TypedArray::fromBools(std::span<const bool>{bools.data(), bools.size()}),
              "{\"$arr\":{\"t\":\"bool\",\"v\":[true,false]}}");

    const std::array<Int32, 2> ints{4, -5};
    roundTrip(TypedArray::fromInt32(std::span<const Int32>{ints.data(), ints.size()}),
              "{\"$arr\":{\"t\":\"int\",\"v\":[4,-5]}}");

    const std::array<Float32, 2> singles{1.5f, -0.0f};
    roundTrip(TypedArray::fromFloat32(std::span<const Float32>{singles.data(), singles.size()}),
              "{\"$arr\":{\"t\":\"float32\",\"v\":[1.5,-0.0]}}");

    const std::array<Float64, 1> doubles{0.1};
    roundTrip(TypedArray::fromFloat64(std::span<const Float64>{doubles.data(), doubles.size()}),
              "{\"$arr\":{\"t\":\"float64\",\"v\":[0.1]}}");

    const std::array<StringView, 2> texts{"one", "two"};
    roundTrip(TypedArray::fromStrings(std::span<const StringView>{texts.data(), texts.size()}),
              "{\"$arr\":{\"t\":\"string\",\"v\":[\"one\",\"two\"]}}");

    const std::array<Byte, 16> guidBytes{0x33, 0x22, 0x11, 0x00, 0x55, 0x44, 0x77, 0x66,
                                         0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    const Guid guid = Guid::fromBytes(Bytes{guidBytes.data(), guidBytes.size()});
    const std::array<Guid, 1> guids{guid};
    roundTrip(TypedArray::fromGuids(std::span<const Guid>{guids.data(), guids.size()}),
              "{\"$arr\":{\"t\":\"guid\",\"v\":[\"00112233-4455-6677-8899-aabbccddeeff\"]}}");

    roundTrip(TypedArray::fromInt64(std::vector<Int64>{}), "{\"$arr\":{\"t\":\"int\",\"v\":[]}}");

    // Without tagged forms a typed array is a plain JSON array (lossy, like C#).
    const std::array<Int32, 2> plainInts{1, 2};
    const TypedArray plainArray =
        TypedArray::fromInt32(std::span<const Int32>{plainInts.data(), plainInts.size()});
    BINJSON2_CHECK(binjson2::serializeJson(
                       Value::typedArray(std::make_shared<TypedArray>(plainArray)),
                       JsonOptions{}.withTaggedExtendedTypes(false)) == "[1,2]");

    // The spec object fields may come in either order.
    {
        const auto reversed = binjson2::parseJson("{\"$arr\":{\"v\":[1,2],\"t\":\"int\"}}");
        BINJSON2_REQUIRE(reversed.has_value());
        const auto array = reversed->asTypedArray();
        BINJSON2_REQUIRE(array.has_value());
        BINJSON2_CHECK((*array)->elementType() == ElementType::Int);
        BINJSON2_CHECK((*array)->size() == 2);
    }

    // $arr errors, all reported at the tag.
    expectJsonError("{\"$arr\":{\"t\":\"int\",\"v\":[1,2.5]}}", ErrorCode::JsonSyntax,
                    "int element that is a float");
    expectJsonError("{\"$arr\":{\"t\":\"int\",\"v\":[18446744073709551615]}}",
                    ErrorCode::NumberOutOfRange, "int element too big");
    expectJsonError("{\"$arr\":{\"t\":\"bool\",\"v\":[1]}}", ErrorCode::JsonSyntax,
                    "bool element that is a number");
    expectJsonError("{\"$arr\":{\"t\":\"guid\",\"v\":[\"nope\"]}}", ErrorCode::JsonSyntax,
                    "guid element");
    expectJsonError("{\"$arr\":{\"t\":\"int\",\"v\":[],\"x\":1}}", ErrorCode::JsonSyntax,
                    "$arr with an extra field");
    expectJsonError("{\"$arr\":{\"t\":\"int\"}}", ErrorCode::JsonSyntax, "$arr without v");
    expectJsonError("{\"$arr\":[]}", ErrorCode::JsonSyntax, "$arr that is an array");

    // A guid element written as a tagged guid is accepted (the C# element rule).
    const auto taggedGuid = binjson2::parseJson(
        "{\"$arr\":{\"t\":\"guid\",\"v\":[{\"$guid\":\"00112233-4455-6677-8899-aabbccddeeff\"}]}}");
    BINJSON2_REQUIRE(taggedGuid.has_value());
    const auto typed = taggedGuid->asTypedArray();
    BINJSON2_REQUIRE(typed.has_value());
    BINJSON2_CHECK((*typed)->guidValues().has_value());
}

// ---------------------------------------------------------------------------- registered types

BINJSON2_TEST(text_json_base64)
{
    // Whitespace is ignored like Convert.FromBase64String (space, tab, CR, LF).
    const auto spaced = binjson2::parseJson("{\"$bin\":\" A Q I D \"}");
    BINJSON2_REQUIRE(spaced.has_value());
    const auto spacedBytes = spaced->asBinary();
    BINJSON2_REQUIRE(spacedBytes.has_value());
    const std::array<Byte, 3> expected{1, 2, 3};
    BINJSON2_CHECK(sameBytes(*spacedBytes, Bytes{expected.data(), expected.size()}));

    const auto tabbed = binjson2::parseJson("{\"$bin\":\"AQ\\tID\"}");
    BINJSON2_REQUIRE(tabbed.has_value());
    BINJSON2_CHECK(sameBytes(*tabbed->asBinary(), Bytes{expected.data(), expected.size()}));

    // Padding must be in the right place with the right count, but the reference runtime
    // (.NET 8, which the C# tests run on) does not check the unused bits: "AB==" is 0x00.
    const auto lenient = binjson2::parseJson("{\"$bin\":\"AB==\"}");
    BINJSON2_REQUIRE(lenient.has_value());
    const auto lenientBytes = lenient->asBinary();
    BINJSON2_REQUIRE(lenientBytes.has_value());
    BINJSON2_CHECK(lenientBytes->size() == 1);
    BINJSON2_CHECK((*lenientBytes)[0] == 0);

    expectJsonError("{\"$bin\":\"A===\"}", ErrorCode::JsonSyntax, "three padding characters");
    expectJsonError("{\"$bin\":\"AQI\"}", ErrorCode::JsonSyntax, "missing padding");
    expectJsonError("{\"$bin\":\"AQID====\"}", ErrorCode::JsonSyntax, "excess padding");
    expectJsonError("{\"$bin\":\"=AQ=\"}", ErrorCode::JsonSyntax, "padding first");
    expectJsonError("{\"$bin\":\"A_==\"}", ErrorCode::JsonSyntax, "non-alphabet character");
    expectJsonError("{\"$bin\":\"AQ==\\f\"}", ErrorCode::JsonSyntax, "form feed is not ignored");

    const auto one = binjson2::parseJson("{\"$bin\":\"AQ==\"}");
    BINJSON2_REQUIRE(one.has_value());
    BINJSON2_CHECK(one->asBinary()->size() == 1);
    BINJSON2_CHECK((*one->asBinary())[0] == 1);
}

BINJSON2_TEST(text_json_registered_types)
{
    TypeRegistry registry;
    const RegisteredType& point = registry.registerStruct(1, "pt3", pointLayout());
    registry.registerStruct(2, "small", StructLayout::create({{"a", FieldType::UInt8}}));
    const RegisteredType& extension = registry.registerExtension(3, "ext1");
    registry.seal();
    const JsonOptions withTypes = JsonOptions{}.withTypes(&registry);

    const ByteVector record = pointRecord(1.5f, -2.0f, 0.25f);
    const Value known =
        Value::structValue(std::make_shared<StructValue>(StructValue::fromRaw(1, asBytes(record),
                                                                              &point)));

    // The value carries its type: the known form is written even without options.types.
    const String knownJson = binjson2::serializeJson(known, withTypes);
    BINJSON2_CHECK_MSG(knownJson == "{\"$pt3\":{\"x\":1.5,\"y\":-2.0,\"z\":0.25}}", knownJson);
    BINJSON2_CHECK(binjson2::serializeJson(known) == knownJson);

    {
        const auto parsed = binjson2::parseJson(knownJson, {}, withTypes);
        BINJSON2_REQUIRE_MSG(parsed.has_value(), knownJson);
        const auto payload = parsed->asStruct();
        BINJSON2_REQUIRE(payload.has_value());
        BINJSON2_CHECK((*payload)->type() == &point);
        BINJSON2_CHECK(sameBytes((*payload)->data(), Bytes{record.data(), record.size()}));
    }
    {
        // An array with one value per field in order is also a struct payload.
        const auto parsed = binjson2::parseJson("{\"$pt3\":[1.5,-2.0,0.25]}", {}, withTypes);
        BINJSON2_REQUIRE_MSG(parsed.has_value(), "array struct payload");
        const auto payload = parsed->asStruct();
        BINJSON2_REQUIRE(payload.has_value());
        BINJSON2_CHECK(sameBytes((*payload)->data(), Bytes{record.data(), record.size()}));
    }
    {
        // Field errors are rewritten to the tag position (the C# ParseNamedType rule).
        const auto mismatch = binjson2::parseJson("{\"$pt3\":{\"x\":\"a\",\"y\":2,\"z\":3}}", {},
                                                  withTypes);
        BINJSON2_REQUIRE(!mismatch.has_value());
        BINJSON2_CHECK(mismatch.error().code() == ErrorCode::TypeMismatch);
        BINJSON2_CHECK(mismatch.error().offset() == 1);
        BINJSON2_CHECK(mismatch.error().line() == 1);
        BINJSON2_CHECK(mismatch.error().column() == 2);

        const auto range =
            binjson2::parseJson("{\"$small\":{\"a\":300}}", {}, withTypes);
        BINJSON2_REQUIRE(!range.has_value());
        BINJSON2_CHECK(range.error().code() == ErrorCode::NumberOutOfRange);
        BINJSON2_CHECK(range.error().offset() == 1);

        expectJsonError("{\"$pt3\":{\"x\":1,\"y\":2}}", ErrorCode::CustomTypeMismatch,
                        "struct with a missing field", {}, withTypes);
        expectJsonError("{\"$pt3\":{\"x\":1,\"y\":2,\"z\":3,\"w\":4}}",
                        ErrorCode::CustomTypeMismatch, "struct with an extra field", {},
                        withTypes);
        expectJsonError("{\"$pt3\":\"x\"}", ErrorCode::CustomTypeMismatch, "struct scalar", {},
                        withTypes);
    }

    // A known block.
    ByteVector records = pointRecord(1.0f, 2.0f, 3.0f);
    const ByteVector second = pointRecord(4.0f, 5.0f, 6.0f);
    records.insert(records.end(), second.begin(), second.end());
    const Value knownBlock = Value::block(std::make_shared<Block>(
        Block::fromRaw(1, 12, 2, asBytes(records), &point)));
    const String blockJson = binjson2::serializeJson(knownBlock, withTypes);
    BINJSON2_CHECK_MSG(
        blockJson ==
            "{\"$pt3[]\":[{\"x\":1.0,\"y\":2.0,\"z\":3.0},{\"x\":4.0,\"y\":5.0,\"z\":6.0}]}",
        blockJson);
    {
        const auto parsed = binjson2::parseJson(blockJson, {}, withTypes);
        BINJSON2_REQUIRE_MSG(parsed.has_value(), blockJson);
        const auto payload = parsed->asBlock();
        BINJSON2_REQUIRE(payload.has_value());
        BINJSON2_CHECK((*payload)->type() == &point);
        BINJSON2_CHECK((*payload)->count() == 2);
        BINJSON2_CHECK(binjson2::encodeValue(*parsed, WriterOptions{}.withTypes(&registry)) ==
                       binjson2::encodeValue(knownBlock, WriterOptions{}.withTypes(&registry)));
    }

    // A known extension without a converter shows its raw payload.
    const std::array<Byte, 3> payload{1, 2, 3};
    const Value knownExtension = Value::extension(std::make_shared<Extension>(
        Extension::fromRaw(3, Bytes{payload.data(), payload.size()}, &extension)));
    const String extensionJson = binjson2::serializeJson(knownExtension, withTypes);
    BINJSON2_CHECK_MSG(extensionJson == "{\"$ext1\":{\"$bin\":\"AQID\"}}", extensionJson);
    {
        const auto parsed = binjson2::parseJson(extensionJson, {}, withTypes);
        BINJSON2_REQUIRE(parsed.has_value());
        const auto parsedExtension = parsed->asExtension();
        BINJSON2_REQUIRE(parsedExtension.has_value());
        BINJSON2_CHECK((*parsedExtension)->type() == &extension);
        BINJSON2_CHECK(sameBytes((*parsedExtension)->payload(),
                                 Bytes{payload.data(), payload.size()}));
    }
    expectJsonError("{\"$ext1\":\"AQID\"}", ErrorCode::JsonSyntax,
                    "extension payload that is not binary", {}, withTypes);

    // Raw forms without a registry.
    const Value opaqueStruct = Value::structValue(
        std::make_shared<StructValue>(StructValue::fromRaw(1, asBytes(record), nullptr)));
    const String rawStructJson = binjson2::serializeJson(opaqueStruct);
    BINJSON2_CHECK_MSG(rawStructJson.find("\"$struct\"") != String::npos, rawStructJson);
    {
        const auto parsed = binjson2::parseJson(rawStructJson);
        BINJSON2_REQUIRE(parsed.has_value());
        BINJSON2_CHECK(*parsed == opaqueStruct);
        BINJSON2_CHECK(binjson2::encodeValue(*parsed) == binjson2::encodeValue(opaqueStruct));

        // With a matching registry the raw id is attached; a wrong size is a format error.
        const auto attached = binjson2::parseJson(rawStructJson, {}, withTypes);
        BINJSON2_REQUIRE(attached.has_value());
        const auto attachedStruct = attached->asStruct();
        BINJSON2_REQUIRE(attachedStruct.has_value());
        BINJSON2_CHECK((*attachedStruct)->type() == &point);

        const auto wrongSize =
            binjson2::parseJson("{\"$struct\":{\"id\":1,\"data\":\"AAAA\"}}", {}, withTypes);
        BINJSON2_REQUIRE(!wrongSize.has_value());
        BINJSON2_CHECK(wrongSize.error().code() == ErrorCode::StructSizeMismatch);
        BINJSON2_CHECK(wrongSize.error().offset() == 1);
    }

    const Value opaqueBlock = Value::block(std::make_shared<Block>(
        Block::fromRaw(7, 0, 2, Bytes{}, nullptr)));
    const String rawBlockJson = binjson2::serializeJson(opaqueBlock);
    BINJSON2_CHECK_MSG(
        rawBlockJson == "{\"$block\":{\"id\":7,\"size\":0,\"count\":2,\"data\":\"\"}}",
        rawBlockJson);
    {
        const auto parsed = binjson2::parseJson(rawBlockJson);
        BINJSON2_REQUIRE(parsed.has_value());
        BINJSON2_CHECK(*parsed == opaqueBlock);
    }
    expectJsonError("{\"$block\":{\"id\":7,\"size\":0,\"data\":\"\"}}", ErrorCode::JsonSyntax,
                    "zero-size block without count");
    expectJsonError("{\"$block\":{\"id\":1,\"size\":4,\"data\":\"AAAAAA==\"}}",
                    ErrorCode::StructSizeMismatch, "block with the wrong record size", {},
                    withTypes);

    const Value opaqueExtension = Value::extension(std::make_shared<Extension>(
        Extension::fromRaw(9, Bytes{payload.data(), payload.size()}, nullptr)));
    const String rawExtensionJson = binjson2::serializeJson(opaqueExtension);
    BINJSON2_CHECK_MSG(rawExtensionJson == "{\"$ext\":{\"id\":9,\"data\":\"AQID\"}}",
                       rawExtensionJson);
    {
        const auto parsed = binjson2::parseJson(rawExtensionJson);
        BINJSON2_REQUIRE(parsed.has_value());
        BINJSON2_CHECK(*parsed == opaqueExtension);
    }

    expectJsonError("{\"$pt3\":{}}", ErrorCode::JsonSyntax, "unknown name without a registry");
    expectJsonError("{\"$pt3[]\":{}}", ErrorCode::JsonSyntax,
                    "block payload that is not an array", {}, withTypes);
}

// ---------------------------------------------------------------------------- vectors

BINJSON2_TEST(text_json_vectors_round_trip)
{
    const test_support::VectorSet set = test_support::loadVectorSet("values.json");
    const std::vector<ValueCase> cases = test_support::loadValueCases(set);

    TypeRegistry registry;
    test_support::registerVectorRegistry(registry, set);
    const JsonOptions withTypes = JsonOptions{}.withTypes(&registry);

    Size lossless = 0;
    Size lossy = 0;
    for (const ValueCase& testCase : cases)
    {
        const WriterOptions writerOptions = testCase.options.intern ? WriterOptions{true}
                                                                    : WriterOptions{};

        // Without a registry: structs, blocks and extensions use the raw forms.
        Reader plain{asBytes(testCase.expected)};
        auto value = binjson2::readValue(plain);
        if (!value || !plain.finish().has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": the DOM reader failed");
            continue;
        }
        const bool nonFinite = containsNonFinite(*value);

        Reader typedReader{asBytes(testCase.expected), ReadLimits{}, 0, &registry};
        auto typedValue = binjson2::readValue(typedReader);
        if (!typedValue || !typedReader.finish().has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": the registry reader failed");
            continue;
        }

        if (nonFinite)
        {
            // Section 13: NaN and infinities have no JSON form. The documented options are
            // lossy; check they are what the spec says instead of pretending a round-trip.
            ++lossy;
            const String asString =
                binjson2::serializeJson(*value, JsonOptions{}.withNonFinite(NonFinite::AsString));
            const String asNull =
                binjson2::serializeJson(*value, JsonOptions{}.withNonFinite(NonFinite::AsNull));
            BINJSON2_CHECK_MSG(asString == "\"NaN\"", testCase.name + ": " + asString);
            BINJSON2_CHECK_MSG(asNull == "null", testCase.name + ": " + asNull);
            continue;
        }

        const String json = binjson2::serializeJson(*value);
        const auto back = binjson2::parseJson(json);
        if (!back.has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": parse failed: " +
                                          std::string{back.error().to_string()} + "\n" + json);
            continue;
        }
        BINJSON2_CHECK_MSG(*back == *value, testCase.name + ": trees differ\n" + json);
        const ByteVector again = binjson2::encodeValue(*back, writerOptions);
        BINJSON2_CHECK_MSG(again == testCase.expected,
                           testCase.name + ": the plain pass produced other bytes\n" + json);

        // With the registry: known types use their named forms.
        const String typedJson = binjson2::serializeJson(*typedValue, withTypes);
        const auto typedBack = binjson2::parseJson(typedJson, {}, withTypes);
        if (!typedBack.has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": registry parse failed: " +
                                          std::string{typedBack.error().to_string()} + "\n" +
                                          typedJson);
            continue;
        }
        BINJSON2_CHECK_MSG(*typedBack == *typedValue,
                           testCase.name + ": registry trees differ\n" + typedJson);
        const ByteVector typedAgain = binjson2::encodeValue(
            *typedBack, writerOptions.withTypes(&registry));
        BINJSON2_CHECK_MSG(typedAgain == testCase.expected,
                           testCase.name + ": the registry pass produced other bytes\n" +
                               typedJson);
        ++lossless;
    }

    std::printf("values.json through text JSON: %zu/%zu lossless, %zu non-finite (lossy)\n",
                lossless, cases.size(), lossy);
    BINJSON2_CHECK_MSG(cases.size() == 55, "values.json should have 55 value cases");
    BINJSON2_CHECK_MSG(lossless == 54, "54 value cases must round-trip through text JSON");
    BINJSON2_CHECK_MSG(lossy == 1, "only f32_nan is non-finite in values.json");
}

BINJSON2_TEST(text_json_containers_round_trip)
{
    const test_support::VectorSet set = test_support::loadVectorSet("containers.json");
    const std::vector<ContainerCase> cases = test_support::loadContainerCases(set);

    TypeRegistry registry;
    test_support::registerVectorRegistry(registry, set);
    const JsonOptions withTypes = JsonOptions{}.withTypes(&registry);

    Size roots = 0;
    Size sections = 0;
    for (const ContainerCase& testCase : cases)
    {
        binjson2::IntegrityKey key;
        const binjson2::IntegrityKey* keyPointer = nullptr;
        if (testCase.hmacKey.has_value())
        {
            key = binjson2::IntegrityKey::fromBytes(asBytes(*testCase.hmacKey));
            keyPointer = &key;
        }

        auto document = binjson2::decodeContainer(asBytes(testCase.input), ReadLimits{},
                                                  keyPointer);
        if (!document.has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": decodeContainer failed: " +
                                          std::string{document.error().to_string()});
            continue;
        }

        const auto roundTrip = [&](const Value& value, Bytes expected, StringView what) {
            const String json = binjson2::serializeJson(value);
            const auto back = binjson2::parseJson(json);
            if (!back.has_value())
            {
                BINJSON2_CHECK_MSG(false, testCase.name + " " + String{what} +
                                              ": parse failed: " +
                                              std::string{back.error().to_string()});
                return;
            }
            BINJSON2_CHECK_MSG(*back == value,
                               testCase.name + " " + String{what} + ": trees differ");
            BINJSON2_CHECK_MSG((binjson2::encodeValue(*back) ==
                                ByteVector{expected.begin(), expected.end()}),
                               testCase.name + " " + String{what} + ": bytes differ");

            const String typedJson = binjson2::serializeJson(value, withTypes);
            const auto typedBack = binjson2::parseJson(typedJson, {}, withTypes);
            BINJSON2_CHECK_MSG(typedBack.has_value(),
                               testCase.name + " " + String{what} +
                                   ": the registry parse failed");
            if (typedBack.has_value())
            {
                BINJSON2_CHECK_MSG(
                    (binjson2::encodeValue(*typedBack, WriterOptions{}.withTypes(&registry)) ==
                     ByteVector{expected.begin(), expected.end()}),
                    testCase.name + " " + String{what} + ": the registry bytes differ");
            }
        };

        if (document->hasSections())
        {
            for (const binjson2::SectionInfo& section : document->sections())
            {
                const auto value = document->readSection(section.name);
                if (!value.has_value())
                {
                    BINJSON2_CHECK_MSG(false, testCase.name + "/" + section.name +
                                                  ": readSection failed");
                    continue;
                }
                roundTrip(*value, document->sectionValue(section.name), section.name);
                ++sections;
            }
            continue;
        }

        const auto value = document->readRoot();
        if (!value.has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": readRoot failed");
            continue;
        }
        roundTrip(*value, document->body(), testCase.name);
        ++roots;
    }

    std::printf("containers.json through text JSON: %zu roots, %zu sections\n", roots, sections);
    BINJSON2_CHECK_MSG(roots == 4, "containers.json should have four root documents");
    BINJSON2_CHECK_MSG(sections == 4, "containers.json should have four sections");
}

} // namespace

int main()
{
    return test_support::runAll();
}

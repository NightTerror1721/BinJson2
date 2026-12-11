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
#include <binjson2/container/container.hpp>
#include <binjson2/container/document.hpp>
#include <binjson2/container/integrity_key.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/io/writer.hpp>
#include <binjson2/types/registry.hpp>
#include <binjson2/types/struct_layout.hpp>

#include <internal/little_endian.hpp>

#include "support/conformance_cases.hpp"
#include "support/test_support.hpp"
#include "support/vectors.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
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
using binjson2::Guid;
using binjson2::Int32;
using binjson2::Int64;
using binjson2::LimitKind;
using binjson2::MutableBytes;
using binjson2::NumberKind;
using binjson2::Object;
using binjson2::ReadLimits;
using binjson2::Reader;
using binjson2::RegisteredType;
using binjson2::Result;
using binjson2::Size;
using binjson2::StringView;
using binjson2::StructLayout;
using binjson2::StructValue;
using binjson2::TypeRegistry;
using binjson2::TypedArray;
using binjson2::UInt32;
using binjson2::UInt64;
using binjson2::Value;
using binjson2::Writer;
using binjson2::WriterOptions;
using test_support::ContainerCase;
using test_support::InvalidCase;
using test_support::RootKind;
using test_support::ValueCase;

[[nodiscard]] Bytes asBytes(const ByteVector& data) noexcept
{
    return Bytes{data.data(), data.size()};
}

[[nodiscard]] ByteVector toVector(Bytes data)
{
    ByteVector copy;
    if (!data.empty())
    {
        copy.assign(data.begin(), data.end());
    }
    return copy;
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

[[nodiscard]] Value intValue(Int64 value)
{
    return Value::int64(value);
}

// ---------------------------------------------------------------------------- vector scanning

struct KindCoverage final {
    bool null = false;
    bool boolean = false;
    bool integer = false;
    bool floatNumber = false;
    bool string = false;
    bool binary = false;
    bool array = false;
    bool object = false;
    bool typedArray = false;
    bool structValue = false;
    bool block = false;
    bool extension = false;
    bool guid = false;
    bool timestamp = false;
    bool negativeZero = false;
    bool nan = false;
    bool uint64Max = false;
    // One bit per typed-array element type, so the vector set proves every width is covered.
    binjson2::UInt8 typedElementMask = 0;
};

[[nodiscard]] constexpr binjson2::UInt8 typedElementBit(ElementType type) noexcept
{
    switch (type)
    {
        case ElementType::Bool: return 1u << 0;
        case ElementType::Int: return 1u << 1;
        case ElementType::Float32: return 1u << 2;
        case ElementType::Float64: return 1u << 3;
        case ElementType::String: return 1u << 4;
        case ElementType::Guid: return 1u << 5;
    }
    return 0;
}

[[nodiscard]] bool isNan32(UInt32 bits) noexcept
{
    return (bits & 0x7F800000u) == 0x7F800000u && (bits & 0x007FFFFFu) != 0;
}

[[nodiscard]] bool isNan64(UInt64 bits) noexcept
{
    return (bits & 0x7FF0000000000000ULL) == 0x7FF0000000000000ULL &&
           (bits & 0x000FFFFFFFFFFFFFULL) != 0;
}

void scanKinds(const Value& value, KindCoverage& coverage)
{
    switch (value.kind())
    {
        case Value::Kind::Null:
            coverage.null = true;
            return;
        case Value::Kind::Bool:
            coverage.boolean = true;
            return;
        case Value::Kind::Integer:
            coverage.integer = true;
            coverage.uint64Max =
                coverage.uint64Max ||
                (value.numberKind() == NumberKind::UInt64 &&
                 value.bits() == std::numeric_limits<UInt64>::max());
            return;
        case Value::Kind::Float:
            coverage.floatNumber = true;
            if (value.numberKind() == NumberKind::Float32)
            {
                coverage.negativeZero =
                    coverage.negativeZero ||
                    (static_cast<UInt32>(value.bits()) == 0x80000000u); // float32 -0
                coverage.nan = coverage.nan || isNan32(static_cast<UInt32>(value.bits()));
            }
            else
            {
                coverage.negativeZero =
                    coverage.negativeZero || (value.bits() == 0x8000000000000000ULL);
                coverage.nan = coverage.nan || isNan64(value.bits());
            }
            return;
        case Value::Kind::String:
            coverage.string = true;
            return;
        case Value::Kind::Binary:
            coverage.binary = true;
            return;
        case Value::Kind::Array:
        {
            coverage.array = true;
            const Array* array = *value.asArray();
            for (const Value& item : array->items())
            {
                scanKinds(item, coverage);
            }
            return;
        }
        case Value::Kind::Object:
        {
            coverage.object = true;
            const Object* object = *value.asObject();
            for (const Object::Field& field : object->fields())
            {
                scanKinds(field.value, coverage);
            }
            return;
        }
        case Value::Kind::TypedArray:
            coverage.typedArray = true;
            coverage.typedElementMask |= typedElementBit((*value.asTypedArray())->elementType());
            return;
        case Value::Kind::Struct:
            coverage.structValue = true;
            return;
        case Value::Kind::Block:
            coverage.block = true;
            return;
        case Value::Kind::Extension:
            coverage.extension = true;
            return;
        case Value::Kind::Guid:
            coverage.guid = true;
            return;
        case Value::Kind::Timestamp:
            coverage.timestamp = true;
            return;
    }
}

// ---------------------------------------------------------------------------- factories

BINJSON2_TEST(dom_scalars_and_accessors)
{
    const Value nullValue;
    BINJSON2_CHECK(nullValue.isNull());
    BINJSON2_CHECK(nullValue.kind() == Value::Kind::Null);
    BINJSON2_CHECK(Value::nullValue().isNull());
    const auto nullText = nullValue.asStringOrNull();
    BINJSON2_REQUIRE(nullText.has_value());
    BINJSON2_CHECK(!nullText->has_value());

    const Value boolean = Value::boolean(true);
    BINJSON2_CHECK(boolean.isBool());
    BINJSON2_REQUIRE(boolean.asBool().has_value());
    BINJSON2_CHECK(*boolean.asBool());
    bool outBool = false;
    BINJSON2_CHECK(boolean.tryGetBool(outBool) && outBool);

    const Value integer = Value::int64(300);
    BINJSON2_CHECK(integer.isInteger());
    BINJSON2_CHECK(integer.isNumber());
    BINJSON2_CHECK(integer.numberKind() == NumberKind::Int64);
    BINJSON2_REQUIRE(integer.asInt64().has_value());
    BINJSON2_CHECK(*integer.asInt64() == 300);
    BINJSON2_REQUIRE(integer.asInt32().has_value());
    BINJSON2_CHECK(*integer.asInt32() == 300);
    BINJSON2_REQUIRE(integer.asFloat64().has_value());
    BINJSON2_CHECK(*integer.asFloat64() == 300.0);
    BINJSON2_REQUIRE(integer.asFloat32().has_value());
    BINJSON2_CHECK(*integer.asFloat32() == 300.0f);
    BINJSON2_CHECK(!integer.asString().has_value());
    expectError(integer.asUInt8(), ErrorCode::NumberOutOfRange, "300 as a byte");
    expectError(integer.asString(), ErrorCode::TypeMismatch, "300 as a string");
    expectError(integer.asBool(), ErrorCode::TypeMismatch, "300 as a bool");

    Int32 outInt = 44;
    BINJSON2_CHECK(integer.tryGetInt32(outInt) && outInt == 300);
    UInt32 outUInt = 0;
    BINJSON2_CHECK(integer.tryGetUInt32(outUInt) && outUInt == 300);
    BINJSON2_CHECK(!Value::string("x").tryGetUInt32(outUInt));
    Int64 out64 = 0;
    BINJSON2_CHECK(integer.tryGetInt64(out64) && out64 == 300);

    // The integer range is one logical type over -2^63 .. 2^64-1.
    const Value big = Value::uint64(std::numeric_limits<UInt64>::max());
    BINJSON2_CHECK(big.numberKind() == NumberKind::UInt64);
    BINJSON2_REQUIRE(big.asUInt64().has_value());
    BINJSON2_CHECK(*big.asUInt64() == std::numeric_limits<UInt64>::max());
    BINJSON2_CHECK(big.bits() == std::numeric_limits<UInt64>::max());
    expectError(big.asInt64(), ErrorCode::NumberOutOfRange, "uint64 max as a long");
    BINJSON2_CHECK(!big.tryGetInt64(out64));
    const Value small = Value::uint64(5);
    BINJSON2_CHECK(small.numberKind() == NumberKind::Int64);
    BINJSON2_REQUIRE(small.asInt64().has_value());
    BINJSON2_CHECK(*small.asInt64() == 5);

    expectError(Value::int64(-1).asUInt64(), ErrorCode::NumberOutOfRange, "-1 as a ulong");
    BINJSON2_CHECK(Value::int64(std::numeric_limits<Int64>::min()).bits() ==
                   static_cast<UInt64>(std::numeric_limits<Int64>::min()));

    // Floats keep their width; a float is never an integer.
    const Value single = Value::float32(2.5f);
    BINJSON2_CHECK(single.isFloat());
    BINJSON2_CHECK(single.numberKind() == NumberKind::Float32);
    BINJSON2_REQUIRE(single.asFloat64().has_value());
    BINJSON2_CHECK(*single.asFloat64() == 2.5);
    BINJSON2_REQUIRE(single.asFloat32().has_value());
    BINJSON2_CHECK(*single.asFloat32() == 2.5f);
    expectError(single.asInt32(), ErrorCode::TypeMismatch, "float as an int");
    expectError(single.asInt64(), ErrorCode::TypeMismatch, "float as a long");
    Int32 floatInt = 44;
    BINJSON2_CHECK(!single.tryGetInt32(floatInt) && floatInt == 0);

    // Strings and the empty string.
    const Value text = Value::string("hello");
    BINJSON2_CHECK(text.isString());
    BINJSON2_REQUIRE(text.asString().has_value());
    BINJSON2_CHECK(*text.asString() == "hello");
    BINJSON2_REQUIRE(text.asStringOrNull().has_value());
    BINJSON2_CHECK(text.asStringOrNull()->has_value());
    BINJSON2_CHECK(Value::string(StringView{}).asString()->empty());

    // Binary is copied in.
    ByteVector source{1, 2, 3};
    const Value binary = Value::binary(asBytes(source));
    source[0] = 9;
    BINJSON2_REQUIRE(binary.asBinary().has_value());
    BINJSON2_CHECK((*binary.asBinary()).size() == 3);
    BINJSON2_CHECK((*binary.asBinary())[0] == 1);

    // Guid and timestamp.
    std::array<Byte, Guid::ByteCount> guidBytes{};
    for (Size index = 0; index < guidBytes.size(); ++index)
    {
        guidBytes[index] = static_cast<Byte>(index);
    }
    const Guid guid = Guid::fromBytes(Bytes{guidBytes.data(), guidBytes.size()});
    const Value guidValue = Value::guid(guid);
    BINJSON2_CHECK(guidValue.isGuid());
    BINJSON2_REQUIRE(guidValue.asGuid().has_value());
    BINJSON2_CHECK(*guidValue.asGuid() == guid);
    expectError(guidValue.asString(), ErrorCode::TypeMismatch, "guid as a string");

    const Value when = Value::timestamp(-123456789);
    BINJSON2_CHECK(when.isTimestamp());
    BINJSON2_REQUIRE(when.asTimestamp().has_value());
    BINJSON2_CHECK(*when.asTimestamp() == -123456789);

    // Null container factories.
    BINJSON2_CHECK(Value::array(std::shared_ptr<Array>{}).isNull());
    BINJSON2_CHECK(Value::object(std::shared_ptr<Object>{}).isNull());
    BINJSON2_CHECK(Value::typedArray(std::shared_ptr<TypedArray>{}).isNull());
    BINJSON2_CHECK(Value::array().isArray());
    BINJSON2_CHECK(Value::object().isObject());
}

BINJSON2_TEST(dom_ranged_accessors)
{
    const Value max8 = Value::int64(127);
    const Value min8 = Value::int64(-128);
    BINJSON2_REQUIRE(max8.asInt8().has_value());
    BINJSON2_CHECK(*max8.asInt8() == 127);
    BINJSON2_REQUIRE(min8.asInt8().has_value());
    BINJSON2_CHECK(*min8.asInt8() == -128);
    expectError(Value::int64(128).asInt8(), ErrorCode::NumberOutOfRange, "128 as an int8");
    expectError(Value::int64(-129).asInt8(), ErrorCode::NumberOutOfRange, "-129 as an int8");

    BINJSON2_REQUIRE(Value::int64(32767).asInt16().has_value());
    BINJSON2_CHECK(*Value::int64(32767).asInt16() == 32767);
    BINJSON2_CHECK(*Value::int64(-32768).asInt16() == -32768);
    expectError(Value::int64(32768).asInt16(), ErrorCode::NumberOutOfRange, "32768 as an int16");
    expectError(Value::int64(-32769).asInt16(), ErrorCode::NumberOutOfRange, "-32769");

    BINJSON2_REQUIRE(Value::int64(2147483647).asInt32().has_value());
    BINJSON2_CHECK(*Value::int64(2147483647).asInt32() == 2147483647);
    expectError(Value::int64(2147483648LL).asInt32(), ErrorCode::NumberOutOfRange,
                "2^31 as an int32");
    expectError(Value::int64(-2147483649LL).asInt32(), ErrorCode::NumberOutOfRange,
                "-2^31-1 as an int32");

    BINJSON2_REQUIRE(Value::int64(255).asUInt8().has_value());
    BINJSON2_CHECK(*Value::int64(255).asUInt8() == 255);
    expectError(Value::int64(256).asUInt8(), ErrorCode::NumberOutOfRange, "256 as a byte");
    expectError(Value::int64(-1).asUInt8(), ErrorCode::NumberOutOfRange, "-1 as a byte");

    BINJSON2_REQUIRE(Value::int64(65535).asUInt16().has_value());
    BINJSON2_CHECK(*Value::int64(65535).asUInt16() == 65535);
    expectError(Value::int64(65536).asUInt16(), ErrorCode::NumberOutOfRange, "65536");
    expectError(Value::int64(-1).asUInt16(), ErrorCode::NumberOutOfRange, "-1 as a ushort");

    BINJSON2_REQUIRE(Value::int64(4294967295LL).asUInt32().has_value());
    BINJSON2_CHECK(*Value::int64(4294967295LL).asUInt32() == 4294967295u);
    expectError(Value::int64(4294967296LL).asUInt32(), ErrorCode::NumberOutOfRange, "2^32");
    expectError(Value::int64(-1).asUInt32(), ErrorCode::NumberOutOfRange, "-1 as a uint");

    // Every ranged accessor rejects a non-integer with TypeMismatch, not NumberOutOfRange.
    const Value number = Value::float64(1.0);
    expectError(number.asInt8(), ErrorCode::TypeMismatch, "float as an int8");
    expectError(number.asInt16(), ErrorCode::TypeMismatch, "float as an int16");
    expectError(number.asInt32(), ErrorCode::TypeMismatch, "float as an int32");
    expectError(number.asUInt8(), ErrorCode::TypeMismatch, "float as a byte");
    expectError(number.asUInt16(), ErrorCode::TypeMismatch, "float as a ushort");
    expectError(number.asUInt32(), ErrorCode::TypeMismatch, "float as a uint");

    // The large integer reaches the float accessors by rounding (the C# AsDouble rule).
    BINJSON2_REQUIRE(Value::uint64(std::numeric_limits<UInt64>::max()).asFloat64().has_value());
    BINJSON2_CHECK(*Value::uint64(std::numeric_limits<UInt64>::max()).asFloat64() ==
                   static_cast<binjson2::Float64>(std::numeric_limits<UInt64>::max()));
}

BINJSON2_TEST(dom_float_bits)
{
    const Value positiveZero = Value::float64(0.0);
    const Value negativeZero = Value::float64(-0.0);
    BINJSON2_CHECK(positiveZero.bits() == 0);
    BINJSON2_CHECK(negativeZero.bits() == 0x8000000000000000ULL);
    BINJSON2_CHECK(positiveZero != negativeZero);

    BINJSON2_CHECK(Value::float32(0.0f) != Value::float32(-0.0f));
    // A float32 payload is sign-extended like the C# long Bits; the low 32 bits are the float.
    BINJSON2_CHECK(Value::float32Bits(0x80000000u).bits() == 0xFFFFFFFF80000000ULL);
    BINJSON2_CHECK(static_cast<UInt32>(Value::float32Bits(0x80000000u).bits()) == 0x80000000u);

    // A failed TryGet* still writes the C# out value (BJValue.TryGetInt64/TryGetUInt64).
    Int64 floatOut64 = 0;
    UInt64 floatOutU64 = 0;
    BINJSON2_CHECK(!Value::float32(-0.0f).tryGetInt64(floatOut64) &&
                   floatOut64 == std::numeric_limits<Int32>::min());
    BINJSON2_CHECK(!Value::float32(-0.0f).tryGetUInt64(floatOutU64) &&
                   floatOutU64 == static_cast<UInt64>(floatOut64));

    // NaN payloads survive the factory and the accessor.
    const Value nan32 = Value::float32Bits(0x7FC00001u);
    const Value otherNan32 = Value::float32Bits(0x7FC00002u);
    const Value sameNan32 = Value::float32Bits(0x7FC00001u);
    BINJSON2_CHECK(nan32.bits() == 0x7FC00001u);
    BINJSON2_CHECK(nan32 != otherNan32);
    BINJSON2_CHECK(nan32 == sameNan32);
    const auto value32 = nan32.asFloat32();
    BINJSON2_REQUIRE(value32.has_value());
    BINJSON2_CHECK(std::bit_cast<UInt32>(*value32) == 0x7FC00001u);

    const Value nan64 = Value::float64Bits(0x7FF8000000000001ULL);
    BINJSON2_CHECK(nan64.bits() == 0x7FF8000000000001ULL);
    BINJSON2_CHECK(nan64 == Value::float64Bits(0x7FF8000000000001ULL));
    BINJSON2_CHECK(nan64 != Value::float64Bits(0x7FF8000000000002ULL));
    const auto value64 = nan64.asFloat64();
    BINJSON2_REQUIRE(value64.has_value());
    BINJSON2_CHECK(std::bit_cast<UInt64>(*value64) == 0x7FF8000000000001ULL);

    // Width is part of the value.
    BINJSON2_CHECK(Value::float32(1.5f) != Value::float64(1.5));
    BINJSON2_CHECK(Value::float32Bits(0x3FC00000u) != Value::float64Bits(0x3FF8000000000000ULL));
    BINJSON2_CHECK(Value::int64(3) != Value::float64(3.0));
}

BINJSON2_TEST(dom_equality_and_hash)
{
    BINJSON2_CHECK(Value{} == Value::nullValue());
    BINJSON2_CHECK(Value::boolean(false) == Value::boolean(false));
    BINJSON2_CHECK(Value::boolean(false) != Value::boolean(true));
    BINJSON2_CHECK(Value::int64(7) == Value::uint64(7));
    BINJSON2_CHECK(Value::string("a") == Value::string("a"));
    BINJSON2_CHECK(Value::string("a") != Value::string("b"));

    auto first = std::make_shared<Object>();
    first->set("x", intValue(1));
    first->set("y", intValue(2));
    auto second = std::make_shared<Object>();
    second->set("y", intValue(2));
    second->set("x", intValue(1));

    const Value firstValue = Value::object(first);
    const Value secondValue = Value::object(second);
    BINJSON2_CHECK(firstValue == secondValue);
    BINJSON2_CHECK(firstValue.hash() == secondValue.hash());
    BINJSON2_CHECK(first->keyAt(0) == "x");
    BINJSON2_CHECK(second->keyAt(0) == "y");

    auto arrayA = std::make_shared<Array>();
    arrayA->add(intValue(1));
    arrayA->add(intValue(2));
    auto arrayB = std::make_shared<Array>();
    arrayB->add(intValue(2));
    arrayB->add(intValue(1));
    BINJSON2_CHECK(Value::array(arrayA) != Value::array(arrayB));

    // Nested trees, and two aliases of the same container.
    auto nested = std::make_shared<Object>();
    nested->set("items", Value::array(arrayA));
    nested->set("name", Value::string("root"));
    const Value nestedValue = Value::object(nested);
    const Value nestedAlias = nestedValue;
    BINJSON2_CHECK(nestedValue == nestedAlias);
    BINJSON2_CHECK(nestedValue.hash() == nestedAlias.hash());

    auto cloned = nestedValue.deepClone();
    BINJSON2_CHECK(cloned == nestedValue);
    BINJSON2_CHECK(cloned.hash() == nestedValue.hash());

    // An empty container equals another empty container of the same kind, not the other one.
    BINJSON2_CHECK(Value::array() == Value::array());
    BINJSON2_CHECK(Value::object() == Value::object());
    BINJSON2_CHECK(Value::array() != Value::object());
}

// ---------------------------------------------------------------------------- containers

BINJSON2_TEST(dom_array_operations)
{
    auto array = std::make_shared<Array>(4);
    BINJSON2_CHECK(array->empty());
    array->add(intValue(2));
    array->add(intValue(3));
    array->insert(0, intValue(1));
    BINJSON2_CHECK(array->size() == 3);
    BINJSON2_CHECK(array->at(0) == intValue(1));
    BINJSON2_CHECK(array->at(2) == intValue(3));
    BINJSON2_CHECK(array->items().size() == 3);

    array->set(1, intValue(9));
    BINJSON2_CHECK(array->at(1) == intValue(9));
    array->removeAt(1);
    BINJSON2_CHECK(array->size() == 2);
    BINJSON2_CHECK(array->at(1) == intValue(3));
    array->clear();
    BINJSON2_CHECK(array->empty());

    // Deep freeze: the array and everything inside it.
    auto inner = std::make_shared<Array>();
    inner->add(intValue(1));
    auto root = std::make_shared<Object>();
    root->set("list", Value::array(inner));
    root->set("name", Value::string("a"));
    const Value rootValue = Value::object(root);

    const Value copy = rootValue.deepClone();
    rootValue.freeze();
    BINJSON2_CHECK(root->isFrozen());
    BINJSON2_CHECK(inner->isFrozen());
    BINJSON2_CHECK(copy == rootValue);

    // The clone is mutable and shares nothing mutable with the frozen original.
    BINJSON2_REQUIRE(copy.asObject().has_value());
    Object* copyRoot = *copy.asObject();
    BINJSON2_CHECK(!copyRoot->isFrozen());
    BINJSON2_CHECK(copyRoot->at("list").asArray().has_value());
    Array* copyList = *copyRoot->at("list").asArray();
    BINJSON2_CHECK(!copyList->isFrozen());
    copyList->add(intValue(3));
    BINJSON2_CHECK(inner->size() == 1);
    BINJSON2_CHECK(copyList->size() == 2);

    // A cycle terminates because the container is marked before its children are visited.
    auto cycle = std::make_shared<Array>();
    cycle->add(Value::array(cycle));
    Value::array(cycle).freeze();
    BINJSON2_CHECK(cycle->isFrozen());
}

BINJSON2_TEST(dom_object_operations)
{
    auto object = std::make_shared<Object>();
    for (Int64 index = 0; index < 20; ++index)
    {
        object->add("k" + std::to_string(index), intValue(index));
    }
    BINJSON2_CHECK(object->size() == 20);
    BINJSON2_CHECK(object->contains("k13"));
    BINJSON2_CHECK(!object->contains("missing"));
    BINJSON2_REQUIRE(object->at("k13").asInt32().has_value());
    BINJSON2_CHECK(*object->at("k13").asInt32() == 13);
    BINJSON2_CHECK_MSG(object->at("missing").isNull(), "missing key reads as null");
    BINJSON2_CHECK(object->indexOf("k3") == 3);
    BINJSON2_CHECK(object->indexOf("missing") == Object::Npos);
    BINJSON2_CHECK(object->keyAt(3) == "k3");

    BINJSON2_CHECK(!object->tryAdd("k3", intValue(0)));
    BINJSON2_CHECK(object->tryAdd("new", intValue(0)));
    BINJSON2_CHECK(object->size() == 21);

    // Replacing keeps the position.
    object->set("k3", Value::string("replaced"));
    BINJSON2_CHECK(object->keyAt(3) == "k3");
    BINJSON2_REQUIRE(object->at("k3").asString().has_value());
    BINJSON2_CHECK(*object->at("k3").asString() == "replaced");

    BINJSON2_CHECK(object->remove("k0"));
    BINJSON2_CHECK(object->keyAt(0) == "k1");
    BINJSON2_CHECK(!object->remove("k0"));
    BINJSON2_CHECK(object->fields().size() == object->size());

    // The reader path appends without checking (unique keys are the reader's contract).
    auto appended = std::make_shared<Object>();
    appended->append("x", intValue(1));
    appended->append("y", intValue(2));
    BINJSON2_CHECK(appended->size() == 2);
    BINJSON2_CHECK(appended->keyAt(1) == "y");

    object->freeze();
    BINJSON2_CHECK(object->isFrozen());
    const Value clone = Value::object(object).deepClone();
    BINJSON2_REQUIRE(clone.asObject().has_value());
    BINJSON2_CHECK(!(*clone.asObject())->isFrozen());
}

// ---------------------------------------------------------------------------- typed arrays

BINJSON2_TEST(dom_typed_arrays)
{
    const std::array<bool, 3> bools{true, false, true};
    const TypedArray boolArray = TypedArray::fromBools(
        std::span<const bool>{bools.data(), bools.size()});
    BINJSON2_CHECK(boolArray.elementType() == ElementType::Bool);
    BINJSON2_CHECK(boolArray.size() == 3);
    BINJSON2_REQUIRE(boolArray.boolValues().has_value());
    BINJSON2_CHECK((*boolArray.boolValues())[2] == 1);
    BINJSON2_REQUIRE(boolArray.at(1).asBool().has_value());
    BINJSON2_CHECK(!*boolArray.at(1).asBool());
    expectError(boolArray.int64Values(), ErrorCode::TypeMismatch, "int view of a bool array");

    const std::array<Int32, 2> ints{4, -5};
    const TypedArray intArray = TypedArray::fromInt32(
        std::span<const Int32>{ints.data(), ints.size()});
    BINJSON2_CHECK(intArray.elementType() == ElementType::Int);
    BINJSON2_REQUIRE(intArray.int64Values().has_value());
    BINJSON2_CHECK((*intArray.int64Values())[1] == -5);
    BINJSON2_REQUIRE(intArray.at(1).asInt64().has_value());
    BINJSON2_CHECK(*intArray.at(1).asInt64() == -5);

    const std::array<binjson2::Float32, 2> singles{1.5f, -0.0f};
    const TypedArray singleArray = TypedArray::fromFloat32(
        std::span<const binjson2::Float32>{singles.data(), singles.size()});
    BINJSON2_CHECK(singleArray.elementType() == ElementType::Float32);
    BINJSON2_REQUIRE(singleArray.float32Values().has_value());
    BINJSON2_CHECK(std::bit_cast<UInt32>((*singleArray.float32Values())[1]) == 0x80000000u);
    BINJSON2_CHECK(static_cast<UInt32>(singleArray.at(1).bits()) == 0x80000000u);

    const std::array<binjson2::Float64, 2> doubles{2.5, 0.0};
    const TypedArray doubleArray = TypedArray::fromFloat64(
        std::span<const binjson2::Float64>{doubles.data(), doubles.size()});
    BINJSON2_CHECK(doubleArray.elementType() == ElementType::Float64);
    BINJSON2_REQUIRE(doubleArray.float64Values().has_value());
    BINJSON2_CHECK((*doubleArray.float64Values())[0] == 2.5);

    const std::array<binjson2::StringView, 2> texts{"one", ""};
    const TypedArray stringArray = TypedArray::fromStrings(
        std::span<const binjson2::StringView>{texts.data(), texts.size()});
    BINJSON2_CHECK(stringArray.elementType() == ElementType::String);
    BINJSON2_REQUIRE(stringArray.stringValues().has_value());
    BINJSON2_CHECK((*stringArray.stringValues())[0] == "one");
    BINJSON2_CHECK((*stringArray.stringValues())[1].empty());

    std::array<Byte, Guid::ByteCount> guidBytes{};
    for (Size index = 0; index < guidBytes.size(); ++index)
    {
        guidBytes[index] = static_cast<Byte>(index + 1);
    }
    const Guid sampleGuid = Guid::fromBytes(Bytes{guidBytes.data(), guidBytes.size()});
    const std::array<Guid, 2> guids{Guid{}, sampleGuid};
    const TypedArray guidArray =
        TypedArray::fromGuids(std::span<const Guid>{guids.data(), guids.size()});
    BINJSON2_CHECK(guidArray.elementType() == ElementType::Guid);
    BINJSON2_REQUIRE(guidArray.guidValues().has_value());
    BINJSON2_CHECK((*guidArray.guidValues())[0].isZero());
    BINJSON2_CHECK((*guidArray.guidValues())[1] == sampleGuid);

    // ToArray keeps the element type as a normal array.
    const std::shared_ptr<Array> asArray = intArray.toArray();
    BINJSON2_CHECK(asArray->size() == 2);
    BINJSON2_CHECK(asArray->at(0) == intValue(4));

    // Owning factories take the vector.
    std::vector<Int64> owned{7, 8};
    const TypedArray ownedArray = TypedArray::fromInt64(std::move(owned));
    BINJSON2_CHECK(ownedArray.size() == 2);
    const std::array<Int64, 2> sevenEight{7, 8};
    BINJSON2_CHECK(ownedArray ==
                   TypedArray::fromInt64(std::span<const Int64>{sevenEight.data(), 2}));

    // Equality is by element type and bits.
    const std::array<binjson2::Float32, 1> nanBitsA{
        std::bit_cast<binjson2::Float32>(0x7FC00001u)};
    const std::array<binjson2::Float32, 1> nanBitsB{
        std::bit_cast<binjson2::Float32>(0x7FC00001u)};
    const std::array<binjson2::Float32, 1> nanBitsC{
        std::bit_cast<binjson2::Float32>(0x7FC00002u)};
    const TypedArray nanA = TypedArray::fromFloat32(
        std::span<const binjson2::Float32>{nanBitsA.data(), nanBitsA.size()});
    const TypedArray nanB = TypedArray::fromFloat32(
        std::span<const binjson2::Float32>{nanBitsB.data(), nanBitsB.size()});
    const TypedArray nanC = TypedArray::fromFloat32(
        std::span<const binjson2::Float32>{nanBitsC.data(), nanBitsC.size()});
    BINJSON2_CHECK(nanA == nanB);
    BINJSON2_CHECK(nanA != nanC);
    BINJSON2_CHECK(nanA.hash() == nanB.hash());
    BINJSON2_CHECK(nanA != intArray);

    BINJSON2_CHECK(Value::typedArray(std::make_shared<TypedArray>(nanA)).isTypedArray());
}

BINJSON2_TEST(dom_guid_and_time_extremes)
{
    // The canonical example of spec/FORMAT.md, section 8.
    const std::array<Byte, 16> canonical{0x33, 0x22, 0x11, 0x00, 0x55, 0x44, 0x77, 0x66,
                                         0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    const Guid guid = Guid::fromBytes(Bytes{canonical.data(), canonical.size()});
    BINJSON2_REQUIRE(guid.bytes().size() == Guid::ByteCount);
    for (Size index = 0; index < Guid::ByteCount; ++index)
    {
        BINJSON2_CHECK(guid.bytes()[index] == canonical[index]);
    }
    BINJSON2_CHECK(!guid.isZero());
    BINJSON2_CHECK(Guid{} == Guid{});
    BINJSON2_CHECK(Guid{} != guid);
    BINJSON2_CHECK(Guid{}.isZero());
    BINJSON2_CHECK(guid.hash() == Guid::fromBytes(Bytes{canonical.data(), canonical.size()}).hash());

    for (const Int64 milliseconds :
         {std::numeric_limits<Int64>::min(), Int64{-1}, Int64{0},
          std::numeric_limits<Int64>::max()})
    {
        const Value when = Value::timestamp(milliseconds);
        const ByteVector bytes = binjson2::encodeValue(when);
        const auto decoded = binjson2::decodeValue(asBytes(bytes));
        BINJSON2_REQUIRE(decoded.has_value());
        BINJSON2_CHECK(*decoded == when);
        BINJSON2_REQUIRE(decoded->asTimestamp().has_value());
        BINJSON2_CHECK(*decoded->asTimestamp() == milliseconds);
    }
}

// ---------------------------------------------------------------------------- registered types

[[nodiscard]] StructLayout pointLayout()
{
    return StructLayout::create({
        {"x", FieldType::Float32},
        {"y", FieldType::Float32},
        {"z", FieldType::Float32},
    });
}

[[nodiscard]] ByteVector pointRecord(binjson2::Float32 x, binjson2::Float32 y,
                                     binjson2::Float32 z)
{
    ByteVector record(12);
    binjson2::detail::storeLittleEndian(MutableBytes{record.data() + 0, 4},
                                        std::bit_cast<UInt32>(x));
    binjson2::detail::storeLittleEndian(MutableBytes{record.data() + 4, 4},
                                        std::bit_cast<UInt32>(y));
    binjson2::detail::storeLittleEndian(MutableBytes{record.data() + 8, 4},
                                        std::bit_cast<UInt32>(z));
    return record;
}

BINJSON2_TEST(dom_registered_types)
{
    TypeRegistry registry;
    const RegisteredType& point = registry.registerStruct(1, "pt3", pointLayout());
    registry.seal();

    const ByteVector record = pointRecord(1.5f, 2.5f, 3.5f);
    const StructValue known = StructValue::fromRaw(1, asBytes(record), &point);
    BINJSON2_CHECK(known.typeId() == 1);
    BINJSON2_CHECK(known.type() == &point);
    BINJSON2_CHECK(known.size() == 12);
    const auto field = known.field("y");
    BINJSON2_REQUIRE(field.has_value());
    BINJSON2_REQUIRE(field->asFloat32().has_value());
    BINJSON2_CHECK(*field->asFloat32() == 2.5f);

    const auto object = known.toObject();
    BINJSON2_REQUIRE(object.has_value());
    BINJSON2_CHECK(object->size() == 3);
    BINJSON2_CHECK(object->keyAt(0) == "x");
    BINJSON2_CHECK(object->keyAt(2) == "z");

    const StructValue opaque = StructValue::fromRaw(1, asBytes(record), nullptr);
    BINJSON2_CHECK(opaque.type() == nullptr);
    expectError(opaque.field("x"), ErrorCode::UnknownType, "field of an opaque struct");
    expectError(opaque.toObject(), ErrorCode::UnknownType, "toObject of an opaque struct");
    BINJSON2_CHECK_MSG(opaque == known, "the type pointer is not part of equality");
    BINJSON2_CHECK(opaque.hash() == known.hash());
    BINJSON2_CHECK(opaque.data().size() == record.size());

    // A block keeps its records; an unknown type is opaque. An empty block is valid.
    const ByteVector twoRecords = [] {
        ByteVector data = pointRecord(1.0f, 2.0f, 3.0f);
        const ByteVector second = pointRecord(4.0f, 5.0f, 6.0f);
        data.insert(data.end(), second.begin(), second.end());
        return data;
    }();
    const Block block = Block::fromRaw(1, 12, 2, asBytes(twoRecords), &point);
    BINJSON2_CHECK(block.count() == 2);
    BINJSON2_CHECK(block.recordSize() == 12);
    BINJSON2_CHECK(block.type() == &point);
    BINJSON2_CHECK(block.record(1).size() == 12);
    BINJSON2_CHECK(block.record(1)[0] == twoRecords[12]);
    const Block emptyBlock = Block::fromRaw(1, 12, 0, Bytes{}, nullptr);
    BINJSON2_CHECK(emptyBlock.count() == 0);
    BINJSON2_CHECK(emptyBlock.data().empty());

    // An extension keeps its payload; the type pointer is not part of equality.
    const std::array<Byte, 3> payload{9, 8, 7};
    const Extension extension =
        Extension::fromRaw(7, Bytes{payload.data(), payload.size()}, nullptr);
    BINJSON2_CHECK(extension.typeId() == 7);
    BINJSON2_CHECK(extension.type() == nullptr);
    BINJSON2_CHECK(extension.payload().size() == 3);
    BINJSON2_CHECK(extension.payload()[0] == 9);
    const Extension emptyExtension = Extension::fromRaw(7, Bytes{}, nullptr);
    BINJSON2_CHECK(emptyExtension.payload().empty());
    BINJSON2_CHECK(extension != emptyExtension);
    BINJSON2_CHECK(extension == Extension::fromRaw(7, Bytes{payload.data(), payload.size()},
                                                  nullptr));

    // The DOM values wrap all of them.
    const Value structValue = Value::structValue(std::make_shared<StructValue>(known));
    const Value blockValue = Value::block(std::make_shared<Block>(block));
    const Value extensionValue = Value::extension(std::make_shared<Extension>(extension));
    BINJSON2_CHECK(structValue.isStruct());
    BINJSON2_CHECK(blockValue.isBlock());
    BINJSON2_CHECK(extensionValue.isExtension());
    BINJSON2_CHECK(**structValue.asStruct() == known);
    BINJSON2_CHECK(**blockValue.asBlock() == block);
    BINJSON2_CHECK(**extensionValue.asExtension() == extension);
}

BINJSON2_TEST(dom_registry_size_checks)
{
    TypeRegistry registry;
    const RegisteredType& point = registry.registerStruct(1, "pt3", pointLayout());
    registry.seal();

    // A struct of the registered id with the wrong size is StructSizeMismatch.
    const std::array<Byte, 7> wrongSize{0x10, 0x01, 0x04, 0, 0, 0, 0};
    const auto rejected =
        binjson2::decodeValue(Bytes{wrongSize.data(), wrongSize.size()}, ReadLimits{}, &registry);
    BINJSON2_REQUIRE(!rejected.has_value());
    BINJSON2_CHECK(rejected.error().code() == ErrorCode::StructSizeMismatch);

    // The same bytes without the registry are opaque and accepted.
    const auto opaque =
        binjson2::decodeValue(Bytes{wrongSize.data(), wrongSize.size()});
    BINJSON2_REQUIRE(opaque.has_value());
    BINJSON2_REQUIRE(opaque->asStruct().has_value());
    BINJSON2_CHECK((*opaque->asStruct())->type() == nullptr);

    // A correct size attaches the registered type.
    const ByteVector record = pointRecord(1.5f, 2.5f, 3.5f);
    ByteVector encoded;
    encoded.push_back(0x10);
    encoded.push_back(0x01);
    encoded.push_back(0x0C);
    encoded.insert(encoded.end(), record.begin(), record.end());
    const auto known = binjson2::decodeValue(asBytes(encoded), ReadLimits{}, &registry);
    BINJSON2_REQUIRE(known.has_value());
    BINJSON2_REQUIRE(known->asStruct().has_value());
    BINJSON2_CHECK((*known->asStruct())->type() == &point);

    // An unknown id stays raw.
    const std::array<Byte, 4> unknown{0x10, 0x09, 0x01, 0x00};
    const auto raw = binjson2::decodeValue(Bytes{unknown.data(), unknown.size()}, ReadLimits{},
                                           &registry);
    BINJSON2_REQUIRE(raw.has_value());
    BINJSON2_REQUIRE(raw->asStruct().has_value());
    BINJSON2_CHECK((*raw->asStruct())->type() == nullptr);

    // Writing the known struct through the registry checks its size again.
    const ByteVector again = binjson2::encodeValue(*known, WriterOptions{}.withTypes(&registry));
    BINJSON2_CHECK(again == encoded);
}

// ---------------------------------------------------------------------------- vectors

BINJSON2_TEST(dom_vectors_round_trip)
{
    const test_support::VectorSet set = test_support::loadVectorSet("values.json");
    const std::vector<ValueCase> cases = test_support::loadValueCases(set);

    TypeRegistry registry;
    test_support::registerVectorRegistry(registry, set);

    Size passed = 0;
    for (const ValueCase& testCase : cases)
    {
        Reader plain{asBytes(testCase.expected)};
        auto value = binjson2::readValue(plain);
        if (!value)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": the DOM reader rejected a value: " +
                                          std::string{value.error().to_string()});
            continue;
        }
        if (!plain.finish().has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": trailing bytes after the value");
            continue;
        }

        WriterOptions options;
        if (testCase.options.intern)
        {
            options = WriterOptions{true};
        }
        const ByteVector again = binjson2::encodeValue(*value, options);
        BINJSON2_CHECK_MSG(again == testCase.expected,
                           testCase.name + ": the DOM writer produced other bytes");

        // With the registry the known types are attached and their sizes checked.
        Reader typed{asBytes(testCase.expected), ReadLimits{}, 0, &registry};
        auto typedValue = binjson2::readValue(typed);
        if (!typedValue)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": the registry reader rejected a value: " +
                                          std::string{typedValue.error().to_string()});
            continue;
        }
        if (!typed.finish().has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": trailing bytes after the registry read");
            continue;
        }

        WriterOptions typedOptions = options.withTypes(&registry);
        const ByteVector typedAgain = binjson2::encodeValue(*typedValue, typedOptions);
        BINJSON2_CHECK_MSG(typedAgain == testCase.expected,
                           testCase.name + ": the registry DOM write produced other bytes");
        BINJSON2_CHECK_MSG(*typedValue == *value,
                           testCase.name + ": the plain and registry trees differ");
        BINJSON2_CHECK_MSG(typedValue->hash() == value->hash(),
                           testCase.name + ": equal trees hash differently");
        ++passed;
    }

    std::printf("values.json through the DOM: %zu/%zu cases matched\n", passed, cases.size());
    BINJSON2_CHECK_MSG(cases.size() == 55, "values.json should have 55 value cases");
    BINJSON2_CHECK_MSG(passed == 55, "every value case must round-trip through the DOM");
}

BINJSON2_TEST(dom_vectors_cover_kinds)
{
    const test_support::VectorSet set = test_support::loadVectorSet("values.json");
    const std::vector<ValueCase> cases = test_support::loadValueCases(set);

    TypeRegistry registry;
    test_support::registerVectorRegistry(registry, set);

    KindCoverage coverage;
    for (const ValueCase& testCase : cases)
    {
        const auto value = binjson2::decodeValue(asBytes(testCase.expected), ReadLimits{},
                                                 &registry);
        BINJSON2_REQUIRE(value.has_value());
        scanKinds(*value, coverage);
    }

    BINJSON2_CHECK_MSG(coverage.null, "no null value in values.json");
    BINJSON2_CHECK_MSG(coverage.boolean, "no bool value in values.json");
    BINJSON2_CHECK_MSG(coverage.integer, "no integer value in values.json");
    BINJSON2_CHECK_MSG(coverage.floatNumber, "no float value in values.json");
    BINJSON2_CHECK_MSG(coverage.string, "no string value in values.json");
    BINJSON2_CHECK_MSG(coverage.binary, "no binary value in values.json");
    BINJSON2_CHECK_MSG(coverage.array, "no array value in values.json");
    BINJSON2_CHECK_MSG(coverage.object, "no object value in values.json");
    BINJSON2_CHECK_MSG(coverage.typedArray, "no typed array in values.json");
    BINJSON2_CHECK_MSG(coverage.structValue, "no struct in values.json");
    BINJSON2_CHECK_MSG(coverage.block, "no block in values.json");
    BINJSON2_CHECK_MSG(coverage.extension, "no extension in values.json");
    BINJSON2_CHECK_MSG(coverage.guid, "no guid in values.json");
    BINJSON2_CHECK_MSG(coverage.timestamp, "no timestamp in values.json");
    BINJSON2_CHECK_MSG(coverage.negativeZero, "no negative zero in values.json");
    BINJSON2_CHECK_MSG(coverage.nan, "no NaN in values.json");
    BINJSON2_CHECK_MSG(coverage.uint64Max, "no uint64 max in values.json");
    BINJSON2_CHECK_MSG(coverage.typedElementMask == 0x3Fu,
                       "values.json must cover all six typed-array element types");
}

BINJSON2_TEST(dom_invalid_value_roots)
{
    const test_support::VectorSet set = test_support::loadVectorSet("invalid.json");
    const std::vector<InvalidCase> cases = test_support::loadInvalidCases(set);

    TypeRegistry registry;
    test_support::registerVectorRegistry(registry, set);

    Size checked = 0;
    Size passed = 0;
    for (const InvalidCase& testCase : cases)
    {
        if (testCase.root != RootKind::Value)
        {
            continue;
        }
        ++checked;

        const auto value = binjson2::decodeValue(asBytes(testCase.input),
                                                 test_support::limitsFor(testCase),
                                                 testCase.registry ? &registry : nullptr);
        if (value.has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": the DOM reader accepted a broken value");
            continue;
        }

        const Error& error = value.error();
        const bool matches = error.code() == testCase.error &&
                             (testCase.limit == LimitKind::None ||
                              error.limit() == testCase.limit);
        if (matches)
        {
            ++passed;
            continue;
        }
        BINJSON2_CHECK_MSG(false, testCase.name + ": expected " +
                                     std::string{binjson2::codeName(testCase.error)} + ", got " +
                                     std::string{error.to_string()});
    }

    std::printf("invalid.json value roots through the DOM: %zu/%zu cases matched\n", passed,
                checked);
    BINJSON2_CHECK_MSG(checked == 27, "invalid.json should have 27 value-root cases");
    BINJSON2_CHECK_MSG(passed == 27, "every value-root invalid case must be rejected");
}

BINJSON2_TEST(dom_reader_boundaries)
{
    // Trailing bytes after a complete value.
    const std::array<Byte, 2> trailing{0x40, 0x40};
    const auto trailingResult =
        binjson2::decodeValue(Bytes{trailing.data(), trailing.size()});
    BINJSON2_REQUIRE(!trailingResult.has_value());
    BINJSON2_CHECK(trailingResult.error().code() == ErrorCode::TrailingBytes);
    BINJSON2_CHECK(trailingResult.error().offset() == 1);

    // A truncated value. A fixed-size array declares its count in the tag, so the reader's
    // count-versus-remaining check reports Truncated at the tag (the C# check order).
    const std::array<Byte, 2> truncated{0xA2, 0x40};
    const auto truncatedResult =
        binjson2::decodeValue(Bytes{truncated.data(), truncated.size()});
    BINJSON2_REQUIRE(!truncatedResult.has_value());
    BINJSON2_CHECK(truncatedResult.error().code() == ErrorCode::Truncated);
    BINJSON2_CHECK(truncatedResult.error().offset() == 0);

    // A reserved tag.
    const std::array<Byte, 1> reserved{0x14};
    const auto reservedResult =
        binjson2::decodeValue(Bytes{reserved.data(), reserved.size()});
    BINJSON2_REQUIRE(!reservedResult.has_value());
    BINJSON2_CHECK(reservedResult.error().code() == ErrorCode::ReservedTag);
    BINJSON2_CHECK(reservedResult.error().offset() == 0);

    // Two identical keys in one object.
    const std::array<Byte, 6> duplicate{0xB2, 0x03, 'x', 0x40, 0x00, 0x40};
    const auto duplicateResult =
        binjson2::decodeValue(Bytes{duplicate.data(), duplicate.size()});
    BINJSON2_REQUIRE(!duplicateResult.has_value());
    BINJSON2_CHECK(duplicateResult.error().code() == ErrorCode::DuplicateKey);

    // The depth limit is the reader's, not a DOM limit.
    const std::array<Byte, 4> nested{0xA1, 0xA1, 0xA1, 0x40};
    const auto tooDeep = binjson2::decodeValue(
        Bytes{nested.data(), nested.size()}, ReadLimits{}.withMaxDepth(2));
    BINJSON2_REQUIRE(!tooDeep.has_value());
    BINJSON2_CHECK(tooDeep.error().code() == ErrorCode::LimitExceeded);
    BINJSON2_CHECK(tooDeep.error().limit() == LimitKind::Depth);

    // The string limit is checked before anything is allocated.
    const std::array<Byte, 6> text{0x85, 'a', 'b', 'c', 'd', 'e'};
    const auto tooLong = binjson2::decodeValue(
        Bytes{text.data(), text.size()}, ReadLimits{}.withMaxStringBytes(4));
    BINJSON2_REQUIRE(!tooLong.has_value());
    BINJSON2_CHECK(tooLong.error().code() == ErrorCode::LimitExceeded);
    BINJSON2_CHECK(tooLong.error().limit() == LimitKind::StringBytes);
}

// ---------------------------------------------------------------------------- documents

BINJSON2_TEST(dom_document_root_and_sections)
{
    const test_support::VectorSet set = test_support::loadVectorSet("containers.json");
    const std::vector<ContainerCase> cases = test_support::loadContainerCases(set);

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

        if (document->hasSections())
        {
            for (const binjson2::SectionInfo& section : document->sections())
            {
                const auto value = document->readSection(section.name);
                if (!value.has_value())
                {
                    BINJSON2_CHECK_MSG(false, testCase.name + "/" + section.name +
                                                  ": readSection failed: " +
                                                  std::string{value.error().to_string()});
                    continue;
                }
                const Bytes raw = document->sectionValue(section.name);
                const auto direct = binjson2::decodeValue(raw);
                BINJSON2_REQUIRE(direct.has_value());
                BINJSON2_CHECK_MSG(*value == *direct,
                                   testCase.name + "/" + section.name + ": trees differ");
                const ByteVector again = binjson2::encodeValue(*value);
                BINJSON2_CHECK_MSG(again == toVector(raw),
                                   testCase.name + "/" + section.name + ": bytes differ");
                ++sections;
            }
            continue;
        }

        const auto value = document->readRoot();
        if (!value.has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": readRoot failed: " +
                                          std::string{value.error().to_string()});
            continue;
        }
        const auto direct = binjson2::decodeValue(document->body());
        BINJSON2_REQUIRE(direct.has_value());
        BINJSON2_CHECK_MSG(*value == *direct, testCase.name + ": trees differ");
        const ByteVector again = binjson2::encodeValue(*value);
        BINJSON2_CHECK_MSG(again == toVector(document->body()),
                           testCase.name + ": bytes differ");
        ++roots;
    }

    std::printf("containers.json through the DOM: %zu roots, %zu sections\n", roots, sections);
    BINJSON2_CHECK_MSG(roots == 4, "containers.json should have four root documents");
    BINJSON2_CHECK_MSG(sections == 4, "containers.json should have four sections");
}

} // namespace

int main()
{
    return test_support::runAll();
}

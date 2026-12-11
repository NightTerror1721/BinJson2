#include <binjson2/io/reader.hpp>
#include <binjson2/io/writer.hpp>
#include <binjson2/types/field_type.hpp>
#include <binjson2/types/registry.hpp>
#include <binjson2/types/struct_layout.hpp>

#include "support/test_support.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using binjson2::Byte;
using binjson2::Bytes;
using binjson2::ByteVector;
using binjson2::ErrorCode;
using binjson2::FieldSpec;
using binjson2::FieldType;
using binjson2::FieldValue;
using binjson2::Int64;
using binjson2::LimitKind;
using binjson2::MutableBytes;
using binjson2::ReadLimits;
using binjson2::Reader;
using binjson2::RegisteredKind;
using binjson2::RegisteredType;
using binjson2::Result;
using binjson2::Size;
using binjson2::Status;
using binjson2::StructLayout;
using binjson2::TypeRegistry;
using binjson2::UInt8;
using binjson2::UInt32;
using binjson2::UInt64;
using binjson2::Writer;
using binjson2::WriterOptions;

[[nodiscard]] Bytes asBytes(const ByteVector& data) noexcept
{
    return Bytes{data.data(), data.size()};
}

template <class T>
void expectFailure(const Result<T>& result, ErrorCode code, LimitKind limit, Int64 offset,
                   std::string_view what)
{
    if (result.has_value())
    {
        BINJSON2_CHECK_MSG(false, std::string{what} + ": expected an error, but the call succeeded");
        return;
    }
    BINJSON2_CHECK_MSG(result.error().code() == code,
                       std::string{what} + ": expected " + std::string{binjson2::codeName(code)} +
                           ", got " + std::string{result.error().to_string()});
    if (limit != LimitKind::None)
    {
        BINJSON2_CHECK_MSG(result.error().limit() == limit,
                           std::string{what} + ": expected limit " +
                               std::string{binjson2::limitName(limit)} + ", got " +
                               std::string{binjson2::limitName(result.error().limit())});
    }
    if (offset >= 0)
    {
        BINJSON2_CHECK_MSG(result.error().offset() == offset,
                           std::string{what} + ": expected offset " + std::to_string(offset) +
                               ", got " + std::to_string(result.error().offset()));
    }
}

void expectSetError(const StructLayout& layout, ByteVector& record, Size index,
                    const FieldValue& value, ErrorCode code, std::string_view what)
{
    const Status status = layout.setField(MutableBytes{record.data(), record.size()}, index, value);
    BINJSON2_CHECK_MSG(!status && status.error().code() == code,
                       std::string{what} + ": expected " + std::string{binjson2::codeName(code)} +
                           (status ? std::string{" but the write succeeded"}
                                   : " but got " + std::string{status.error().to_string()}));
}

[[nodiscard]] StructLayout allFieldLayout()
{
    return StructLayout::create({
        {"a", FieldType::Int8},
        {"b", FieldType::UInt8},
        {"c", FieldType::Int16},
        {"d", FieldType::UInt16},
        {"e", FieldType::Int32},
        {"f", FieldType::UInt32},
        {"g", FieldType::Int64},
        {"h", FieldType::UInt64},
        {"i", FieldType::Float32},
        {"j", FieldType::Float64},
        {"k", FieldType::Bool8},
    });
}

void appendRecord(ByteVector& target, Size recordSize, Byte seed)
{
    for (Size index = 0; index < recordSize; ++index)
    {
        target.push_back(static_cast<Byte>(seed + static_cast<Byte>(index)));
    }
}

// ---------------------------------------------------------------------------- field types

BINJSON2_TEST(registry_field_types)
{
    BINJSON2_CHECK(static_cast<UInt8>(FieldType::Int8) == 1);
    BINJSON2_CHECK(static_cast<UInt8>(FieldType::UInt8) == 2);
    BINJSON2_CHECK(static_cast<UInt8>(FieldType::Int16) == 3);
    BINJSON2_CHECK(static_cast<UInt8>(FieldType::UInt16) == 4);
    BINJSON2_CHECK(static_cast<UInt8>(FieldType::Int32) == 5);
    BINJSON2_CHECK(static_cast<UInt8>(FieldType::UInt32) == 6);
    BINJSON2_CHECK(static_cast<UInt8>(FieldType::Int64) == 7);
    BINJSON2_CHECK(static_cast<UInt8>(FieldType::UInt64) == 8);
    BINJSON2_CHECK(static_cast<UInt8>(FieldType::Float32) == 9);
    BINJSON2_CHECK(static_cast<UInt8>(FieldType::Float64) == 10);
    BINJSON2_CHECK(static_cast<UInt8>(FieldType::Bool8) == 11);
    BINJSON2_CHECK(binjson2::FieldTypeCount == 11);

    constexpr std::array<FieldType, 11> Types{
        FieldType::Int8,    FieldType::UInt8,   FieldType::Int16,  FieldType::UInt16,
        FieldType::Int32,   FieldType::UInt32,  FieldType::Int64,  FieldType::UInt64,
        FieldType::Float32, FieldType::Float64, FieldType::Bool8,
    };
    constexpr std::array<Size, 11> Sizes{1, 1, 2, 2, 4, 4, 8, 8, 4, 8, 1};
    constexpr std::array<std::string_view, 11> Names{
        "int8",  "uint8",  "int16", "uint16", "int32", "uint32",
        "int64", "uint64", "float32", "float64", "bool8",
    };

    for (Size index = 0; index < Types.size(); ++index)
    {
        BINJSON2_CHECK(binjson2::isValidFieldType(Types[index]));
        BINJSON2_CHECK(binjson2::fieldTypeSize(Types[index]) == Sizes[index]);
        BINJSON2_CHECK(binjson2::fieldTypeName(Types[index]) == Names[index]);

        FieldType parsed = FieldType::Bool8;
        BINJSON2_CHECK(binjson2::tryParseFieldType(Names[index], parsed));
        BINJSON2_CHECK(parsed == Types[index]);
    }

    BINJSON2_CHECK(!binjson2::isValidFieldType(static_cast<FieldType>(0)));
    BINJSON2_CHECK(!binjson2::isValidFieldType(static_cast<FieldType>(12)));
    BINJSON2_CHECK(binjson2::fieldTypeSize(static_cast<FieldType>(0)) == 0);
    BINJSON2_CHECK(binjson2::fieldTypeName(static_cast<FieldType>(0)).empty());

    FieldType parsed = FieldType::Int8;
    BINJSON2_CHECK(!binjson2::tryParseFieldType("Float32", parsed));
    BINJSON2_CHECK(!binjson2::tryParseFieldType("", parsed));
    BINJSON2_CHECK(!binjson2::tryParseFieldType("int9", parsed));
    BINJSON2_CHECK(parsed == FieldType::Int8); // a failed parse leaves the out value alone
}

// ---------------------------------------------------------------------------- layout validation

BINJSON2_TEST(registry_layout_validation)
{
    BINJSON2_CHECK(StructLayout::isValidFieldName("a"));
    BINJSON2_CHECK(StructLayout::isValidFieldName("_a"));
    BINJSON2_CHECK(StructLayout::isValidFieldName("A1_z"));
    BINJSON2_CHECK(StructLayout::isValidFieldName(std::string(64, 'a')));
    BINJSON2_CHECK(!StructLayout::isValidFieldName(""));
    BINJSON2_CHECK(!StructLayout::isValidFieldName(std::string(65, 'a')));
    BINJSON2_CHECK(!StructLayout::isValidFieldName("0a"));
    BINJSON2_CHECK(!StructLayout::isValidFieldName("a-b"));
    BINJSON2_CHECK(!StructLayout::isValidFieldName("a b"));
    BINJSON2_CHECK(!StructLayout::isValidFieldName("\xC3\xA9")); // a non-ASCII byte

    const std::array<FieldSpec, 2> good{{{"x", FieldType::Int32}, {"y", FieldType::Float32}}};
    BINJSON2_CHECK(StructLayout::isValid(good));

    const std::array<FieldSpec, 2> duplicate{{{"x", FieldType::Int32}, {"x", FieldType::Int8}}};
    BINJSON2_CHECK(!StructLayout::isValid(duplicate));

    const std::array<FieldSpec, 1> unknownType{{{"x", static_cast<FieldType>(12)}}};
    BINJSON2_CHECK(!StructLayout::isValid(unknownType));

    const std::array<FieldSpec, 1> badName{{{"1x", FieldType::Int8}}};
    BINJSON2_CHECK(!StructLayout::isValid(badName));

    BINJSON2_CHECK(!StructLayout::isValid(std::span<const FieldSpec>{}));

    std::vector<std::string> names;
    names.reserve(StructLayout::MaxFields + 1);
    names.push_back("extra");
    for (Size index = 0; index < StructLayout::MaxFields; ++index)
    {
        names.push_back("f" + std::to_string(index));
    }

    std::vector<FieldSpec> many;
    many.reserve(StructLayout::MaxFields);
    for (Size index = 0; index < StructLayout::MaxFields; ++index)
    {
        many.push_back(FieldSpec{names[index + 1], FieldType::Int8});
    }
    BINJSON2_CHECK(StructLayout::isValid(many));
    many.push_back(FieldSpec{names[0], FieldType::Int8});
    BINJSON2_CHECK(!StructLayout::isValid(many));
}

BINJSON2_TEST(registry_layout_fields)
{
    const StructLayout layout =
        StructLayout::create({{"x", FieldType::Float32},
                              {"y", FieldType::Float32},
                              {"z", FieldType::Float32}});
    BINJSON2_CHECK(layout.fieldCount() == 3);
    BINJSON2_CHECK(layout.size() == 12);
    BINJSON2_CHECK(layout.indexOf("x") == 0);
    BINJSON2_CHECK(layout.indexOf("y") == 1);
    BINJSON2_CHECK(layout.indexOf("z") == 2);
    BINJSON2_CHECK(layout.indexOf("nope") == StructLayout::Npos);
    BINJSON2_CHECK(layout.fields().size() == 3);
    BINJSON2_CHECK(layout.field(1).name == "y");
    BINJSON2_CHECK(layout.field(1).type == FieldType::Float32);
    BINJSON2_CHECK(layout.field(1).offset == 4);
    BINJSON2_CHECK(layout.field(1).size() == 4);

    const StructLayout all = allFieldLayout();
    constexpr std::array<Size, 11> Offsets{0, 1, 2, 4, 6, 10, 14, 22, 30, 34, 42};
    BINJSON2_CHECK(all.fieldCount() == Offsets.size());
    BINJSON2_CHECK(all.size() == 43);
    for (Size index = 0; index < Offsets.size(); ++index)
    {
        BINJSON2_CHECK(all.field(index).offset == Offsets[index]);
    }

    const StructLayout empty;
    BINJSON2_CHECK(empty.fieldCount() == 0);
    BINJSON2_CHECK(empty.size() == 0);
    BINJSON2_CHECK(empty.indexOf("x") == StructLayout::Npos);
}

// ---------------------------------------------------------------------------- field values

BINJSON2_TEST(registry_field_values)
{
    const StructLayout layout = allFieldLayout();
    ByteVector record(layout.size(), 0);
    const auto bytes = [&record]() { return MutableBytes{record.data(), record.size()}; };
    const auto recordBytes = [&record]() { return Bytes{record.data(), record.size()}; };

    BINJSON2_CHECK(layout.setField(bytes(), 0, FieldValue::int64(-128)).has_value());
    BINJSON2_CHECK(layout.setField(bytes(), 1, FieldValue::int64(255)).has_value());
    BINJSON2_CHECK(layout.setField(bytes(), 2, FieldValue::int64(-32768)).has_value());
    BINJSON2_CHECK(layout.setField(bytes(), 3, FieldValue::int64(65535)).has_value());
    BINJSON2_CHECK(layout.setField(bytes(), 4, FieldValue::int64(-2147483647 - 1)).has_value());
    BINJSON2_CHECK(layout.setField(bytes(), 5, FieldValue::int64(4294967295)).has_value());
    BINJSON2_CHECK(
        layout.setField(bytes(), 6, FieldValue::int64(std::numeric_limits<Int64>::min()))
            .has_value());
    BINJSON2_CHECK(
        layout.setField(bytes(), 7, FieldValue::uint64(std::numeric_limits<UInt64>::max()))
            .has_value());
    BINJSON2_CHECK(layout.setField(bytes(), 8, FieldValue::float32(1.25F)).has_value());
    BINJSON2_CHECK(layout.setField(bytes(), 9, FieldValue::float64(-2.5)).has_value());
    BINJSON2_CHECK(layout.setField(bytes(), 10, FieldValue::boolean(true)).has_value());

    const FieldValue int8Value = layout.getField(recordBytes(), 0);
    BINJSON2_CHECK(int8Value.kind() == FieldValue::Kind::Int64);
    Int64 integer = 0;
    BINJSON2_CHECK(int8Value.tryGetInt64(integer) && integer == -128);

    const FieldValue uint8Value = layout.getField(recordBytes(), 1);
    BINJSON2_CHECK(uint8Value.kind() == FieldValue::Kind::Int64);
    BINJSON2_CHECK(uint8Value.tryGetInt64(integer) && integer == 255);

    BINJSON2_CHECK(layout.getField(recordBytes(), 2).kind() == FieldValue::Kind::Int64);
    BINJSON2_CHECK(layout.getField(recordBytes(), 2).tryGetInt64(integer) && integer == -32768);
    BINJSON2_CHECK(layout.getField(recordBytes(), 3).tryGetInt64(integer) && integer == 65535);
    BINJSON2_CHECK(layout.getField(recordBytes(), 4).kind() == FieldValue::Kind::Int64);
    BINJSON2_CHECK(layout.getField(recordBytes(), 4).tryGetInt64(integer) &&
                   integer == -2147483647 - 1);

    BINJSON2_CHECK(layout.getField(recordBytes(), 5).tryGetInt64(integer) &&
                   integer == 4294967295);
    BINJSON2_CHECK(layout.getField(recordBytes(), 6).tryGetInt64(integer) &&
                   integer == std::numeric_limits<Int64>::min());

    const FieldValue uint64Value = layout.getField(recordBytes(), 7);
    BINJSON2_CHECK(uint64Value.kind() == FieldValue::Kind::UInt64);
    UInt64 big = 0;
    BINJSON2_CHECK(uint64Value.tryGetUInt64(big) && big == std::numeric_limits<UInt64>::max());

    const FieldValue float32Value = layout.getField(recordBytes(), 8);
    BINJSON2_CHECK(float32Value.kind() == FieldValue::Kind::Float32);
    binjson2::Float32 single = 0;
    BINJSON2_CHECK(float32Value.tryGetFloat32(single) && single == 1.25F);
    UInt32 singleBits = 0;
    BINJSON2_CHECK(float32Value.tryGetFloat32Bits(singleBits));
    BINJSON2_CHECK(singleBits == std::bit_cast<UInt32>(1.25F));
    UInt64 doubleBits = 0;
    BINJSON2_CHECK(!float32Value.tryGetFloat64Bits(doubleBits));

    const FieldValue float64Value = layout.getField(recordBytes(), 9);
    BINJSON2_CHECK(float64Value.kind() == FieldValue::Kind::Float64);
    binjson2::Float64 wide = 0;
    BINJSON2_CHECK(float64Value.tryGetFloat64(wide) && wide == -2.5);
    BINJSON2_CHECK(float64Value.tryGetFloat64Bits(doubleBits));
    BINJSON2_CHECK(doubleBits == std::bit_cast<UInt64>(-2.5));
    BINJSON2_CHECK(!float64Value.tryGetFloat32Bits(singleBits));
    BINJSON2_CHECK(!layout.getField(recordBytes(), 0).tryGetFloat32Bits(singleBits));

    BINJSON2_CHECK(layout.getField(recordBytes(), 10).kind() == FieldValue::Kind::Bool);
    BINJSON2_CHECK(layout.getField(recordBytes(), 10).asBool());

    // bool8 stores 1/0.
    BINJSON2_CHECK(layout.setField(bytes(), 10, FieldValue::boolean(false)).has_value());
    BINJSON2_CHECK(record[layout.field(10).offset] == 0);
    BINJSON2_CHECK(layout.setField(bytes(), 10, FieldValue::boolean(true)).has_value());
    BINJSON2_CHECK(record[layout.field(10).offset] == 1);

    // Little-endian, no padding: a uint16 of 0x1234 and an int32 of -2.
    const StructLayout littleEndian =
        StructLayout::create({{"a", FieldType::UInt16}, {"b", FieldType::Int32}});
    ByteVector bytesOfLayout(littleEndian.size(), 0);
    BINJSON2_CHECK(littleEndian
                       .setField(MutableBytes{bytesOfLayout.data(), bytesOfLayout.size()}, 0,
                                 FieldValue::int64(0x1234))
                       .has_value());
    BINJSON2_CHECK(littleEndian
                       .setField(MutableBytes{bytesOfLayout.data(), bytesOfLayout.size()}, 1,
                                 FieldValue::int64(-2))
                       .has_value());
    BINJSON2_CHECK(bytesOfLayout[0] == 0x34);
    BINJSON2_CHECK(bytesOfLayout[1] == 0x12);
    BINJSON2_CHECK(bytesOfLayout[2] == 0xFE);
    BINJSON2_CHECK(bytesOfLayout[3] == 0xFF);
    BINJSON2_CHECK(bytesOfLayout[4] == 0xFF);
    BINJSON2_CHECK(bytesOfLayout[5] == 0xFF);

    // uint64 normalizes to Int64 when it fits, like the C# FromUInt64.
    const FieldValue small = FieldValue::uint64(5);
    BINJSON2_CHECK(small.kind() == FieldValue::Kind::Int64);
    BINJSON2_CHECK(small.tryGetInt64(integer) && integer == 5);
    BINJSON2_CHECK(FieldValue::uint64(UInt64{1} << 63).kind() == FieldValue::Kind::UInt64);
    BINJSON2_CHECK(layout.setField(bytes(), 0, small).has_value()); // 5 fits in an int8

    // Float bits, including a NaN payload, survive unchanged.
    const StructLayout floats = StructLayout::create({{"f", FieldType::Float32}});
    ByteVector floatRecord(floats.size(), 0);
    const auto floatBytes = [&floatRecord]() {
        return MutableBytes{floatRecord.data(), floatRecord.size()};
    };
    BINJSON2_CHECK(floats.setField(floatBytes(), 0, FieldValue::float32Bits(0x7FC00001U))
                       .has_value());
    BINJSON2_CHECK(floatRecord[0] == 0x01);
    BINJSON2_CHECK(floatRecord[1] == 0x00);
    BINJSON2_CHECK(floatRecord[2] == 0xC0);
    BINJSON2_CHECK(floatRecord[3] == 0x7F);
    binjson2::Float32 nan = 0;
    BINJSON2_CHECK(floats.getField(Bytes{floatRecord.data(), floatRecord.size()}, 0)
                       .tryGetFloat32(nan));
    BINJSON2_CHECK(std::bit_cast<UInt32>(nan) == 0x7FC00001U);
}

BINJSON2_TEST(registry_field_value_errors)
{
    const StructLayout layout = allFieldLayout();
    ByteVector record(layout.size(), 0);

    expectSetError(layout, record, 0, FieldValue::int64(128), ErrorCode::NumberOutOfRange,
                   "int8 128");
    expectSetError(layout, record, 0, FieldValue::int64(-129), ErrorCode::NumberOutOfRange,
                   "int8 -129");
    expectSetError(layout, record, 0, FieldValue::float32(1.0F), ErrorCode::TypeMismatch,
                   "int8 from a float");
    expectSetError(layout, record, 0, FieldValue::boolean(true), ErrorCode::TypeMismatch,
                   "int8 from a bool");
    expectSetError(layout, record, 0, FieldValue::uint64(std::numeric_limits<UInt64>::max()),
                   ErrorCode::NumberOutOfRange, "int8 from a big uint64");

    expectSetError(layout, record, 1, FieldValue::int64(-1), ErrorCode::NumberOutOfRange,
                   "uint8 -1");
    expectSetError(layout, record, 1, FieldValue::int64(256), ErrorCode::NumberOutOfRange,
                   "uint8 256");

    expectSetError(layout, record, 2, FieldValue::int64(32768), ErrorCode::NumberOutOfRange,
                   "int16 32768");
    expectSetError(layout, record, 3, FieldValue::int64(-1), ErrorCode::NumberOutOfRange,
                   "uint16 -1");

    expectSetError(layout, record, 4, FieldValue::int64(2147483648LL),
                   ErrorCode::NumberOutOfRange, "int32 2^31");
    expectSetError(layout, record, 5, FieldValue::int64(-1), ErrorCode::NumberOutOfRange,
                   "uint32 -1");

    expectSetError(layout, record, 6, FieldValue::uint64(std::numeric_limits<UInt64>::max()),
                   ErrorCode::NumberOutOfRange, "int64 from uint64 max");

    expectSetError(layout, record, 7, FieldValue::int64(-1), ErrorCode::NumberOutOfRange,
                   "uint64 -1");
    expectSetError(layout, record, 7, FieldValue::float64(1.0), ErrorCode::TypeMismatch,
                   "uint64 from a float");

    expectSetError(layout, record, 8, FieldValue::boolean(true), ErrorCode::TypeMismatch,
                   "float32 from a bool");
    expectSetError(layout, record, 9, FieldValue::boolean(false), ErrorCode::TypeMismatch,
                   "float64 from a bool");
    expectSetError(layout, record, 10, FieldValue::int64(1), ErrorCode::TypeMismatch,
                   "bool8 from an integer");

    // Floats accept every number, with the C# conversion rules.
    BINJSON2_CHECK(layout.setField(MutableBytes{record.data(), record.size()}, 8,
                                   FieldValue::int64(3))
                       .has_value());
    BINJSON2_CHECK(layout.setField(MutableBytes{record.data(), record.size()}, 9,
                                   FieldValue::uint64(UInt64{1} << 63))
                       .has_value());
}

// ---------------------------------------------------------------------------- registry

BINJSON2_TEST(registry_registration)
{
    BINJSON2_CHECK(static_cast<UInt8>(RegisteredKind::Struct) == 1);
    BINJSON2_CHECK(static_cast<UInt8>(RegisteredKind::Extension) == 2);
    BINJSON2_CHECK(binjson2::registeredKindName(RegisteredKind::Struct) == "Struct");
    BINJSON2_CHECK(binjson2::registeredKindName(RegisteredKind::Extension) == "Extension");

    BINJSON2_CHECK(TypeRegistry::isValidName("pt3"));
    BINJSON2_CHECK(TypeRegistry::isValidName("a"));
    BINJSON2_CHECK(TypeRegistry::isValidName(std::string(32, 'z')));
    BINJSON2_CHECK(!TypeRegistry::isValidName(""));
    BINJSON2_CHECK(!TypeRegistry::isValidName(std::string(33, 'z')));
    BINJSON2_CHECK(!TypeRegistry::isValidName("Pt3"));
    BINJSON2_CHECK(!TypeRegistry::isValidName("pt-3"));
    for (const std::string_view reserved :
         {"bin", "guid", "time", "f64", "arr", "struct", "block", "ext"})
    {
        BINJSON2_CHECK_MSG(!TypeRegistry::isValidName(reserved),
                           "reserved name accepted: " + std::string{reserved});
    }

    TypeRegistry registry;
    BINJSON2_CHECK(registry.size() == 0);
    BINJSON2_CHECK(!registry.isSealed());
    BINJSON2_CHECK(registry.find(1) == nullptr);
    BINJSON2_CHECK(registry.findByName("pt3") == nullptr);

    BINJSON2_CHECK(registry.canRegister(1, "pt3"));
    BINJSON2_CHECK(!registry.canRegister(0, "pt3"));
    BINJSON2_CHECK(!registry.canRegister(0x80000000U, "pt3"));
    BINJSON2_CHECK(!registry.canRegister(1, "bin"));

    const StructLayout layout =
        StructLayout::create({{"x", FieldType::Float32},
                              {"y", FieldType::Float32},
                              {"z", FieldType::Float32}});
    const RegisteredType& pt3 = registry.registerStruct(1, "pt3", layout);
    BINJSON2_CHECK(pt3.id() == 1);
    BINJSON2_CHECK(pt3.name() == "pt3");
    BINJSON2_CHECK(pt3.kind() == RegisteredKind::Struct);
    BINJSON2_CHECK(pt3.size() == 12);
    BINJSON2_CHECK(pt3.layout().fieldCount() == 3);
    BINJSON2_CHECK(pt3.toString() == "Struct 1 \"pt3\"");

    const RegisteredType& blob = registry.registerExtension(40, "blob");
    BINJSON2_CHECK(blob.id() == 40);
    BINJSON2_CHECK(blob.name() == "blob");
    BINJSON2_CHECK(blob.kind() == RegisteredKind::Extension);
    BINJSON2_CHECK(blob.size() == 0);
    BINJSON2_CHECK(blob.layout().fieldCount() == 0);
    BINJSON2_CHECK(blob.toString() == "Extension 40 \"blob\"");

    BINJSON2_CHECK(registry.size() == 2);
    BINJSON2_CHECK(&registry.at(0) == &pt3);
    BINJSON2_CHECK(&registry.at(1) == &blob);

    BINJSON2_CHECK(registry.find(1) == &pt3);
    BINJSON2_CHECK(registry.find(40) == &blob);
    BINJSON2_CHECK(registry.find(2) == nullptr);
    BINJSON2_CHECK(registry.findStruct(1) == &pt3);
    BINJSON2_CHECK(registry.findStruct(40) == nullptr);
    BINJSON2_CHECK(registry.findExtension(40) == &blob);
    BINJSON2_CHECK(registry.findExtension(1) == nullptr);
    BINJSON2_CHECK(registry.findByName("pt3") == &pt3);
    BINJSON2_CHECK(registry.findByName("blob") == &blob);
    BINJSON2_CHECK(registry.findByName("nope") == nullptr);

    BINJSON2_CHECK(!registry.canRegister(1, "rec"));
    BINJSON2_CHECK(!registry.canRegister(2, "pt3"));
    BINJSON2_CHECK(registry.canRegister(2, "rec"));

    BINJSON2_CHECK(registry.acceptsRecordSize(1, 12));
    BINJSON2_CHECK(!registry.acceptsRecordSize(1, 8));
    BINJSON2_CHECK(registry.acceptsRecordSize(2, 8));  // unknown id is opaque
    BINJSON2_CHECK(registry.acceptsRecordSize(40, 3)); // an extension has no record size

    registry.seal();
    BINJSON2_CHECK(registry.isSealed());
    BINJSON2_CHECK(!registry.canRegister(2, "rec"));
    registry.seal(); // harmless
    BINJSON2_CHECK(registry.isSealed());
}

// ---------------------------------------------------------------------------- known-size checks

BINJSON2_TEST(registry_known_record_size)
{
    const StructLayout layout =
        StructLayout::create({{"x", FieldType::Float32},
                              {"y", FieldType::Float32},
                              {"z", FieldType::Float32}});
    TypeRegistry registry;
    registry.registerStruct(1, "pt3", layout);
    registry.seal();

    // The predicate the writer asserts, and the two bypasses: an unknown id and an extension.
    BINJSON2_CHECK(registry.acceptsRecordSize(1, 12));
    BINJSON2_CHECK(!registry.acceptsRecordSize(1, 8));
    BINJSON2_CHECK(registry.acceptsRecordSize(99, 8));
    TypeRegistry extensions;
    extensions.registerExtension(7, "blob");
    BINJSON2_CHECK(extensions.acceptsRecordSize(7, 3));

    // A matching raw struct and block are byte-identical with and without the registry.
    std::array<Byte, 12> record{};
    for (Size index = 0; index < record.size(); ++index)
    {
        record[index] = static_cast<Byte>(index);
    }
    const Bytes recordBytes{record.data(), record.size()};

    Writer plain;
    plain.writeStructRaw(1, recordBytes);
    const ByteVector expectedStruct = plain.takeBytes();

    const WriterOptions options = WriterOptions{}.withTypes(&registry);
    BINJSON2_CHECK(options.types() == &registry);
    Writer checked{options};
    BINJSON2_CHECK(checked.options().types() == &registry);
    checked.writeStructRaw(1, recordBytes);
    BINJSON2_CHECK(checked.takeBytes() == expectedStruct);

    std::array<Byte, 24> blockData{};
    for (Size index = 0; index < blockData.size(); ++index)
    {
        blockData[index] = static_cast<Byte>(index);
    }
    Writer plainBlock;
    plainBlock.writeBlockRaw(1, 12, 2, Bytes{blockData.data(), blockData.size()});
    const ByteVector expectedBlock = plainBlock.takeBytes();

    Writer checkedBlock{options};
    checkedBlock.writeBlockRaw(1, 12, 2, Bytes{blockData.data(), blockData.size()});
    BINJSON2_CHECK(checkedBlock.takeBytes() == expectedBlock);

    // An unknown id keeps its bytes with the registry set.
    Writer plainUnknown;
    plainUnknown.writeStructRaw(99, Bytes{record.data(), 4});
    Writer checkedUnknown{options};
    checkedUnknown.writeStructRaw(99, Bytes{record.data(), 4});
    BINJSON2_CHECK(checkedUnknown.takeBytes() == plainUnknown.takeBytes());

    // A matching struct read.
    ByteVector matching{0x10, 0x01, 0x0C};
    matching.insert(matching.end(), record.begin(), record.end());

    Reader matchingReader{asBytes(matching), ReadLimits{}, 0, &registry};
    BINJSON2_CHECK(matchingReader.types() == &registry);
    const auto matchingView = matchingReader.readStruct();
    BINJSON2_REQUIRE(matchingView.has_value());
    BINJSON2_CHECK(matchingView->typeId == 1);
    BINJSON2_CHECK(matchingView->record.size() == 12);
    BINJSON2_CHECK(matchingReader.finish().has_value());

    // A known struct with another size is StructSizeMismatch at the size varint (offset 2).
    ByteVector mismatched{0x10, 0x01, 0x08};
    appendRecord(mismatched, 8, 0);
    {
        Reader reader{asBytes(mismatched), ReadLimits{}, 0, &registry};
        expectFailure(reader.readStruct(), ErrorCode::StructSizeMismatch, LimitKind::None, 2,
                      "struct of 8 bytes for a 12-byte layout");
    }
    {
        Reader reader{asBytes(mismatched), ReadLimits{}, 0, &registry};
        expectFailure(reader.skipValue(), ErrorCode::StructSizeMismatch, LimitKind::None, 2,
                      "skipValue of a mismatched struct");
    }

    // Without a registry the same bytes stay opaque.
    Reader plainMismatched{asBytes(mismatched)};
    const auto plainMismatchedView = plainMismatched.readStruct();
    BINJSON2_REQUIRE(plainMismatchedView.has_value());
    BINJSON2_CHECK(plainMismatchedView->record.size() == 8);
    BINJSON2_CHECK(plainMismatched.finish().has_value());

    // An unknown id is preserved raw even with the registry.
    ByteVector unknownStruct{0x10, 0x63, 0x08};
    appendRecord(unknownStruct, 8, 0);
    Reader unknownReader{asBytes(unknownStruct), ReadLimits{}, 0, &registry};
    const auto unknownView = unknownReader.readStruct();
    BINJSON2_REQUIRE(unknownView.has_value());
    BINJSON2_CHECK(unknownView->typeId == 99);
    BINJSON2_CHECK(unknownView->record.size() == 8);
    BINJSON2_CHECK(unknownReader.finish().has_value());

    // A block of a known struct with the wrong record size fails at its record-size varint.
    ByteVector blockMismatch{0x0F, 0x01, 0x08, 0x01};
    appendRecord(blockMismatch, 8, 0);
    {
        Reader reader{asBytes(blockMismatch), ReadLimits{}, 0, &registry};
        expectFailure(reader.readBlock(), ErrorCode::StructSizeMismatch, LimitKind::None, 2,
                      "block with 8-byte records for a 12-byte layout");
    }
    {
        Reader reader{asBytes(blockMismatch), ReadLimits{}, 0, &registry};
        expectFailure(reader.skipValue(), ErrorCode::StructSizeMismatch, LimitKind::None, 2,
                      "skipValue of a mismatched block");
    }

    Reader plainBlockReader{asBytes(blockMismatch)};
    const auto plainBlockView = plainBlockReader.readBlock();
    BINJSON2_REQUIRE(plainBlockView.has_value());
    BINJSON2_CHECK(plainBlockView->recordSize == 8);
    BINJSON2_CHECK(plainBlockView->count == 1);
    BINJSON2_CHECK(plainBlockReader.finish().has_value());

    // An extension with the same id as a struct is not a record and is not size-checked.
    const ByteVector extension{0x11, 0x01, 0x03, 0xAA, 0xBB, 0xCC};
    Reader extensionReader{asBytes(extension), ReadLimits{}, 0, &registry};
    const auto extensionView = extensionReader.readExtension();
    BINJSON2_REQUIRE(extensionView.has_value());
    BINJSON2_CHECK(extensionView->payload.size() == 3);
    BINJSON2_CHECK(extensionReader.finish().has_value());

    Reader extensionSkip{asBytes(extension), ReadLimits{}, 0, &registry};
    BINJSON2_CHECK(extensionSkip.skipValue().has_value());
    BINJSON2_CHECK(extensionSkip.finish().has_value());
}

} // namespace

int main()
{
    return test_support::runAll();
}

// The legacy BinJson v1 importer and transition exporter (spec/FORMAT.md section 14, ADR 0015).
// The cases follow the C# LegacyV1Tests and add the C++ shapes: the error table of the ADR, the
// extended-type export mapping, `readAny`/`detect` and the sectioned precondition.

#include <binjson2/container/container.hpp>
#include <binjson2/container/document.hpp>
#include <binjson2/container/encode_options.hpp>
#include <binjson2/conversion/converter.hpp>
#include <binjson2/core/errors.hpp>
#include <binjson2/core/format_kind.hpp>
#include <binjson2/dom/array.hpp>
#include <binjson2/dom/block.hpp>
#include <binjson2/dom/extension.hpp>
#include <binjson2/dom/guid.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_value.hpp>
#include <binjson2/dom/typed_array.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/files/file.hpp>
#include <binjson2/io/read_limits.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/io/writer.hpp>
#include <binjson2/legacy/v1.hpp>
#include <binjson2/types/registry.hpp>
#include <binjson2/types/struct_layout.hpp>

#include <dom/tree_ops.hpp>
#include <internal/guid_text.hpp>

#include "support/memory_file_system.hpp"
#include "support/random_dom.hpp"
#include "support/test_support.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using binjson2::Array;
using binjson2::Block;
using binjson2::Byte;
using binjson2::Bytes;
using binjson2::ByteVector;
using binjson2::Converter;
using binjson2::decodeContainer;
using binjson2::detectFormat;
using binjson2::EncodeOptions;
using binjson2::encodeRaw;
using binjson2::encodeSections;
using binjson2::encodeValue;
using binjson2::Error;
using binjson2::ErrorCode;
using binjson2::Extension;
using binjson2::FieldType;
using binjson2::Float32;
using binjson2::FormatKind;
using binjson2::Guid;
using binjson2::Int32;
using binjson2::Int64;
using binjson2::LimitKind;
using binjson2::NumberKind;
using binjson2::Object;
using binjson2::ReadLimits;
using binjson2::Reader;
using binjson2::RegisteredType;
using binjson2::Result;
using binjson2::Section;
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
using binjson2::Writer;
using binjson2::legacy::exportValue;
using binjson2::legacy::import;
using binjson2::legacy::isLegacy;
using test_support::MemoryFileSystem;
using test_support::RandomDom;

// ---------------------------------------------------------------------------- helpers

[[nodiscard]] Bytes bytesOf(const ByteVector& data) noexcept
{
    return Bytes{data.data(), data.size()};
}

[[nodiscard]] String hexOf(Bytes data)
{
    constexpr char Digits[] = "0123456789abcdef";
    String text;
    text.reserve(data.size() * 2);
    for (const Byte value : data)
    {
        text.push_back(Digits[value >> 4]);
        text.push_back(Digits[value & 0x0F]);
    }
    return text;
}

void expectSameBytes(Bytes expected, Bytes actual, StringView what)
{
    const bool same = expected.size() == actual.size() &&
                      (expected.empty() ||
                       std::memcmp(expected.data(), actual.data(), expected.size()) == 0);
    if (!same)
    {
        BINJSON2_CHECK_MSG(false, String{what} + ": expected " + hexOf(expected) + ", got " +
                                      hexOf(actual));
    }
}

// A v1 wire-form builder, the C# LegacyV1Tests.V1 helper.
class V1Writer final {
public:
    V1Writer() = default;
    V1Writer(const V1Writer&) = default;
    V1Writer& operator=(const V1Writer&) = default;
    V1Writer(V1Writer&&) noexcept = default;
    V1Writer& operator=(V1Writer&&) noexcept = default;
    ~V1Writer() = default;

    V1Writer& type(Byte value)
    {
        _bytes.push_back(value);
        return *this;
    }

    V1Writer& int32(Int32 value)
    {
        const auto bits = static_cast<UInt32>(value);
        for (Size index = 0; index < 4; ++index)
        {
            _bytes.push_back(static_cast<Byte>(bits >> (8 * index)));
        }
        return *this;
    }

    V1Writer& int64(Int64 value)
    {
        const auto bits = static_cast<UInt64>(value);
        for (Size index = 0; index < 8; ++index)
        {
            _bytes.push_back(static_cast<Byte>(bits >> (8 * index)));
        }
        return *this;
    }

    V1Writer& raw(std::initializer_list<Byte> values)
    {
        _bytes.insert(_bytes.end(), values.begin(), values.end());
        return *this;
    }

    V1Writer& text(StringView value)
    {
        int32(static_cast<Int32>(value.size()));
        if (value.empty())
        {
            return *this;
        }
        const auto* data = reinterpret_cast<const Byte*>(value.data());
        _bytes.insert(_bytes.end(), data, data + value.size());
        return *this;
    }

    V1Writer& string(StringView value) { return type(0x0D).text(value); }

    [[nodiscard]] ByteVector bytes() const { return _bytes; }

private:
    ByteVector _bytes{};
};

[[nodiscard]] Result<Value> importBytes(const ByteVector& data, ReadLimits limits = {})
{
    return import(bytesOf(data), limits);
}

void expectFailure(const Result<Value>& result, ErrorCode code, Int64 offset, StringView what,
                   LimitKind limit = LimitKind::None)
{
    if (result.has_value())
    {
        BINJSON2_CHECK_MSG(false, String{what} + ": expected an error, but the import succeeded");
        return;
    }
    const Error& error = result.error();
    BINJSON2_CHECK_MSG(error.code() == code,
                       String{what} + ": expected " + String{binjson2::codeName(code)} +
                           ", got " + error.to_string());
    BINJSON2_CHECK_MSG(error.offset() == offset,
                       String{what} + ": expected offset " + std::to_string(offset) + ", got " +
                           std::to_string(error.offset()) + " (" + error.to_string() + ")");
    BINJSON2_CHECK_MSG(error.limit() == limit,
                       String{what} + ": expected limit " + String{binjson2::limitName(limit)} +
                           ", got " + String{binjson2::limitName(error.limit())});
}

// What survives a v1 round trip (the C# LegacyV1Tests.Lossy): guids become their D string,
// timestamps Int64 milliseconds, typed arrays normal arrays, opaque registered types binary.
[[nodiscard]] Value lossy(const Value& value)
{
    switch (value.kind())
    {
        case Value::Kind::TypedArray:
            return lossy(Value::array((*value.asTypedArray())->toArray()));
        case Value::Kind::Struct:
            return Value::binary((*value.asStruct())->data());
        case Value::Kind::Block:
            return Value::binary((*value.asBlock())->data());
        case Value::Kind::Extension:
            return Value::binary((*value.asExtension())->payload());
        case Value::Kind::Guid:
            return Value::string(binjson2::detail::formatGuid(*value.asGuid()));
        case Value::Kind::Timestamp:
            return Value::int64(*value.asTimestamp());
        case Value::Kind::Array:
        {
            const Array& source = **value.asArray();
            auto copy = std::make_shared<Array>(source.size());
            for (const Value& item : source.items())
            {
                copy->add(lossy(item));
            }
            return Value::array(std::move(copy));
        }
        case Value::Kind::Object:
        {
            const Object& source = **value.asObject();
            auto copy = std::make_shared<Object>(source.size());
            for (const Object::Field& field : source.fields())
            {
                copy->set(field.key, lossy(field.value));
            }
            return Value::object(std::move(copy));
        }
        default:
            return value;
    }
}

// ---------------------------------------------------------------------------- typed fixtures

// Three packed floats, 12 bytes (the C# TypeRegistryTests.Vec3).
struct Vec3 final {
    Float32 x;
    Float32 y;
    Float32 z;
};

// A converter-backed extension payload (the C# TypeRegistryTests tag).
struct Tag final {
    String name;
    Int32 level = 0;
};

class TagConverter final : public Converter<Tag> {
public:
    void write(Writer& writer, const Tag& value) const override
    {
        writer.beginObject(2);
        writer.key("name");
        writer.writeString(value.name);
        writer.key("level");
        writer.writeInt64(value.level);
        writer.endObject();
    }

    [[nodiscard]] Result<Tag> read(Reader& reader) const override
    {
        const auto count = reader.beginObject();
        if (!count)
        {
            return std::unexpected(count.error());
        }
        Tag tag;
        for (Size index = 0; index < *count; ++index)
        {
            const auto key = reader.readKey();
            if (!key)
            {
                return std::unexpected(key.error());
            }
            if (*key == "name")
            {
                const auto text = reader.readStringView();
                if (!text)
                {
                    return std::unexpected(text.error());
                }
                tag.name = String{*text};
            }
            else if (*key == "level")
            {
                const auto level = reader.readInt64();
                if (!level)
                {
                    return std::unexpected(level.error());
                }
                tag.level = static_cast<Int32>(*level);
            }
            else
            {
                const auto status = reader.skipValue();
                if (!status)
                {
                    return std::unexpected(status.error());
                }
            }
        }
        const auto status = reader.endObject();
        if (!status)
        {
            return std::unexpected(status.error());
        }
        return tag;
    }
};

// vec3 (id 1), a converter extension (40) and a converterless extension (41).
struct Types final {
    TypeRegistry registry;
    const RegisteredType* vec3 = nullptr;
    const RegisteredType* tag = nullptr;
    const RegisteredType* blob = nullptr;

    explicit Types(TagConverter& converter)
    {
        static const StructLayout Layout =
            StructLayout::create({{"x", FieldType::Float32},
                                  {"y", FieldType::Float32},
                                  {"z", FieldType::Float32}});
        vec3 = &registry.registerStruct<Vec3>(1, "vec3", Layout);
        tag = &registry.registerExtension<Tag>(40, "tag", converter);
        blob = &registry.registerExtension(41, "blob");
        registry.seal();
    }

    Types(const Types&) = delete;
    Types& operator=(const Types&) = delete;
    Types(Types&&) = delete;
    Types& operator=(Types&&) = delete;
    ~Types() = default;
};

// The little-endian record of a Vec3 (spec/FORMAT.md section 7.1).
[[nodiscard]] std::array<Byte, 12> vec3Record(const Vec3& value)
{
    std::array<Byte, 12> record{};
    const std::array<Float32, 3> fields{value.x, value.y, value.z};
    for (Size field = 0; field < fields.size(); ++field)
    {
        const UInt32 bits = std::bit_cast<UInt32>(fields[field]);
        for (Size byte = 0; byte < 4; ++byte)
        {
            record[field * 4 + byte] = static_cast<Byte>(bits >> (8 * byte));
        }
    }
    return record;
}

// ---------------------------------------------------------------------------- detection

BINJSON2_TEST(legacy_is_legacy_accepts_the_type_range)
{
    for (UInt32 value = 0x00; value <= 0x10; ++value)
    {
        const std::array<Byte, 1> data{static_cast<Byte>(value)};
        BINJSON2_CHECK_MSG(isLegacy(Bytes{data.data(), data.size()}),
                           "byte " + std::to_string(value) + " must be a legacy first byte");
    }
    const std::array<Byte, 1> above{0x11};
    BINJSON2_CHECK(!isLegacy(Bytes{above.data(), above.size()}));
    const std::array<Byte, 1> magic{0x42};
    BINJSON2_CHECK(!isLegacy(Bytes{magic.data(), magic.size()}));
    BINJSON2_CHECK(!isLegacy(Bytes{}));
}

BINJSON2_TEST(legacy_detect_reports_v1_v2_and_foreign)
{
    const std::array<Byte, 1> legacyNull{0x00};
    const std::array<Byte, 1> legacyBinary{0x10};
    const std::array<Byte, 1> foreign{0x11};
    BINJSON2_CHECK(detectFormat(Bytes{}) == FormatKind::Unknown);
    BINJSON2_CHECK(detectFormat(Bytes{legacyNull.data(), legacyNull.size()}) ==
                   FormatKind::LegacyV1);
    BINJSON2_CHECK(detectFormat(Bytes{legacyBinary.data(), legacyBinary.size()}) ==
                   FormatKind::LegacyV1);
    BINJSON2_CHECK(detectFormat(Bytes{foreign.data(), foreign.size()}) == FormatKind::Unknown);

    const ByteVector file = encodeRaw(bytesOf(encodeValue(Value::int64(7))), EncodeOptions{});
    BINJSON2_CHECK(detectFormat(bytesOf(file)) == FormatKind::Container);
}

// ---------------------------------------------------------------------------- import

BINJSON2_TEST(legacy_imports_every_type)
{
    V1Writer builder;
    builder.type(0x0F).int32(15);
    builder.text("null").type(0x00);
    builder.text("f").type(0x01);
    builder.text("t").type(0x02);
    builder.text("i8").type(0x03).raw({0xFF});
    builder.text("i16").type(0x04).raw({0x00, 0x80});
    builder.text("i32").type(0x05).int32(-5);
    builder.text("i64").type(0x06).int64(std::numeric_limits<Int64>::min());
    builder.text("u8").type(0x07).raw({0xFF});
    builder.text("u16").type(0x08).raw({0xFF, 0xFF});
    builder.text("u32").type(0x09).raw({0xFF, 0xFF, 0xFF, 0xFF});
    builder.text("u64").type(0x0A).raw({0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF});
    builder.text("f32").type(0x0B).raw({0x00, 0x00, 0xC0, 0x3F}); // 1.5f
    builder.text("f64").type(0x0C).raw({0x9A, 0x99, 0x99, 0x99, 0x99, 0x99, 0xB9, 0x3F});
    builder.text("s").string("ñandú");
    builder.text("list").type(0x0E).int32(2).type(0x10).int32(2).raw({7, 8}).string("");

    const ByteVector v1 = builder.bytes();
    BINJSON2_REQUIRE(isLegacy(bytesOf(v1)));

    const auto imported = importBytes(v1);
    BINJSON2_REQUIRE_MSG(imported.has_value(), imported.error().to_string());
    const auto object = imported->asObject();
    BINJSON2_REQUIRE(object.has_value());
    BINJSON2_REQUIRE((*object)->size() == 15);

    const Object& fields = **object;
    BINJSON2_CHECK(fields.at("null").isNull());
    BINJSON2_CHECK(fields.at("f").asBool() == false);
    BINJSON2_CHECK(fields.at("t").asBool() == true);
    BINJSON2_CHECK(fields.at("i8").asInt32() == -1);
    BINJSON2_CHECK(fields.at("i16").asInt32() == -32768);
    BINJSON2_CHECK(fields.at("i32").asInt32() == -5);
    BINJSON2_CHECK(fields.at("i64").asInt64() == std::numeric_limits<Int64>::min());
    BINJSON2_CHECK(fields.at("u8").asInt32() == 255);
    BINJSON2_CHECK(fields.at("u16").asInt32() == 65535);
    BINJSON2_CHECK(fields.at("u32").asUInt32() == 0xFFFFFFFFu);
    BINJSON2_CHECK(fields.at("u64").asUInt64() == std::numeric_limits<UInt64>::max());
    BINJSON2_CHECK(fields.at("f32").numberKind() == NumberKind::Float32);
    BINJSON2_CHECK(fields.at("f64").numberKind() == NumberKind::Float64);
    BINJSON2_CHECK(fields.at("s").asString() == StringView{"ñandú"});

    const auto list = fields.at("list").asArray();
    BINJSON2_REQUIRE(list.has_value());
    BINJSON2_REQUIRE((*list)->size() == 2);
    const auto binary = (*list)->at(0).asBinary();
    BINJSON2_REQUIRE(binary.has_value());
    const std::array<Byte, 2> expectedBinary{7, 8};
    expectSameBytes(Bytes{expectedBinary.data(), expectedBinary.size()}, *binary, "list[0]");
    BINJSON2_CHECK((*list)->at(1).asString() == StringView{});
}

BINJSON2_TEST(legacy_duplicate_keys_keep_the_last_value)
{
    V1Writer builder;
    builder.type(0x0F).int32(3);
    builder.text("a").type(0x05).int32(1);
    builder.text("b").type(0x05).int32(2);
    builder.text("a").type(0x05).int32(3);

    Int32 duplicates = -1;
    const auto imported = import(bytesOf(builder.bytes()), {}, &duplicates);
    BINJSON2_REQUIRE(imported.has_value());
    BINJSON2_CHECK(duplicates == 1);

    const auto object = imported->asObject();
    BINJSON2_REQUIRE(object.has_value());
    BINJSON2_CHECK((*object)->size() == 2);
    BINJSON2_CHECK_MSG((*object)->keyAt(0) == "a", "the first position is kept, as v1 did");
    BINJSON2_CHECK((*object)->at("a").asInt32() == 3);
    BINJSON2_CHECK((*object)->at("b").asInt32() == 2);

    // Nested duplicates count too, and a null out pointer is allowed.
    V1Writer nested;
    nested.type(0x0E).int32(1);
    nested.type(0x0F).int32(2).text("a").type(0x00).text("a").type(0x01);
    Int32 nestedDuplicates = 0;
    const auto nestedImport = import(bytesOf(nested.bytes()), {}, &nestedDuplicates);
    BINJSON2_REQUIRE(nestedImport.has_value());
    BINJSON2_CHECK(nestedDuplicates == 1);
    BINJSON2_CHECK(importBytes(nested.bytes()).has_value());
}

BINJSON2_TEST(legacy_non_positive_lengths_mean_empty)
{
    V1Writer builder;
    builder.type(0x0E).int32(4);
    builder.type(0x0D).int32(-1); // string, negative length
    builder.type(0x0E).int32(-7); // array, negative count
    builder.type(0x0E).int32(0);  // array, zero count
    builder.type(0x10).int32(-3); // binary, negative length

    const auto imported = importBytes(builder.bytes());
    BINJSON2_REQUIRE(imported.has_value());
    const auto list = imported->asArray();
    BINJSON2_REQUIRE(list.has_value());
    BINJSON2_REQUIRE((*list)->size() == 4);
    BINJSON2_CHECK((*list)->at(0).asString() == StringView{});

    const auto negativeArray = (*list)->at(1).asArray();
    BINJSON2_REQUIRE(negativeArray.has_value());
    BINJSON2_CHECK((*negativeArray)->size() == 0);
    const auto zeroArray = (*list)->at(2).asArray();
    BINJSON2_REQUIRE(zeroArray.has_value());
    BINJSON2_CHECK((*zeroArray)->size() == 0);
    const auto negativeBinary = (*list)->at(3).asBinary();
    BINJSON2_REQUIRE(negativeBinary.has_value());
    BINJSON2_CHECK(negativeBinary->empty());
}

BINJSON2_TEST(legacy_rejects_empty_non_legacy_and_unknown_type)
{
    expectFailure(import(Bytes{}), ErrorCode::Truncated, 0, "empty");
    const std::array<Byte, 1> foreign{0x42};
    const auto notLegacy = import(Bytes{foreign.data(), foreign.size()});
    expectFailure(notLegacy, ErrorCode::LegacyFormat, 0, "not legacy");
    BINJSON2_REQUIRE(!notLegacy.has_value());
    BINJSON2_CHECK_MSG(notLegacy.error().detail() ==
                           "First byte 0x42 is not a legacy BinJson type.",
                       notLegacy.error().to_string());

    V1Writer unknown;
    unknown.type(0x11);
    expectFailure(importBytes(unknown.bytes()), ErrorCode::LegacyFormat, 0, "0x11 first byte");

    V1Writer badElement;
    badElement.type(0x0E).int32(1).type(0x42);
    const auto bad = importBytes(badElement.bytes());
    expectFailure(bad, ErrorCode::BadTag, 5, "unknown element type");
    BINJSON2_REQUIRE(!bad.has_value());
    BINJSON2_CHECK_MSG(bad.error().detail() == "Unknown legacy type 0x42.",
                       bad.error().to_string());

    V1Writer badArrayType;
    badArrayType.type(0x0E).int32(1).type(0x20);
    expectFailure(importBytes(badArrayType.bytes()), ErrorCode::BadTag, 5, "0x20 element");
}

BINJSON2_TEST(legacy_rejects_truncated_values)
{
    // Every fixed-size payload cut by the end of the data reports the value's start.
    const std::array<Byte, 8> fixedTypes{0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A};
    const std::array<Size, 8> fixedSizes{1, 2, 4, 8, 1, 2, 4, 8};
    for (Size index = 0; index < fixedTypes.size(); ++index)
    {
        V1Writer builder;
        builder.type(fixedTypes[index]);
        for (Size byte = 0; byte + 1 < fixedSizes[index]; ++byte)
        {
            builder.raw({0x00});
        }
        expectFailure(importBytes(builder.bytes()), ErrorCode::Truncated, 0,
                      "cut fixed payload");
    }
    for (const Byte type : {Byte{0x0B}, Byte{0x0C}})
    {
        expectFailure(importBytes(V1Writer{}.type(type).raw({0x00, 0x00}).bytes()),
                      ErrorCode::Truncated, 0, "cut float");
    }

    // A cut length field, a cut string body and a cut count field.
    expectFailure(importBytes(V1Writer{}.type(0x0D).raw({0x00, 0x00}).bytes()),
                  ErrorCode::Truncated, 0, "cut string length");
    expectFailure(importBytes(V1Writer{}.type(0x0D).int32(4).raw({0x61}).bytes()),
                  ErrorCode::Truncated, 0, "cut string body");
    expectFailure(importBytes(V1Writer{}.type(0x0E).raw({0x01}).bytes()), ErrorCode::Truncated, 0,
                  "cut array count");

    // A truncated nested value reports the element's start, not the root's.
    expectFailure(importBytes(V1Writer{}.type(0x0E).int32(1).type(0x05).raw({1, 2}).bytes()),
                  ErrorCode::Truncated, 5, "cut element");

    // An object field whose key body is cut (the count check guarantees the 4-byte length is
    // present once the count passes).
    expectFailure(importBytes(V1Writer{}.type(0x0F).int32(1).int32(4).raw({0x61}).bytes()),
                  ErrorCode::Truncated, 5, "cut key body");

    // A count whose minimum bytes exceed the data left is checked before allocating.
    V1Writer many;
    many.type(0x0F).int32(3).text("a").type(0x00).text("b").type(0x00);
    const auto declared = importBytes(many.bytes());
    expectFailure(declared, ErrorCode::Truncated, 0, "object count over the bytes left");
    BINJSON2_REQUIRE(!declared.has_value());
    BINJSON2_CHECK_MSG(declared.error().detail() == "3 entries declared, only 12 bytes left.",
                       declared.error().to_string());
}

BINJSON2_TEST(legacy_rejects_trailing_bytes)
{
    const auto result = importBytes(V1Writer{}.type(0x00).type(0x00).bytes());
    expectFailure(result, ErrorCode::TrailingBytes, 1, "trailing byte");
    BINJSON2_REQUIRE(!result.has_value());
    BINJSON2_CHECK_MSG(result.error().detail() == "1 bytes after the root value.",
                       result.error().to_string());
}

BINJSON2_TEST(legacy_enforces_depth)
{
    V1Writer builder;
    for (int level = 0; level < 10; ++level)
    {
        builder.type(0x0E).int32(1);
    }
    builder.type(0x00);
    const ByteVector deep = builder.bytes();

    // The tenth array is the one whose own depth (10) exceeds the limit of 9, at offset 45.
    const auto limited = importBytes(deep, ReadLimits{}.withMaxDepth(9));
    expectFailure(limited, ErrorCode::LimitExceeded, 45, "depth limit", LimitKind::Depth);
    BINJSON2_REQUIRE(!limited.has_value());
    BINJSON2_CHECK_MSG(limited.error().detail() == "Nesting deeper than 9.",
                       limited.error().to_string());

    const auto accepted = importBytes(deep, ReadLimits{}.withMaxDepth(10));
    BINJSON2_CHECK(accepted.has_value());
}

BINJSON2_TEST(legacy_enforces_nodes)
{
    V1Writer builder;
    builder.type(0x0E).int32(2).type(0x00).type(0x00);
    const auto limited = importBytes(builder.bytes(), ReadLimits{}.withMaxNodes(2));
    expectFailure(limited, ErrorCode::LimitExceeded, 6, "nodes limit", LimitKind::Nodes);
    BINJSON2_REQUIRE(!limited.has_value());
    BINJSON2_CHECK_MSG(limited.error().detail() == "More than 2 values.",
                       limited.error().to_string());

    // Three values are accepted by a limit of three.
    BINJSON2_CHECK(importBytes(builder.bytes(), ReadLimits{}.withMaxNodes(3)).has_value());
}

BINJSON2_TEST(legacy_enforces_string_and_binary_limits)
{
    const auto stringLimit =
        importBytes(V1Writer{}.string("abcdef").bytes(), ReadLimits{}.withMaxStringBytes(5));
    expectFailure(stringLimit, ErrorCode::LimitExceeded, 0, "string limit",
                  LimitKind::StringBytes);
    BINJSON2_REQUIRE(!stringLimit.has_value());
    BINJSON2_CHECK_MSG(stringLimit.error().detail() == "String of 6 bytes, the limit is 5.",
                       stringLimit.error().to_string());

    const auto binaryLimit = importBytes(
        V1Writer{}.type(0x10).int32(6).raw({1, 2, 3, 4, 5, 6}).bytes(),
        ReadLimits{}.withMaxBinaryBytes(5));
    expectFailure(binaryLimit, ErrorCode::LimitExceeded, 0, "binary limit",
                  LimitKind::BinaryBytes);
    BINJSON2_REQUIRE(!binaryLimit.has_value());
    BINJSON2_CHECK_MSG(binaryLimit.error().detail() == "Binary of 6 bytes, the limit is 5.",
                       binaryLimit.error().to_string());

    // Object keys use the string limit too and report the key length field's offset.
    const auto keyLimit =
        importBytes(V1Writer{}.type(0x0F).int32(1).text("abcdef").type(0x00).bytes(),
                    ReadLimits{}.withMaxStringBytes(5));
    expectFailure(keyLimit, ErrorCode::LimitExceeded, 5, "key limit", LimitKind::StringBytes);
}

BINJSON2_TEST(legacy_enforces_container_and_decoded_limits)
{
    V1Writer huge;
    huge.type(0x0E).int32(std::numeric_limits<Int32>::max());
    const auto count = importBytes(huge.bytes());
    expectFailure(count, ErrorCode::LimitExceeded, 0, "count limit", LimitKind::ContainerCount);
    BINJSON2_REQUIRE(!count.has_value());
    BINJSON2_CHECK_MSG(count.error().detail() == "2147483647 entries, the limit is 1048576.",
                       count.error().to_string());

    V1Writer countLimited;
    countLimited.type(0x0F).int32(2).text("a").type(0x00).text("b").type(0x00);
    expectFailure(importBytes(countLimited.bytes(), ReadLimits{}.withMaxContainerCount(1)),
                  ErrorCode::LimitExceeded, 0, "object count limit", LimitKind::ContainerCount);

    const auto decoded = importBytes(V1Writer{}.string("legacy").bytes(),
                                     ReadLimits{}.withMaxDecodedBytes(5));
    expectFailure(decoded, ErrorCode::LimitExceeded, 0, "decoded limit", LimitKind::DecodedBytes);
    BINJSON2_REQUIRE(!decoded.has_value());
    BINJSON2_CHECK_MSG(decoded.error().detail() == "Legacy document of 11 bytes over the limit.",
                       decoded.error().to_string());
}

BINJSON2_TEST(legacy_rejects_invalid_utf8)
{
    V1Writer builder;
    builder.type(0x0D).int32(1).raw({0xFF});
    const auto invalid = importBytes(builder.bytes());
    expectFailure(invalid, ErrorCode::InvalidUtf8, 5, "invalid string");
    BINJSON2_REQUIRE(!invalid.has_value());
    BINJSON2_CHECK_MSG(invalid.error().detail() == "Invalid UTF-8 in a legacy string.",
                       invalid.error().to_string());

    // A key is validated the same way.
    V1Writer key;
    key.type(0x0F).int32(1).int32(1).raw({0xC0}).type(0x00);
    expectFailure(importBytes(key.bytes()), ErrorCode::InvalidUtf8, 9, "invalid key");

    // With validation off the port keeps the raw bytes (Q-009, the documented divergence).
    const auto raw = importBytes(builder.bytes(), ReadLimits{}.withValidateUtf8(false));
    BINJSON2_REQUIRE(raw.has_value());
    const auto text = raw->asString();
    BINJSON2_REQUIRE(text.has_value());
    BINJSON2_CHECK(text->size() == 1);
    BINJSON2_CHECK(static_cast<UInt8>((*text)[0]) == 0xFF);
}

BINJSON2_TEST(legacy_fuzz_only_reports_format_errors)
{
    const auto original = exportValue(RandomDom{7, false}.next());
    BINJSON2_REQUIRE(original.has_value());
    BINJSON2_REQUIRE(!original->empty());

    UInt64 state = 3;
    const auto nextRandom = [&state]() {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return state >> 11;
    };

    for (Int32 iteration = 0; iteration < 2000; ++iteration)
    {
        ByteVector data = *original;
        const Size mutations = 1 + static_cast<Size>(nextRandom() % 3);
        for (Size mutation = 0; mutation < mutations; ++mutation)
        {
            data[static_cast<Size>(nextRandom() % data.size())] =
                static_cast<Byte>(nextRandom() & 0xFF);
        }

        const auto imported = importBytes(data, ReadLimits::Save);
        if (imported.has_value())
        {
            continue;
        }
        const ErrorCode code = imported.error().code();
        const bool formatError = code == ErrorCode::Truncated || code == ErrorCode::LegacyFormat ||
                                 code == ErrorCode::BadTag || code == ErrorCode::InvalidUtf8 ||
                                 code == ErrorCode::LimitExceeded ||
                                 code == ErrorCode::TrailingBytes;
        BINJSON2_CHECK_MSG(formatError, "a fuzzed v1 document reported " +
                                            String{binjson2::codeName(code)} + ": " +
                                            imported.error().to_string());
    }
}

// ---------------------------------------------------------------------------- export

BINJSON2_TEST(legacy_export_then_import)
{
    for (int seed = 0; seed < 200; ++seed)
    {
        RandomDom generator{static_cast<UInt64>(seed), false};
        const Value value = generator.next();
        const auto exported = exportValue(value);
        BINJSON2_REQUIRE_MSG(exported.has_value(),
                             "seed " + std::to_string(seed) + ": " + exported.error().to_string());
        const auto back = importBytes(*exported);
        BINJSON2_REQUIRE_MSG(back.has_value(),
                             "seed " + std::to_string(seed) + ": " + back.error().to_string());
        BINJSON2_CHECK_MSG(lossy(value).equals(*back), "seed " + std::to_string(seed));
    }
}

BINJSON2_TEST(legacy_export_uses_int32_when_it_fits)
{
    const auto exportInt = [](const Value& value) {
        const auto exported = exportValue(value);
        BINJSON2_CHECK(exported.has_value());
        return exported.has_value() ? *exported : ByteVector{};
    };

    const ByteVector seven = V1Writer{}.type(0x05).int32(7).bytes();
    expectSameBytes(bytesOf(seven), bytesOf(exportInt(Value::int64(7))), "7");

    const ByteVector minusOne = V1Writer{}.type(0x05).int32(-1).bytes();
    expectSameBytes(bytesOf(minusOne), bytesOf(exportInt(Value::int64(-1))), "-1");

    const ByteVector intMax =
        V1Writer{}.type(0x05).int32(std::numeric_limits<Int32>::max()).bytes();
    expectSameBytes(bytesOf(intMax),
                    bytesOf(exportInt(Value::int64(std::numeric_limits<Int32>::max()))), "max");

    const ByteVector intMin =
        V1Writer{}.type(0x05).int32(std::numeric_limits<Int32>::min()).bytes();
    expectSameBytes(bytesOf(intMin),
                    bytesOf(exportInt(Value::int64(std::numeric_limits<Int32>::min()))), "min");

    const ByteVector above = V1Writer{}.type(0x06).int64(Int64{1} << 40).bytes();
    expectSameBytes(bytesOf(above), bytesOf(exportInt(Value::int64(Int64{1} << 40))), "1<<40");

    const ByteVector below =
        V1Writer{}.type(0x06).int64(Int64{std::numeric_limits<Int32>::min()} - 1).bytes();
    expectSameBytes(
        bytesOf(below),
        bytesOf(exportInt(Value::int64(Int64{std::numeric_limits<Int32>::min()} - 1))),
        "int min - 1");

    const ByteVector big =
        V1Writer{}.type(0x0A).raw({0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}).bytes();
    expectSameBytes(bytesOf(big),
                    bytesOf(exportInt(Value::uint64(std::numeric_limits<UInt64>::max()))),
                    "uint64 max");
}

BINJSON2_TEST(legacy_export_maps_extended_types)
{
    // A guid becomes its .NET D string.
    const std::array<Byte, 16> canonical{0x33, 0x22, 0x11, 0x00, 0x55, 0x44, 0x77, 0x66,
                                         0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    const Guid guid = Guid::fromBytes(Bytes{canonical.data(), canonical.size()});
    const auto guidBytes = exportValue(Value::guid(guid));
    BINJSON2_REQUIRE(guidBytes.has_value());
    const ByteVector guidExpected =
        V1Writer{}.string("00112233-4455-6677-8899-aabbccddeeff").bytes();
    expectSameBytes(bytesOf(guidExpected), bytesOf(*guidBytes), "guid");

    // A timestamp is Int64 milliseconds.
    const auto timestamp = exportValue(Value::timestamp(1793440800000LL));
    BINJSON2_REQUIRE(timestamp.has_value());
    const ByteVector timestampExpected = V1Writer{}.type(0x06).int64(1793440800000LL).bytes();
    expectSameBytes(bytesOf(timestampExpected), bytesOf(*timestamp), "timestamp");

    // A typed array becomes a normal array.
    const std::array<Int64, 2> integers{1, 2};
    auto typed = std::make_shared<TypedArray>(TypedArray::fromInt64(
        std::span<const Int64>{integers.data(), integers.size()}));
    const auto typedBytes = exportValue(Value::typedArray(typed));
    BINJSON2_REQUIRE(typedBytes.has_value());
    const ByteVector typedExpected =
        V1Writer{}.type(0x0E).int32(2).type(0x05).int32(1).type(0x05).int32(2).bytes();
    expectSameBytes(bytesOf(typedExpected), bytesOf(*typedBytes), "typed array");

    TagConverter converter;
    Types types{converter};
    const Vec3 vec{1.5f, 2.5f, 3.5f};
    const std::array<Byte, 12> record = vec3Record(vec);

    // A known struct becomes an object, a known block an array of objects.
    auto recordValue =
        std::make_shared<StructValue>(StructValue::fromRaw(1, Bytes{record.data(), record.size()},
                                                          types.vec3));
    const auto structBytes = exportValue(Value::structValue(recordValue));
    BINJSON2_REQUIRE(structBytes.has_value());
    const auto structBack = importBytes(*structBytes);
    BINJSON2_REQUIRE(structBack.has_value());
    const auto object = structBack->asObject();
    BINJSON2_REQUIRE(object.has_value());
    BINJSON2_REQUIRE((*object)->size() == 3);
    BINJSON2_CHECK((*object)->at("x").asFloat32() == 1.5f);
    BINJSON2_CHECK((*object)->at("y").asFloat32() == 2.5f);
    BINJSON2_CHECK((*object)->at("z").asFloat32() == 3.5f);

    const std::array<Byte, 24> records{};
    auto blockValue = std::make_shared<Block>(
        Block::fromRaw(1, 12, 2, Bytes{records.data(), records.size()}, types.vec3));
    const auto blockBytes = exportValue(Value::block(blockValue));
    BINJSON2_REQUIRE(blockBytes.has_value());
    const auto blockBack = importBytes(*blockBytes);
    BINJSON2_REQUIRE(blockBack.has_value());
    const auto blockArray = blockBack->asArray();
    BINJSON2_REQUIRE(blockArray.has_value());
    BINJSON2_REQUIRE((*blockArray)->size() == 2);
    const auto firstRecord = (*blockArray)->at(0).asObject();
    BINJSON2_REQUIRE(firstRecord.has_value());
    BINJSON2_CHECK((*firstRecord)->size() == 3);

    // An opaque struct and block become their binary payload.
    const std::array<Byte, 4> opaqueData{0, 0, 0, 0};
    auto opaqueRecord = std::make_shared<StructValue>(
        StructValue::fromRaw(2, Bytes{opaqueData.data(), opaqueData.size()}, nullptr));
    const auto opaqueStructBytes = exportValue(Value::structValue(opaqueRecord));
    BINJSON2_REQUIRE(opaqueStructBytes.has_value());
    const ByteVector opaqueStructExpected =
        V1Writer{}.type(0x10).int32(4).raw({0, 0, 0, 0}).bytes();
    expectSameBytes(bytesOf(opaqueStructExpected), bytesOf(*opaqueStructBytes),
                    "opaque struct");

    auto opaqueBlock = std::make_shared<Block>(
        Block::fromRaw(2, 2, 2, Bytes{opaqueData.data(), opaqueData.size()}, nullptr));
    const auto opaqueBlockBytes = exportValue(Value::block(opaqueBlock));
    BINJSON2_REQUIRE(opaqueBlockBytes.has_value());
    expectSameBytes(bytesOf(opaqueStructExpected), bytesOf(*opaqueBlockBytes), "opaque block");

    // A converter extension writes its payload value; a converterless one writes binary.
    auto tag = std::make_shared<Extension>(Extension::fromTyped(*types.tag, Tag{String{"n"}, 3}));
    const auto tagBytes = exportValue(Value::extension(tag));
    BINJSON2_REQUIRE(tagBytes.has_value());
    const auto tagBack = importBytes(*tagBytes);
    BINJSON2_REQUIRE(tagBack.has_value());
    const auto tagObject = tagBack->asObject();
    BINJSON2_REQUIRE(tagObject.has_value());
    BINJSON2_CHECK((*tagObject)->at("name").asString() == StringView{"n"});
    BINJSON2_CHECK((*tagObject)->at("level").asInt32() == 3);

    const std::array<Byte, 2> blobData{0, 0};
    auto blob = std::make_shared<Extension>(
        Extension::fromRaw(41, Bytes{blobData.data(), blobData.size()}, types.blob));
    const auto blobBytes = exportValue(Value::extension(blob));
    BINJSON2_REQUIRE(blobBytes.has_value());
    const ByteVector blobExpected = V1Writer{}.type(0x10).int32(2).raw({0, 0}).bytes();
    expectSameBytes(bytesOf(blobExpected), bytesOf(*blobBytes), "opaque extension");

    // A converter extension whose payload is not a value falls back to binary (the C# catch).
    // 0x20 is a reserved v2 tag, so it cannot be decoded as a bare value.
    const std::array<Byte, 1> reserved{0x20};
    auto brokenTag = std::make_shared<Extension>(
        Extension::fromRaw(40, Bytes{reserved.data(), reserved.size()}, types.tag));
    const auto brokenBytes = exportValue(Value::extension(brokenTag));
    BINJSON2_REQUIRE(brokenBytes.has_value());
    const ByteVector brokenExpected = V1Writer{}.type(0x10).int32(1).raw({0x20}).bytes();
    expectSameBytes(bytesOf(brokenExpected), bytesOf(*brokenBytes), "broken payload");
}

BINJSON2_TEST(legacy_export_depth_constants)
{
    BINJSON2_CHECK(binjson2::detail::MaxTreeDepth == 1000);
    BINJSON2_CHECK(binjson2::detail::ExtensionDepthCost == binjson2::detail::MaxTreeDepth / 32);
    BINJSON2_CHECK(binjson2::detail::ExtensionDepthCost * 32 <= binjson2::detail::MaxTreeDepth);
    BINJSON2_CHECK(binjson2::detail::ExtensionDepthCost * 33 > binjson2::detail::MaxTreeDepth);

    // A deep tree inside the read-limit range still exports (the guard is not over-eager).
    // The exact 1000-level boundary is a precondition rather than a stack guarantee (the export
    // recurses on the C stack like deepClone/encodeValue, ADR 0008), so it is not executed.
    Value tree = Value{};
    for (Size level = 0; level < 100; ++level)
    {
        auto parent = std::make_shared<Array>(1);
        parent->add(std::move(tree));
        tree = Value::array(std::move(parent));
    }
    const auto exported = exportValue(tree);
    BINJSON2_REQUIRE(exported.has_value());
    BINJSON2_CHECK(!exported->empty());
}

// ---------------------------------------------------------------------------- files

BINJSON2_TEST(legacy_read_any_imports_both_formats)
{
    MemoryFileSystem fs;
    auto object = std::make_shared<Object>();
    object->set("version", Value::int64(1));
    object->set("text", Value::string("v"));
    const Value tree = Value::object(std::move(object));
    fs.set("a.bj2", encodeRaw(bytesOf(encodeValue(tree)), EncodeOptions{}));

    const ByteVector legacy = V1Writer{}.string("legacy").bytes();
    fs.set("b.bjson", legacy);

    const auto container = binjson2::readAny("a.bj2", {}, &fs);
    BINJSON2_REQUIRE_MSG(container.has_value(), "the v2 file must read");
    BINJSON2_CHECK(container->equals(tree));

    const auto v1 = binjson2::readAny("b.bjson", {}, &fs);
    BINJSON2_REQUIRE_MSG(v1.has_value(), "the v1 file must read");
    BINJSON2_CHECK(v1->asString() == StringView{"legacy"});

    const auto v1Kind = binjson2::detect("b.bjson", &fs);
    BINJSON2_REQUIRE(v1Kind.has_value());
    BINJSON2_CHECK(*v1Kind == FormatKind::LegacyV1);
    const auto v2Kind = binjson2::detect("a.bj2", &fs);
    BINJSON2_REQUIRE(v2Kind.has_value());
    BINJSON2_CHECK(*v2Kind == FormatKind::Container);
}

BINJSON2_TEST(legacy_read_any_rejects_foreign_and_damaged_files)
{
    MemoryFileSystem fs;
    const std::string text = "hello";
    fs.set("c.txt", Bytes{reinterpret_cast<const Byte*>(text.data()), text.size()});
    fs.set("d.empty", ByteVector{});

    const auto foreign = binjson2::readAny("c.txt", {}, &fs);
    BINJSON2_REQUIRE(!foreign.has_value());
    const auto* badMagic = std::get_if<Error>(&foreign.error());
    BINJSON2_REQUIRE(badMagic != nullptr);
    BINJSON2_CHECK(badMagic->code() == ErrorCode::BadMagic);
    BINJSON2_CHECK(badMagic->offset() == 0);

    const auto empty = binjson2::readAny("d.empty", {}, &fs);
    BINJSON2_REQUIRE(!empty.has_value());
    const auto* emptyError = std::get_if<Error>(&empty.error());
    BINJSON2_REQUIRE(emptyError != nullptr);
    BINJSON2_CHECK(emptyError->code() == ErrorCode::BadMagic);

    // A v1 file is size-checked before it is loaded, with the reference's path and message.
    fs.set("big.bjson", V1Writer{}.string("legacy").bytes());
    const auto oversized =
        binjson2::readAny("big.bjson", ReadLimits{}.withMaxDecodedBytes(5), &fs);
    BINJSON2_REQUIRE(!oversized.has_value());
    const auto* limit = std::get_if<Error>(&oversized.error());
    BINJSON2_REQUIRE(limit != nullptr);
    BINJSON2_CHECK(limit->code() == ErrorCode::LimitExceeded);
    BINJSON2_CHECK(limit->limit() == LimitKind::DecodedBytes);
    BINJSON2_CHECK(limit->offset() == 0);
    BINJSON2_CHECK(limit->path() == "$");
    BINJSON2_CHECK_MSG(limit->detail() == "Legacy file of 11 bytes over the limit of 5.",
                       limit->to_string());

    // A damaged v1 document reports the importer's error through the file layer.
    V1Writer damaged;
    damaged.type(0x05).raw({1, 2});
    fs.set("damaged.bjson", damaged.bytes());
    const auto broken = binjson2::readAny("damaged.bjson", {}, &fs);
    BINJSON2_REQUIRE(!broken.has_value());
    const auto* truncated = std::get_if<Error>(&broken.error());
    BINJSON2_REQUIRE(truncated != nullptr);
    BINJSON2_CHECK(truncated->code() == ErrorCode::Truncated);
    BINJSON2_CHECK(truncated->offset() == 0);
}

BINJSON2_TEST(legacy_sectioned_container_stays_a_precondition)
{
    // readAny on a sectioned document is the C# ReadRoot InvalidOperationException and stays a
    // documented precondition (asserted in debug builds), so the test proves the file is a
    // sectioned container and reads it through the section API instead.
    const ByteVector sectionValue = encodeValue(Value::int64(2));
    const std::array<Section, 1> sections{Section{String{"level"}, 1, bytesOf(sectionValue)}};
    const ByteVector file = encodeSections(sections, EncodeOptions{});
    BINJSON2_CHECK(detectFormat(bytesOf(file)) == FormatKind::Container);

    const auto document = decodeContainer(bytesOf(file));
    BINJSON2_REQUIRE(document.has_value());
    BINJSON2_CHECK(document->hasSections());
    const auto section = document->readSection("level");
    BINJSON2_REQUIRE(section.has_value());
    BINJSON2_CHECK(section->asInt64() == 2);

    // An empty v1 buffer is not a container: the two formats stay unambiguous.
    BINJSON2_CHECK(detectFormat(bytesOf(V1Writer{}.bytes())) != FormatKind::Container);
}

} // namespace

int main()
{
    return test_support::runAll();
}

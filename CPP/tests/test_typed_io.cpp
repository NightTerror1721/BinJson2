// Typed Writer/Reader overloads, tolerant struct reads, JSON converter payloads and typed DOM
// values (spec/FORMAT.md sections 7 and 13, PORT-012c, ADR 0012). The cases follow the C#
// TypeRegistryTests and add boundary checks for the C++ shapes (duplicate-free field rules,
// the readBlockInto position guarantee, the extension nesting boundary).

#include <binjson2/container/container.hpp>
#include <binjson2/conversion/converter.hpp>
#include <binjson2/core/errors.hpp>
#include <binjson2/dom/array.hpp>
#include <binjson2/dom/block.hpp>
#include <binjson2/dom/dom_reader.hpp>
#include <binjson2/dom/dom_writer.hpp>
#include <binjson2/dom/extension.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_value.hpp>
#include <binjson2/dom/typed_dom.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/io/read_limits.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/io/reader_types.hpp>
#include <binjson2/io/writer.hpp>
#include <binjson2/io/writer_options.hpp>
#include <binjson2/io/writer_types.hpp>
#include <binjson2/json/json.hpp>
#include <binjson2/json/json_options.hpp>
#include <binjson2/types/registry.hpp>
#include <binjson2/types/struct_layout.hpp>

#include <internal/hex.hpp>
#include <dom/tree_ops.hpp>

#include "support/test_support.hpp"
#include "support/vectors.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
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
using binjson2::ConditionalWritable;
using binjson2::Converter;
using binjson2::decodeContainer;
using binjson2::decodeValue;
using binjson2::Document;
using binjson2::encodeRaw;
using binjson2::encodeValue;
using binjson2::Error;
using binjson2::ErrorCode;
using binjson2::Extension;
using binjson2::FieldType;
using binjson2::Float32;
using binjson2::Float64;
using binjson2::Int32;
using binjson2::Int64;
using binjson2::JsonOptions;
using binjson2::Object;
using binjson2::parseJson;
using binjson2::ReadLimits;
using binjson2::Reader;
using binjson2::RegisteredKind;
using binjson2::RegisteredType;
using binjson2::Result;
using binjson2::serializeJson;
using binjson2::Size;
using binjson2::Status;
using binjson2::String;
using binjson2::StringView;
using binjson2::StructLayout;
using binjson2::StructValue;
using binjson2::TypeRegistry;
using binjson2::UInt8;
using binjson2::UInt32;
using binjson2::UInt64;
using binjson2::Value;
using binjson2::Writable;
using binjson2::Writer;
using binjson2::WriterOptions;

// ---------------------------------------------------------------------------- record types

// The C# TypeRegistryTests.Vec3: three packed floats, 12 bytes.
struct Vec3 final {
    Float32 x;
    Float32 y;
    Float32 z;
};

// The same layout bound to a different C++ type: the "wrong token" case.
struct Other3 final {
    Float32 a;
    Float32 b;
    Float32 c;
};

struct Tag final {
    String name;
    Int32 level = 0;
};

// A packed struct whose natural alignment would add padding: the C# Packed (10 bytes).
#pragma pack(push, 1)
struct Packed final {
    UInt8 flags;
    Int64 big;
    bool on;
};
#pragma pack(pop)

// The C# Writable: a type that writes itself, optionally declining.
struct Me final {
    void writeTo(Writer& writer) const { writer.writeString("me"); }
};

struct Maybe final {
    bool write = true;
    [[nodiscard]] bool shouldWrite() const noexcept { return write; }
    void writeTo(Writer& writer) const { writer.writeString("me"); }
};

// A converter that writes two values: the writeWithConverter precondition (never called in a
// test, asserted in debug builds).
struct TwoValues final : public Converter<Int32> {
    void write(Writer& writer, const Int32& value) const override
    {
        writer.writeInt64(value);
        writer.writeInt64(value);
    }
    [[nodiscard]] Result<Int32> read(Reader& reader) const override
    {
        const auto value = reader.readInt64();
        if (!value)
        {
            return std::unexpected(value.error());
        }
        return static_cast<Int32>(*value);
    }
};

// ---------------------------------------------------------------------------- converters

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
                const Status status = reader.skipValue();
                if (!status)
                {
                    return std::unexpected(status.error());
                }
            }
        }
        const Status status = reader.endObject();
        if (!status)
        {
            return std::unexpected(status.error());
        }
        return tag;
    }
};

// ---------------------------------------------------------------------------- fixtures

[[nodiscard]] bool sameFloat(Float32 left, Float32 right) noexcept
{
    return std::bit_cast<UInt32>(left) == std::bit_cast<UInt32>(right);
}

[[nodiscard]] bool sameVec(const Vec3& left, const Vec3& right) noexcept
{
    return sameFloat(left.x, right.x) && sameFloat(left.y, right.y) &&
           sameFloat(left.z, right.z);
}

[[nodiscard]] bool sameTag(const Tag& left, const Tag& right) noexcept
{
    return left.name == right.name && left.level == right.level;
}

[[nodiscard]] StructLayout vec3Layout()
{
    return StructLayout::create(
        {{"x", FieldType::Float32}, {"y", FieldType::Float32}, {"z", FieldType::Float32}});
}

[[nodiscard]] StructLayout packedLayout()
{
    return StructLayout::create(
        {{"flags", FieldType::UInt8}, {"big", FieldType::Int64}, {"on", FieldType::Bool8}});
}

// The little-endian record of a Vec3, built from its bits (the format, section 7.1).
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

[[nodiscard]] Bytes bytesOf(const ByteVector& data) noexcept
{
    return Bytes{data.data(), data.size()};
}

template <class T>
void expectCode(const Result<T>& result, ErrorCode code, StringView what)
{
    if (result.has_value())
    {
        BINJSON2_CHECK_MSG(false, String{what} + ": expected an error, but the call succeeded");
        return;
    }
    BINJSON2_CHECK_MSG(result.error().code() == code,
                       String{what} + ": expected " + String{binjson2::codeName(code)} + ", got " +
                           String{result.error().to_string()});
}

void expectVec(const Result<Vec3>& result, const Vec3& expected, StringView what)
{
    if (!result)
    {
        BINJSON2_CHECK_MSG(false,
                           String{what} + ": unexpected " + String{result.error().to_string()});
        return;
    }
    BINJSON2_CHECK_MSG(sameVec(*result, expected), String{what} + ": the value differs");
}

// The registry of every TypeRegistryTests case: vec3 (id 1), tag (40, converter) and blob (41,
// no converter). TypeRegistry is neither copyable nor movable, so it is built in place.
struct Types final {
    TypeRegistry registry;
    const RegisteredType* vec3 = nullptr;
    const RegisteredType* tag = nullptr;
    const RegisteredType* blob = nullptr;

    explicit Types(TagConverter& converter)
    {
        static const StructLayout Layout = vec3Layout();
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

[[nodiscard]] WriterOptions optionsWith(const TypeRegistry* types, bool intern = false)
{
    return WriterOptions{intern,
                         WriterOptions::DefaultInternMinBytes,
                         WriterOptions::DefaultInternMaxBytes,
                         WriterOptions::DefaultCompactIntegralFloats,
                         WriterOptions::DefaultInitialCapacity,
                         WriterOptions::DefaultMaxDepth,
                         types};
}

[[nodiscard]] JsonOptions jsonWith(const TypeRegistry* types, bool tagged = true)
{
    return JsonOptions{}.withTaggedExtendedTypes(tagged).withTypes(types);
}

// ---------------------------------------------------------------------------- struct round trip

BINJSON2_TEST(typed_io_struct_round_trip)
{
    TagConverter converter;
    Types types{converter};

    const Vec3 first{1.5F, -2.0F, 0.25F};
    const Vec3 second{3.0F, 4.0F, 5.0F};

    Writer writer{optionsWith(&types.registry)};
    writer.beginObject(2);
    writer.key("a");
    writer.writeStruct(first);                     // the registry lookup form
    writer.key("b");
    writer.writeStruct(*types.vec3, second);       // the resolved form
    writer.endObject();
    const ByteVector bytes = writer.takeBytes();

    // The typed writer is not a second encoding: it equals the raw entry point for the same
    // record, and the record is the packed little-endian Vec3.
    Writer rawWriter{optionsWith(&types.registry)};
    rawWriter.beginObject(2);
    rawWriter.key("a");
    const std::array<Byte, 12> firstRecord = vec3Record(first);
    rawWriter.writeStructRaw(1, Bytes{firstRecord.data(), firstRecord.size()});
    rawWriter.key("b");
    const std::array<Byte, 12> secondRecord = vec3Record(second);
    rawWriter.writeStructRaw(1, Bytes{secondRecord.data(), secondRecord.size()});
    rawWriter.endObject();
    BINJSON2_CHECK_MSG(bytes == rawWriter.takeBytes(), "typed and raw struct bytes differ");

    {
        Reader reader{bytesOf(bytes), ReadLimits{}, 0, &types.registry};
        const auto count = reader.beginObject();
        BINJSON2_REQUIRE(count.has_value());
        BINJSON2_CHECK(*count == 2);
        BINJSON2_REQUIRE(reader.readKey().has_value());
        expectVec(reader.readStruct<Vec3>(), first, "readStruct<T>()");
        BINJSON2_REQUIRE(reader.readKey().has_value());
        expectVec(reader.readStruct<Vec3>(*types.vec3), second, "readStruct(type)");
        BINJSON2_CHECK(reader.endObject().has_value());
        BINJSON2_CHECK(reader.finish().has_value());
    }

    const auto tree = decodeValue(bytesOf(bytes), ReadLimits{}, &types.registry);
    BINJSON2_REQUIRE(tree.has_value());
    const auto object = tree->asObject();
    BINJSON2_REQUIRE(object.has_value());
    const auto bStruct = (*object)->at("b").asStruct();
    BINJSON2_REQUIRE(bStruct.has_value());
    expectVec((*bStruct)->as<Vec3>(), second, "DOM as<T>()");
    const auto y = (*bStruct)->field("y");
    BINJSON2_REQUIRE(y.has_value());
    const auto yValue = y->asFloat32();
    BINJSON2_REQUIRE(yValue.has_value());
    BINJSON2_CHECK(sameFloat(*yValue, 4.0F));

    Vec3 again{};
    BINJSON2_CHECK((*object)->tryGetStruct<Vec3>("a", types.registry, again));
    BINJSON2_CHECK(sameVec(again, first));
    const auto getStruct = (*object)->getStruct<Vec3>("a", types.registry);
    expectVec(getStruct, first, "Object::getStruct<T>");
}

// The typed writer must produce the shared vector's bytes exactly; the C# StructRoundTrip pins
// the same struct_pt3 hex. The expectation is read from values.json, never pasted here.
BINJSON2_TEST(typed_io_struct_vector_regression)
{
    const test_support::VectorSet set = test_support::loadVectorSet("values.json");
    std::optional<ByteVector> expected;
    for (const test_support::JsonValue& vector : set.vectors)
    {
        const test_support::JsonValue* name = vector.find("name");
        if (name != nullptr && name->isString() && name->asString() == "struct_pt3")
        {
            expected = binjson2::detail::decodeHex(vector.at("hex").asString());
            break;
        }
    }
    BINJSON2_REQUIRE_MSG(expected.has_value(), "values.json has no struct_pt3 case");

    TypeRegistry registry;
    registry.registerStruct<Vec3>(1, "vec3", vec3Layout());
    registry.seal();

    Writer writer{WriterOptions{}.withTypes(&registry)};
    writer.writeStruct(Vec3{1.5F, -2.0F, 0.25F});
    const ByteVector bytes = writer.takeBytes();
    BINJSON2_CHECK_MSG(bytes == *expected,
                       "struct_pt3: expected " +
                           binjson2::detail::encodeHex(bytesOf(*expected)) + ", got " +
                           binjson2::detail::encodeHex(bytesOf(bytes)));
}

// ---------------------------------------------------------------------------- opaque without the registry

BINJSON2_TEST(typed_io_structs_are_opaque_without_the_registry)
{
    TagConverter converter;
    Types types{converter};
    const std::array<Vec3, 2> points{Vec3{1.0F, 2.0F, 3.0F}, Vec3{4.0F, 5.0F, 6.0F}};

    Writer writer{optionsWith(&types.registry)};
    writer.beginArray(2);
    writer.writeStruct(Vec3{1.0F, 2.0F, 3.0F});
    writer.writeBlock(std::span<const Vec3>{points});
    writer.endArray();
    const ByteVector bytes = writer.takeBytes();

    const auto tree = decodeValue(bytesOf(bytes));
    BINJSON2_REQUIRE(tree.has_value());
    const auto array = tree->asArray();
    BINJSON2_REQUIRE(array.has_value());
    BINJSON2_REQUIRE((*array)->size() == 2);

    const auto opaqueStruct = (*array)->at(0).asStruct();
    BINJSON2_REQUIRE(opaqueStruct.has_value());
    BINJSON2_CHECK((*opaqueStruct)->type() == nullptr);
    expectCode((*opaqueStruct)->as<Vec3>(), ErrorCode::UnknownType, "opaque as<T>()");
    expectVec((*opaqueStruct)->as<Vec3>(types.registry), points[0], "opaque as<T>(registry)");

    const auto opaqueBlock = (*array)->at(1).asBlock();
    BINJSON2_REQUIRE(opaqueBlock.has_value());
    const auto records = (*opaqueBlock)->toArray<Vec3>(types.registry);
    BINJSON2_REQUIRE(records.has_value());
    BINJSON2_CHECK(sameVec((*records)[1], points[1]));

    BINJSON2_CHECK(encodeValue(*tree) == bytes);
    const String text = serializeJson(*tree);
    BINJSON2_CHECK_MSG(text.find("\"$struct\":{\"id\":1,\"data\":") != String::npos,
                       "raw struct form");
    const auto reparsed = parseJson(text);
    BINJSON2_REQUIRE(reparsed.has_value());
    BINJSON2_CHECK(*reparsed == *tree);
}

// ---------------------------------------------------------------------------- tolerant reads

BINJSON2_TEST(typed_io_tolerant_struct_reads)
{
    TagConverter converter;
    Types types{converter};

    for (const StringView json : {"[1, 2.5, -3]", "{\"z\": -3, \"x\": 1, \"y\": 2.5}"})
    {
        const auto value = parseJson(json);
        BINJSON2_REQUIRE(value.has_value());
        const ByteVector bytes = encodeValue(*value);
        Reader reader{bytesOf(bytes), ReadLimits{}, 0, &types.registry};
        expectVec(reader.readStruct<Vec3>(), Vec3{1.0F, 2.5F, -3.0F}, json);
        BINJSON2_CHECK(reader.finish().has_value());

        const Value& parsed = *value;
        expectVec(parsed.asStruct<Vec3>(types.registry), Vec3{1.0F, 2.5F, -3.0F}, json);
    }

    for (const StringView bad : {"[1, 2]", "{\"x\":1,\"y\":2,\"w\":3}", "\"text\""})
    {
        const auto value = parseJson(bad);
        BINJSON2_REQUIRE(value.has_value());
        const ByteVector bytes = encodeValue(*value);
        Reader reader{bytesOf(bytes), ReadLimits{}, 0, &types.registry};
        const auto read = reader.readStruct<Vec3>(*types.vec3);
        BINJSON2_REQUIRE(!read.has_value());
        const bool allowed = read.error().code() == ErrorCode::CustomTypeMismatch ||
                             read.error().code() == ErrorCode::TypeMismatch;
        BINJSON2_CHECK_MSG(allowed, String{bad} + ": " + read.error().to_string());
    }

    // A field that cannot hold its value: a string in a float32 field is TypeMismatch.
    {
        const auto value = parseJson("{\"x\":1,\"y\":2,\"z\":\"text\"}");
        BINJSON2_REQUIRE(value.has_value());
        expectCode(value->asStruct<Vec3>(types.registry), ErrorCode::TypeMismatch,
                   "string in a float32 field");
    }

    // A packed struct with a uint8 field: 300 is NumberOutOfRange, a float in the int64 field
    // is TypeMismatch. Both come from the shared StructLayout::setField rule.
    TypeRegistry packedRegistry;
    packedRegistry.registerStruct<Packed>(5, "packed", packedLayout());
    packedRegistry.seal();
    BINJSON2_CHECK(sizeof(Packed) == 10);

    {
        const auto value = parseJson("[300, 1, true]");
        BINJSON2_REQUIRE(value.has_value());
        expectCode(value->asStruct<Packed>(packedRegistry), ErrorCode::NumberOutOfRange,
                   "uint8 field out of range");
    }
    {
        const auto value = parseJson("[1, 2.5, true]");
        BINJSON2_REQUIRE(value.has_value());
        expectCode(value->asStruct<Packed>(packedRegistry), ErrorCode::TypeMismatch,
                   "float in an int64 field");
    }
    {
        const auto value = parseJson("{\"on\":true,\"big\":7,\"flags\":9}");
        BINJSON2_REQUIRE(value.has_value());
        const auto record = value->asStruct<Packed>(packedRegistry);
        BINJSON2_REQUIRE(record.has_value());
        BINJSON2_CHECK(record->flags == 9);
        BINJSON2_CHECK(record->big == 7);
        BINJSON2_CHECK(record->on);
    }

    // The streaming tolerant read uses the same rules.
    {
        const auto value = parseJson("[300, 1, true]");
        BINJSON2_REQUIRE(value.has_value());
        const ByteVector bytes = encodeValue(*value);
        Reader reader{bytesOf(bytes), ReadLimits{}, 0, &packedRegistry};
        expectCode(reader.readStruct<Packed>(), ErrorCode::NumberOutOfRange,
                   "streaming uint8 field out of range");
    }
}

// ---------------------------------------------------------------------------- struct errors

BINJSON2_TEST(typed_io_struct_errors)
{
    TagConverter converter;
    Types types{converter};

    const auto shortStruct = binjson2::detail::decodeHex("100108" "0000000000000000");
    BINJSON2_REQUIRE(shortStruct.has_value());
    BINJSON2_CHECK(shortStruct->size() == 11);
    expectCode(decodeValue(bytesOf(*shortStruct), ReadLimits{}, &types.registry),
               ErrorCode::StructSizeMismatch, "short struct through the DOM");
    {
        Reader reader{bytesOf(*shortStruct), ReadLimits{}, 0, &types.registry};
        expectCode(reader.skipValue(), ErrorCode::StructSizeMismatch, "short struct through skip");
    }
    {
        Reader reader{bytesOf(*shortStruct), ReadLimits{}, 0, &types.registry};
        expectCode(reader.readStruct<Vec3>(*types.vec3), ErrorCode::StructSizeMismatch,
                   "short struct through readStruct");
    }

    const auto other = binjson2::detail::decodeHex("10020c" "000000000000000000000000");
    BINJSON2_REQUIRE(other.has_value());
    {
        Reader reader{bytesOf(*other), ReadLimits{}, 0, &types.registry};
        expectCode(reader.readStruct<Vec3>(*types.vec3), ErrorCode::CustomTypeMismatch,
                   "another struct id");
    }
    const auto otherTree = decodeValue(bytesOf(*other), ReadLimits{}, &types.registry);
    BINJSON2_REQUIRE(otherTree.has_value());
    const auto otherStruct = otherTree->asStruct();
    BINJSON2_REQUIRE(otherStruct.has_value());
    BINJSON2_CHECK((*otherStruct)->type() == nullptr); // an unknown id stays opaque

    // The writer's known-size check is a predicate in C++ (the C# ArgumentException family is
    // a precondition); it rejects an 8-byte record for the 12-byte vec3 layout.
    BINJSON2_CHECK(!types.registry.acceptsRecordSize(1, 8));
    BINJSON2_CHECK(types.registry.acceptsRecordSize(1, 12));
    BINJSON2_CHECK(types.registry.acceptsRecordSize(2, 8)); // unknown ids are untouched
    BINJSON2_CHECK(WriterOptions{}.types() == nullptr);
}

// ---------------------------------------------------------------------------- blocks

BINJSON2_TEST(typed_io_blocks)
{
    TagConverter converter;
    Types types{converter};

    std::vector<Vec3> points(100);
    for (Size index = 0; index < points.size(); ++index)
    {
        points[index] = Vec3{static_cast<Float32>(index), -static_cast<Float32>(index),
                             static_cast<Float32>(index) * 0.5F};
    }

    Writer writer{optionsWith(&types.registry)};
    writer.beginArray(2);
    writer.writeBlock(*types.vec3, std::span<const Vec3>{points});
    writer.writeBlock(std::span<const Vec3>{}); // the empty block
    writer.endArray();
    const ByteVector bytes = writer.takeBytes();

    {
        Reader reader{bytesOf(bytes), ReadLimits{}, 0, &types.registry};
        const auto count = reader.beginArray();
        BINJSON2_REQUIRE(count.has_value());
        BINJSON2_CHECK(*count == 2);

        std::array<Vec3, 10> small{};
        const Int64 before = reader.position();
        expectCode(reader.readBlockInto(*types.vec3, std::span<Vec3>{small}),
                   ErrorCode::None, "readBlockInto with a small destination");
        BINJSON2_CHECK_MSG(reader.position() == before,
                           "readBlockInto consumed bytes on a small destination");

        std::array<Vec3, 200> big{};
        const auto read = reader.readBlockInto(*types.vec3, std::span<Vec3>{big});
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_CHECK(*read == 100);
        BINJSON2_CHECK(sameVec(big[99], points[99]));
        BINJSON2_CHECK(sameVec(big[100], Vec3{})); // untouched

        const auto empty = reader.readBlock<Vec3>(); // the registry lookup form
        BINJSON2_REQUIRE(empty.has_value());
        BINJSON2_CHECK(empty->empty());

        BINJSON2_CHECK(reader.endArray().has_value());
        BINJSON2_CHECK(reader.finish().has_value());
    }

    const auto tree = decodeValue(bytesOf(bytes), ReadLimits{}, &types.registry);
    BINJSON2_REQUIRE(tree.has_value());
    const auto array = tree->asArray();
    BINJSON2_REQUIRE(array.has_value());
    const auto block = (*array)->at(0).asBlock();
    BINJSON2_REQUIRE(block.has_value());
    BINJSON2_CHECK((*block)->count() == 100);
    BINJSON2_CHECK((*block)->recordSize() == 12);
    const auto records = (*block)->toArray<Vec3>();
    BINJSON2_REQUIRE(records.has_value());
    BINJSON2_CHECK(records->size() == 100);
    BINJSON2_CHECK(sameVec((*records)[42], points[42]));
    const auto seventh = (*block)->get<Vec3>(7);
    BINJSON2_REQUIRE(seventh.has_value());
    BINJSON2_CHECK(sameVec(*seventh, points[7]));

    // The record field through the layout, like the C# block[7, "y"].
    const auto yValue = (*block)->type()->layout().getField(
        (*block)->record(7), (*block)->type()->layout().indexOf("y"));
    Float32 yFloat = 0;
    BINJSON2_CHECK(yValue.tryGetFloat32(yFloat));
    BINJSON2_CHECK(sameFloat(yFloat, -7.0F));

    // A block of another record size is StructSizeMismatch through the registry check.
    const auto shortBlock = binjson2::detail::decodeHex("0f0108010000000000000000");
    BINJSON2_REQUIRE(shortBlock.has_value());
    expectCode(decodeValue(bytesOf(*shortBlock), ReadLimits{}, &types.registry),
               ErrorCode::StructSizeMismatch, "short block");
}

// ---------------------------------------------------------------------------- extensions

BINJSON2_TEST(typed_io_extensions_with_a_converter)
{
    TagConverter converter;
    Types types{converter};

    Writer writer{optionsWith(&types.registry, true)};
    writer.beginArray(3);
    writer.writeExtension(Tag{"first", 1});                // registry lookup
    writer.writeExtension(*types.tag, Tag{"first", 2});    // resolved
    const std::array<Byte, 2> raw{0xDE, 0xAD};
    writer.writeExtensionRaw(41, Bytes{raw.data(), raw.size()});
    writer.endArray();
    const ByteVector bytes = writer.takeBytes();

    {
        Reader reader{bytesOf(bytes), ReadLimits{}, 0, &types.registry};
        const auto count = reader.beginArray();
        BINJSON2_REQUIRE(count.has_value());
        BINJSON2_CHECK(*count == 3);
        const auto first = reader.readExtension<Tag>();
        BINJSON2_REQUIRE(first.has_value());
        BINJSON2_CHECK(sameTag(*first, Tag{"first", 1}));

        const auto second = reader.readExtension<Tag>(*types.tag);
        BINJSON2_REQUIRE(second.has_value());
        BINJSON2_CHECK(sameTag(*second, Tag{"first", 2}));
        BINJSON2_CHECK_MSG(second->name == "first", "the payload has its own string table");

        const auto rawView = reader.readExtension();
        BINJSON2_REQUIRE(rawView.has_value());
        BINJSON2_CHECK(rawView->typeId == 41);
        BINJSON2_CHECK(rawView->payload.size() == 2);
        BINJSON2_CHECK(rawView->payload[0] == 0xDE);

        BINJSON2_CHECK(reader.endArray().has_value());
        BINJSON2_CHECK(reader.finish().has_value());
    }

    const auto tree = decodeValue(bytesOf(bytes), ReadLimits{}, &types.registry);
    BINJSON2_REQUIRE(tree.has_value());
    const auto array = tree->asArray();
    BINJSON2_REQUIRE(array.has_value());
    const auto secondExtension = (*array)->at(1).asExtension();
    BINJSON2_REQUIRE(secondExtension.has_value());
    const auto decoded = (*secondExtension)->as<Tag>();
    BINJSON2_REQUIRE(decoded.has_value());
    BINJSON2_CHECK(decoded->level == 2);

    const String text = serializeJson(*tree, jsonWith(&types.registry));
    const String expected =
        "[{\"$tag\":{\"name\":\"first\",\"level\":1}},"
        "{\"$tag\":{\"name\":\"first\",\"level\":2}},"
        "{\"$blob\":{\"$bin\":\"3q0=\"}}]";
    BINJSON2_CHECK_MSG(text == expected, text);
    const auto reparsed = parseJson(text, ReadLimits{}, jsonWith(&types.registry));
    BINJSON2_REQUIRE(reparsed.has_value());
    BINJSON2_CHECK(*reparsed == *tree);

    const String plain = serializeJson(*decodeValue(bytesOf(bytes)));
    BINJSON2_CHECK_MSG(plain.find("{\"$ext\":{\"id\":40,") != String::npos, plain);

    const Value fromValue = Value::fromExtension(Tag{"x", 3}, types.registry);
    const auto fromExtension = fromValue.asExtension();
    BINJSON2_REQUIRE(fromExtension.has_value());
    const auto fromTyped = (*fromExtension)->as<Tag>(types.registry);
    BINJSON2_REQUIRE(fromTyped.has_value());
    BINJSON2_CHECK(fromTyped->level == 3);
}

BINJSON2_TEST(typed_io_nested_extension_depth)
{
    TagConverter converter;
    Types types{converter};

    // A crafted chain of extensions, each the payload of the next.
    ByteVector bytes{0x01};
    for (Size level = 0; level < 1100; ++level)
    {
        Writer writer;
        writer.writeExtensionRaw(40, bytesOf(bytes));
        bytes = writer.takeBytes();
    }
    const auto tree = decodeValue(bytesOf(bytes), ReadLimits{}, &types.registry);
    BINJSON2_CHECK(tree.has_value());

    // The JSON writer charges ExtensionDepthCost per payload level; the first level that would
    // exceed MaxTreeDepth is a precondition (asserted), so the boundary is checked here.
    BINJSON2_CHECK(binjson2::detail::ExtensionDepthCost == binjson2::detail::MaxTreeDepth / 32);
    BINJSON2_CHECK(binjson2::detail::ExtensionDepthCost * 32 <= binjson2::detail::MaxTreeDepth);
    BINJSON2_CHECK(binjson2::detail::ExtensionDepthCost * 33 > binjson2::detail::MaxTreeDepth);

    // A shallow chain serializes (the guard is not over-eager), tagged and untagged.
    ByteVector shallow{0x01};
    for (Size level = 0; level < 20; ++level)
    {
        Writer writer;
        writer.writeExtensionRaw(40, bytesOf(shallow));
        shallow = writer.takeBytes();
    }
    const auto shallowTree = decodeValue(bytesOf(shallow), ReadLimits{}, &types.registry);
    BINJSON2_REQUIRE(shallowTree.has_value());
    const String tagged = serializeJson(*shallowTree, jsonWith(&types.registry, true));
    const String untagged = serializeJson(*shallowTree, jsonWith(&types.registry, false));
    BINJSON2_CHECK(tagged.front() == '{');
    BINJSON2_CHECK_MSG(untagged == "false", untagged); // the innermost bare payload (tag 01)
    const auto taggedBack = parseJson(tagged, ReadLimits{}, jsonWith(&types.registry));
    BINJSON2_REQUIRE(taggedBack.has_value());
    BINJSON2_CHECK(*taggedBack == *shallowTree);
}

// ---------------------------------------------------------------------------- converters and Writable

BINJSON2_TEST(typed_io_converters_write_and_read_one_value)
{
    TagConverter converter;
    BINJSON2_CHECK(Writable<Me>);
    BINJSON2_CHECK(Writable<Maybe>);
    BINJSON2_CHECK(ConditionalWritable<Maybe>);
    BINJSON2_CHECK(!ConditionalWritable<Me>);
    BINJSON2_CHECK(!Writable<Vec3>);

    Writer writer;
    writer.beginObject();
    writer.writeField("tag", Tag{"a", 7}, converter);
    writer.writeField("me", Me{});
    writer.writeField("skipped", Maybe{false});
    writer.key("null");
    writer.writeNull();
    writer.endObject();

    const auto tree = decodeValue(writer.writtenBytes());
    BINJSON2_REQUIRE(tree.has_value());
    const auto object = tree->asObject();
    BINJSON2_REQUIRE(object.has_value());
    BINJSON2_CHECK((*object)->size() == 3);
    const auto me = (*object)->at("me").asString();
    BINJSON2_REQUIRE(me.has_value());
    BINJSON2_CHECK(*me == "me");
    BINJSON2_CHECK((*object)->at("null").isNull());

    const auto tag = converter.fromValue((*object)->at("tag"));
    BINJSON2_REQUIRE(tag.has_value());
    BINJSON2_CHECK(tag->level == 7);
    const auto tagValue = converter.toValue(Tag{"a", 7});
    BINJSON2_REQUIRE(tagValue.has_value());
    BINJSON2_CHECK(*tagValue == (*object)->at("tag"));

    const ByteVector bytes = writer.takeBytes();
    Reader reader{bytesOf(bytes)};
    const auto count = reader.beginObject();
    BINJSON2_REQUIRE(count.has_value());
    BINJSON2_REQUIRE(reader.readKey().has_value());
    const auto read = reader.readWithConverter(converter);
    BINJSON2_REQUIRE(read.has_value());
    BINJSON2_CHECK(read->level == 7);
    BINJSON2_REQUIRE(reader.readKey().has_value());
    BINJSON2_CHECK(reader.skipValue().has_value());
    BINJSON2_REQUIRE(reader.readKey().has_value());
    BINJSON2_CHECK(reader.skipValue().has_value());
    BINJSON2_CHECK(reader.endObject().has_value());
    BINJSON2_CHECK(reader.finish().has_value());

    // TwoValues is the writeWithConverter precondition (asserted in debug builds); constructing
    // it proves the seam accepts a non-copyable converter without triggering the precondition.
    const TwoValues twoValues;
    (void)twoValues;
}

// ---------------------------------------------------------------------------- documents

BINJSON2_TEST(typed_io_documents_know_their_types)
{
    TagConverter converter;
    Types types{converter};

    const auto badBody = binjson2::detail::decodeHex("100108" "0000000000000000");
    BINJSON2_REQUIRE(badBody.has_value());
    const ByteVector badFile = encodeRaw(bytesOf(*badBody), binjson2::EncodeOptions{});
    BINJSON2_CHECK(decodeContainer(bytesOf(badFile)).has_value()); // no registry: opaque

    const auto typedBad = decodeContainer(bytesOf(badFile), ReadLimits{}, nullptr, nullptr, true,
                                          &types.registry);
    BINJSON2_REQUIRE(!typedBad.has_value());
    BINJSON2_CHECK(typedBad.error().code() == ErrorCode::StructSizeMismatch);

    const Value value = Value::fromStruct(Vec3{1.0F, 2.0F, 3.0F}, types.registry);
    const ByteVector body = encodeValue(value, optionsWith(&types.registry));
    const ByteVector file = encodeRaw(bytesOf(body), binjson2::EncodeOptions{});
    auto document = decodeContainer(bytesOf(file), ReadLimits{}, nullptr, nullptr, true,
                                    &types.registry);
    BINJSON2_REQUIRE(document.has_value());
    BINJSON2_CHECK(document->types() == &types.registry);

    const auto root = document->readRoot();
    BINJSON2_REQUIRE(root.has_value());
    const auto record = root->asStruct();
    BINJSON2_REQUIRE(record.has_value());
    expectVec((*record)->as<Vec3>(), Vec3{1.0F, 2.0F, 3.0F}, "document root typed access");
}

// ---------------------------------------------------------------------------- value conveniences

BINJSON2_TEST(typed_io_value_conveniences)
{
    TagConverter converter;
    Types types{converter};

    // FromStruct<T> is the StructValue payload behind a Value.
    const Value value = Value::fromStruct(Vec3{1.0F, 2.0F, 3.0F}, types.registry);
    BINJSON2_CHECK(value.isStruct());
    const auto structPointer = value.asStruct();
    BINJSON2_REQUIRE(structPointer.has_value());
    BINJSON2_CHECK((*structPointer)->type() == types.vec3);
    expectVec((*structPointer)->as<Vec3>(), Vec3{1.0F, 2.0F, 3.0F}, "fromStruct as<T>()");
    Writer rawWriter{optionsWith(&types.registry)};
    const std::array<Byte, 12> record = vec3Record(Vec3{1.0F, 2.0F, 3.0F});
    rawWriter.writeStructRaw(1, Bytes{record.data(), record.size()});
    BINJSON2_CHECK(encodeValue(value, optionsWith(&types.registry)) == rawWriter.takeBytes());

    // FromBlock<T>.
    const std::array<Vec3, 2> points{Vec3{1.0F, 2.0F, 3.0F}, Vec3{-1.0F, -2.0F, -3.0F}};
    const Value blockValue =
        Value::fromBlock(std::span<const Vec3>{points}, types.registry);
    BINJSON2_CHECK(blockValue.isBlock());
    const auto block = blockValue.asBlock();
    BINJSON2_REQUIRE(block.has_value());
    const auto records = (*block)->toArray<Vec3>();
    BINJSON2_REQUIRE(records.has_value());
    BINJSON2_CHECK(sameVec((*records)[1], points[1]));

    // Tolerant Value::asStruct<T> for an object and an array.
    const auto objectValue = parseJson("{\"z\": -3, \"x\": 1, \"y\": 2.5}");
    BINJSON2_REQUIRE(objectValue.has_value());
    expectVec(objectValue->asStruct<Vec3>(types.registry), Vec3{1.0F, 2.5F, -3.0F},
               "object asStruct<T>");

    const auto arrayValue = parseJson("[1, 2.5, -3]");
    BINJSON2_REQUIRE(arrayValue.has_value());
    expectVec(arrayValue->asStruct<Vec3>(types.registry), Vec3{1.0F, 2.5F, -3.0F},
               "array asStruct<T>");

    // A non-struct value: CustomTypeMismatch from asStruct<T>, false from tryGetStruct<T>.
    expectCode(Value::int64(1).asStruct<Vec3>(types.registry), ErrorCode::CustomTypeMismatch,
               "integer asStruct<T>");
    Vec3 untouched{9.0F, 9.0F, 9.0F};
    BINJSON2_CHECK(!Value::int64(1).tryGetStruct<Vec3>(types.registry, untouched));
    BINJSON2_CHECK(sameVec(untouched, Vec3{})); // the C# default value

    // Object::getStruct/tryGetStruct, including a missing key (null, so it fails the same way).
    Object object;
    object.append("point", value);
    object.append("other", Value::int64(5));
    expectVec(object.getStruct<Vec3>("point", types.registry), Vec3{1.0F, 2.0F, 3.0F},
               "Object::getStruct<T>");
    Vec3 fromObject{};
    BINJSON2_CHECK(object.tryGetStruct<Vec3>("point", types.registry, fromObject));
    BINJSON2_CHECK(sameVec(fromObject, Vec3{1.0F, 2.0F, 3.0F}));
    BINJSON2_CHECK(!object.tryGetStruct<Vec3>("missing", types.registry, fromObject));
    expectCode(object.getStruct<Vec3>("other", types.registry), ErrorCode::CustomTypeMismatch,
               "Object::getStruct<T> on a non-struct");
}

} // namespace

int main()
{
    return test_support::runAll();
}

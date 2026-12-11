#include <binjson2/conversion/converter.hpp>
#include <binjson2/dom/array.hpp>
#include <binjson2/dom/block.hpp>
#include <binjson2/dom/dom_reader.hpp>
#include <binjson2/dom/dom_writer.hpp>
#include <binjson2/dom/extension.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_value.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/io/read_limits.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/io/writer.hpp>
#include <binjson2/types/registry.hpp>
#include <binjson2/types/struct_layout.hpp>

#include "support/test_support.hpp"

#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {

using binjson2::Array;
using binjson2::Block;
using binjson2::Byte;
using binjson2::Bytes;
using binjson2::ByteVector;
using binjson2::Converter;
using binjson2::decodeValue;
using binjson2::encodeValue;
using binjson2::Error;
using binjson2::ErrorCode;
using binjson2::Extension;
using binjson2::FieldType;
using binjson2::Float32;
using binjson2::Int32;
using binjson2::Int64;
using binjson2::Object;
using binjson2::ReadLimits;
using binjson2::Reader;
using binjson2::RegisteredKind;
using binjson2::RegisteredType;
using binjson2::Result;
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

// Natural alignment adds padding: sizeof is 16, the layout is 10.
struct Padded final {
    UInt8 flags;
    Int64 big;
};

// Not trivially copyable: isStructCompatible must be false without evaluating sizeof.
struct NonTrivialRecord final {
    Float32 x;
    NonTrivialRecord() = default;
    NonTrivialRecord(const NonTrivialRecord&) {}
    NonTrivialRecord& operator=(const NonTrivialRecord&) { return *this; }
};

struct Tag final {
    String name;
    Int32 level = 0;
};

struct TextPayload final {
    String text;
};

struct Holder final {
    Vec3 point{};
    Int64 tag = 0;
};

// ---------------------------------------------------------------------------- helpers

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

template <class T>
void expectCode(const Result<T>& result, ErrorCode code, std::string_view what)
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

void expectVec(const Result<Vec3>& result, const Vec3& expected, std::string_view what)
{
    if (!result)
    {
        BINJSON2_CHECK_MSG(false, std::string{what} + ": unexpected " +
                                     std::string{result.error().to_string()});
        return;
    }
    BINJSON2_CHECK_MSG(sameVec(*result, expected), std::string{what} + ": the value differs");
}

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
                BINJSON2_ASSERT(*level >= std::numeric_limits<Int32>::min() &&
                                *level <= std::numeric_limits<Int32>::max());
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

class TextPayloadConverter final : public Converter<TextPayload> {
public:
    void write(Writer& writer, const TextPayload& value) const override
    {
        writer.writeString(value.text);
    }

    [[nodiscard]] Result<TextPayload> read(Reader& reader) const override
    {
        const auto text = reader.readStringView();
        if (!text)
        {
            return std::unexpected(text.error());
        }
        return TextPayload{String{*text}};
    }
};

// An extension payload that nests a registered struct (id 1) in its own value: it proves the
// payload writer and reader carry the registry.
class HolderConverter final : public Converter<Holder> {
public:
    static constexpr UInt32 Vec3Id = 1;

    void write(Writer& writer, const Holder& value) const override
    {
        const std::array<Byte, 12> record = vec3Record(value.point);
        writer.beginObject(2);
        writer.key("tag");
        writer.writeInt64(value.tag);
        writer.key("point");
        writer.writeStructRaw(Vec3Id, Bytes{record.data(), record.size()});
        writer.endObject();
    }

    [[nodiscard]] Result<Holder> read(Reader& reader) const override
    {
        const auto count = reader.beginObject();
        if (!count)
        {
            return std::unexpected(count.error());
        }
        Holder holder;
        for (Size index = 0; index < *count; ++index)
        {
            const auto key = reader.readKey();
            if (!key)
            {
                return std::unexpected(key.error());
            }
            if (*key == "tag")
            {
                const auto tag = reader.readInt64();
                if (!tag)
                {
                    return std::unexpected(tag.error());
                }
                holder.tag = *tag;
            }
            else if (*key == "point")
            {
                const auto view = reader.readStruct();
                if (!view)
                {
                    return std::unexpected(view.error());
                }
                BINJSON2_ASSERT(view->record.size() == sizeof(Vec3));
                std::memcpy(&holder.point, view->record.data(), sizeof(Vec3));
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
        return holder;
    }
};

// ---------------------------------------------------------------------------- registry rules

BINJSON2_TEST(typed_registry_rules)
{
    const StructLayout layout = vec3Layout();
    const StructLayout packedLayout = StructLayout::create(
        {{"flags", FieldType::UInt8}, {"big", FieldType::Int64}, {"on", FieldType::Bool8}});

    TypeRegistry registry;
    const RegisteredType& vec3 = registry.registerStruct<Vec3>(1, "vec3", layout);
    BINJSON2_CHECK(vec3.id() == 1);
    BINJSON2_CHECK(vec3.name() == "vec3");
    BINJSON2_CHECK(vec3.kind() == RegisteredKind::Struct);
    BINJSON2_CHECK(vec3.size() == 12);
    BINJSON2_CHECK(vec3.typeKey() == binjson2::detail::typeToken<Vec3>());
    BINJSON2_CHECK(vec3.isType<Vec3>());
    BINJSON2_CHECK(!vec3.isType<Other3>());
    BINJSON2_CHECK(vec3.converter() == nullptr);
    BINJSON2_CHECK(!vec3.payloadIsValue());
    BINJSON2_CHECK(vec3.registry() == &registry);
    BINJSON2_CHECK(registry.findStruct<Vec3>() == &vec3);
    BINJSON2_CHECK(&registry.getStruct<Vec3>() == &vec3);
    BINJSON2_CHECK(registry.tryGetStruct<Vec3>() == &vec3);
    BINJSON2_CHECK(registry.findStruct<Other3>() == nullptr);
    BINJSON2_CHECK(registry.tryGetStruct<Other3>() == nullptr);
    BINJSON2_CHECK(registry.findExtension<Vec3>() == nullptr);

    TagConverter tagConverter;
    const RegisteredType& tag = registry.registerExtension<Tag>(40, "tag", tagConverter);
    BINJSON2_CHECK(tag.kind() == RegisteredKind::Extension);
    BINJSON2_CHECK(tag.typeKey() == binjson2::detail::typeToken<Tag>());
    BINJSON2_CHECK(tag.isType<Tag>());
    BINJSON2_CHECK(tag.converter() == &tagConverter);
    BINJSON2_CHECK(tag.converterAs<Tag>() == &tagConverter);
    BINJSON2_CHECK(tag.converterAs<Other3>() == nullptr);
    BINJSON2_CHECK(tag.payloadIsValue());
    BINJSON2_CHECK(tag.registry() == &registry);
    BINJSON2_CHECK(registry.findExtension<Tag>() == &tag);
    BINJSON2_CHECK(&registry.getExtension<Tag>() == &tag);
    BINJSON2_CHECK(registry.tryGetExtension<Tag>() == &tag);
    BINJSON2_CHECK(registry.tryGetExtension<TextPayload>() == nullptr);
    BINJSON2_CHECK(registry.tryGetStruct<Tag>() == nullptr);

    // Duplicate id, name or C++ type is a predicate failure, not an assert.
    BINJSON2_CHECK(!registry.canRegister(1, "other"));
    BINJSON2_CHECK(!registry.canRegister(2, "vec3"));
    BINJSON2_CHECK(!registry.canRegister(0, "zero"));
    BINJSON2_CHECK(!registry.canRegister(0x80000000U, "big"));
    BINJSON2_CHECK(!registry.canRegister(2, "Bin"));
    BINJSON2_CHECK(!registry.canRegisterStruct<Vec3>(3, "again", layout));
    BINJSON2_CHECK(!registry.canRegisterStruct<Vec3>(2, "other", layout));
    BINJSON2_CHECK(!registry.canRegisterExtension<Tag>(41, "other"));
    BINJSON2_CHECK(!registry.canRegisterExtension<Tag>(42, "tag2"));
    BINJSON2_CHECK(registry.canRegisterStruct<Other3>(2, "other", layout));
    BINJSON2_CHECK(registry.canRegisterExtension<TextPayload>(41, "text"));

    // A wrong-size T is rejected by the pure predicate, so the assert never fires.
    BINJSON2_CHECK(!registry.canRegisterStruct<Padded>(4, "padded", packedLayout));

    registry.seal();
    BINJSON2_CHECK(registry.isSealed());
    BINJSON2_CHECK(!registry.canRegisterStruct<Other3>(2, "other", layout));
    BINJSON2_CHECK(!registry.canRegisterExtension<TextPayload>(41, "text"));
}

BINJSON2_TEST(typed_registry_compatibility)
{
    const StructLayout layout = vec3Layout();
    const StructLayout wideLayout =
        StructLayout::create({{"x", FieldType::Float32}, {"y", FieldType::Float32}});
    const StructLayout packedLayout = StructLayout::create(
        {{"flags", FieldType::UInt8}, {"big", FieldType::Int64}, {"on", FieldType::Bool8}});

    BINJSON2_CHECK(sizeof(Vec3) == 12);
    BINJSON2_CHECK(std::is_trivially_copyable_v<Vec3>);
    BINJSON2_CHECK(std::endian::native == std::endian::little);
    BINJSON2_CHECK(TypeRegistry::isStructCompatible<Vec3>(layout));
    BINJSON2_CHECK(!TypeRegistry::isStructCompatible<Vec3>(wideLayout));
    BINJSON2_CHECK(!TypeRegistry::isStructCompatible<Vec3>(StructLayout{}));
    BINJSON2_CHECK(!TypeRegistry::isStructCompatible<NonTrivialRecord>(layout));

    // Padded is 16 bytes of memory for a 10-byte layout: the C# Pack = 1 warning.
    BINJSON2_CHECK(sizeof(Padded) != packedLayout.size());
    BINJSON2_CHECK(!TypeRegistry::isStructCompatible<Padded>(packedLayout));

    TypeRegistry registry;
    registry.registerStruct<Vec3>(1, "vec3", layout);
    BINJSON2_CHECK(registry.findStruct<Vec3>() != nullptr);
    BINJSON2_CHECK(!registry.canRegisterStruct<Padded>(4, "padded", packedLayout));
}

BINJSON2_TEST(typed_registry_identity)
{
    const StructLayout layout = vec3Layout();

    // One token per C++ type, shared by every translation unit and registry.
    BINJSON2_CHECK(binjson2::detail::typeToken<Vec3>() == binjson2::detail::typeToken<Vec3>());
    BINJSON2_CHECK(binjson2::detail::typeToken<Vec3>() != binjson2::detail::typeToken<Other3>());

    TypeRegistry first;
    TypeRegistry second;
    const RegisteredType& firstVec3 = first.registerStruct<Vec3>(1, "vec3", layout);
    const RegisteredType& firstAgain = first.registerStruct<Other3>(2, "other", layout);
    const RegisteredType& secondVec3 = second.registerStruct<Vec3>(1, "vec3", layout);
    BINJSON2_CHECK(firstVec3.typeKey() == secondVec3.typeKey());
    BINJSON2_CHECK(firstVec3.typeKey() != firstAgain.typeKey());
    BINJSON2_CHECK(firstVec3.registry() == &first);
    BINJSON2_CHECK(secondVec3.registry() == &second);

    // A raw registration binds no C++ type, so the token stays null and T can still be bound.
    TypeRegistry raw;
    const RegisteredType& rawStruct = raw.registerStruct(1, "vec3", layout);
    BINJSON2_CHECK(rawStruct.typeKey() == nullptr);
    BINJSON2_CHECK(rawStruct.converter() == nullptr);
    BINJSON2_CHECK(raw.findStruct<Vec3>() == nullptr);
    BINJSON2_CHECK(!rawStruct.isType<Vec3>());
    BINJSON2_CHECK(raw.canRegisterStruct<Vec3>(2, "vec3b", layout));
}

// ---------------------------------------------------------------------------- typed structs

BINJSON2_TEST(typed_struct_from_typed_bytes)
{
    TypeRegistry registry;
    const RegisteredType& type = registry.registerStruct<Vec3>(1, "vec3", vec3Layout());
    registry.seal();

    const Vec3 value{1.5F, -2.0F, 0.25F};
    const StructValue record = StructValue::fromTyped(type, value);
    BINJSON2_CHECK(record.typeId() == 1);
    BINJSON2_CHECK(record.type() == &type);
    BINJSON2_CHECK(record.size() == 12);

    const std::array<Byte, 12> expected = vec3Record(value);
    const Bytes data = record.data();
    BINJSON2_CHECK(data.size() == expected.size());
    for (Size index = 0; index < expected.size(); ++index)
    {
        BINJSON2_CHECK_MSG(data[index] == expected[index],
                           "record byte " + std::to_string(index) + " differs");
    }

    // Every field through the layout, and the record as an object.
    const auto y = record.field("y");
    BINJSON2_REQUIRE(y.has_value());
    const auto yValue = y->asFloat32();
    BINJSON2_REQUIRE(yValue.has_value());
    BINJSON2_CHECK(sameFloat(*yValue, -2.0F));

    const auto object = record.toObject();
    BINJSON2_REQUIRE(object.has_value());
    BINJSON2_CHECK(object->size() == 3);
    BINJSON2_CHECK(object->keyAt(0) == "x");
    const auto z = object->at("z").asFloat32();
    BINJSON2_REQUIRE(z.has_value());
    BINJSON2_CHECK(sameFloat(*z, 0.25F));

    // The bytes equal a raw record of the same value (the typed path is not a second encoding).
    const auto structValue = Value::structValue(std::make_shared<StructValue>(record));
    const ByteVector typedBytes =
        encodeValue(structValue, WriterOptions{}.withTypes(&registry));
    Writer raw;
    raw.writeStructRaw(1, data);
    BINJSON2_CHECK(typedBytes == raw.takeBytes());
}

BINJSON2_TEST(typed_struct_roundtrip)
{
    TypeRegistry registry;
    const RegisteredType& type = registry.registerStruct<Vec3>(1, "vec3", vec3Layout());
    registry.seal();

    const Vec3 value{1.5F, -2.0F, 0.25F};
    const StructValue record = StructValue::fromTyped(type, value);

    Writer writer{WriterOptions{}.withTypes(&registry)};
    writer.writeStructRaw(record.typeId(), record.data());
    const ByteVector bytes = writer.takeBytes();

    // The streaming reader with the registry: the size check passes.
    Reader reader{bytes, ReadLimits{}, 0, &registry};
    const auto view = reader.readStruct();
    BINJSON2_REQUIRE(view.has_value());
    BINJSON2_CHECK(view->typeId == 1);
    BINJSON2_CHECK(view->record.size() == 12);
    BINJSON2_CHECK(reader.finish().has_value());

    // The DOM read attaches the registered type.
    const auto decoded = decodeValue(bytes, ReadLimits{}, &registry);
    BINJSON2_REQUIRE(decoded.has_value());
    const auto structPointer = decoded->asStruct();
    BINJSON2_REQUIRE(structPointer.has_value());
    const StructValue& decodedRecord = **structPointer;
    BINJSON2_CHECK(decodedRecord.type() == &type);
    expectVec(decodedRecord.as<Vec3>(), value, "as<T>()");
    expectVec(decodedRecord.as<Vec3>(registry), value, "as<T>(registry)");
    BINJSON2_CHECK(encodeValue(*decoded, WriterOptions{}.withTypes(&registry)) == bytes);
}

BINJSON2_TEST(typed_struct_errors)
{
    const StructLayout layout = vec3Layout();
    TypeRegistry vecRegistry;
    const RegisteredType& vecType = vecRegistry.registerStruct<Vec3>(1, "vec3", layout);
    vecRegistry.seal();

    TypeRegistry otherRegistry;
    otherRegistry.registerStruct<Other3>(1, "other", layout);
    otherRegistry.seal();

    const Vec3 value{3.0F, 4.0F, 5.0F};
    const StructValue record = StructValue::fromTyped(vecType, value);
    const auto asValue = Value::structValue(std::make_shared<StructValue>(record));
    const ByteVector bytes = encodeValue(asValue, WriterOptions{}.withTypes(&vecRegistry));

    // Without the registry the struct is opaque: UnknownType.
    const auto plain = decodeValue(bytes);
    BINJSON2_REQUIRE(plain.has_value());
    const auto plainStruct = plain->asStruct();
    BINJSON2_REQUIRE(plainStruct.has_value());
    BINJSON2_CHECK((*plainStruct)->type() == nullptr);
    expectCode((*plainStruct)->as<Vec3>(), ErrorCode::UnknownType, "opaque as<T>()");
    expectVec((*plainStruct)->as<Vec3>(vecRegistry), value, "opaque as<T>(registry)");

    // A registry with another C++ type for the same id: CustomTypeMismatch.
    const auto typed = decodeValue(bytes, ReadLimits{}, &otherRegistry);
    BINJSON2_REQUIRE(typed.has_value());
    const auto otherStruct = typed->asStruct();
    BINJSON2_REQUIRE(otherStruct.has_value());
    expectCode((*otherStruct)->as<Vec3>(), ErrorCode::CustomTypeMismatch, "wrong token as<T>()");
    const auto other = (*otherStruct)->as<Other3>();
    BINJSON2_REQUIRE(other.has_value());
    BINJSON2_CHECK(sameFloat(other->a, 3.0F));
    BINJSON2_CHECK(sameFloat(other->c, 5.0F));

    // A raw 8-byte record of id 1: the registry resolves T by type and catches the size.
    const std::array<Byte, 8> shortRecord{};
    const StructValue shortStruct =
        StructValue::fromRaw(1, Bytes{shortRecord.data(), shortRecord.size()});
    expectCode(shortStruct.as<Vec3>(), ErrorCode::UnknownType, "short opaque as<T>()");
    expectCode(shortStruct.as<Vec3>(vecRegistry), ErrorCode::StructSizeMismatch,
               "short as<T>(registry)");

    // Another id: CustomTypeMismatch (the id, not the size, is compared first).
    const std::array<Byte, 12> twelve{};
    const StructValue wrongId = StructValue::fromRaw(2, Bytes{twelve.data(), twelve.size()});
    expectCode(wrongId.as<Vec3>(vecRegistry), ErrorCode::CustomTypeMismatch,
               "wrong id as<T>(registry)");

    // A raw registration binds no C++ type: the record exists but the token does not match.
    TypeRegistry rawRegistry;
    const RegisteredType& rawType = rawRegistry.registerStruct(1, "vec3", layout);
    const StructValue rawStruct =
        StructValue::fromRaw(1, Bytes{twelve.data(), twelve.size()}, &rawType);
    expectCode(rawStruct.as<Vec3>(), ErrorCode::CustomTypeMismatch, "raw token as<T>()");
}

// ---------------------------------------------------------------------------- typed blocks

BINJSON2_TEST(typed_block_roundtrip)
{
    TypeRegistry registry;
    const RegisteredType& type = registry.registerStruct<Vec3>(1, "vec3", vec3Layout());
    registry.seal();

    std::vector<Vec3> points(100);
    for (Size index = 0; index < points.size(); ++index)
    {
        points[index] = Vec3{static_cast<Float32>(index), -static_cast<Float32>(index),
                             static_cast<Float32>(index) * 0.5F};
    }

    const Block block = Block::fromTyped(type, std::span<const Vec3>{points});
    BINJSON2_CHECK(block.typeId() == 1);
    BINJSON2_CHECK(block.recordSize() == 12);
    BINJSON2_CHECK(block.count() == 100);
    BINJSON2_CHECK(block.data().size() == 1200);
    BINJSON2_CHECK(block.type() == &type);

    expectVec(block.get<Vec3>(7), points[7], "block get<T>");
    const auto array = block.toArray<Vec3>();
    BINJSON2_REQUIRE(array.has_value());
    BINJSON2_CHECK(array->size() == 100);
    BINJSON2_CHECK(sameVec((*array)[99], points[99]));
    const auto registryArray = block.toArray<Vec3>(registry);
    BINJSON2_REQUIRE(registryArray.has_value());
    BINJSON2_CHECK(sameVec((*registryArray)[42], points[42]));

    std::vector<Vec3> destination(200, Vec3{9.0F, 9.0F, 9.0F});
    const Status copied = block.copyTo<Vec3>(std::span<Vec3>{destination});
    BINJSON2_REQUIRE(copied.has_value());
    BINJSON2_CHECK(sameVec(destination[99], points[99]));
    BINJSON2_CHECK(sameVec(destination[100], Vec3{9.0F, 9.0F, 9.0F}));

    // Through the canonical writer and back through the DOM.
    Writer writer{WriterOptions{}.withTypes(&registry)};
    writer.writeBlockRaw(block.typeId(), block.recordSize(), block.count(), block.data());
    const ByteVector bytes = writer.takeBytes();
    const auto decoded = decodeValue(bytes, ReadLimits{}, &registry);
    BINJSON2_REQUIRE(decoded.has_value());
    const auto decodedBlock = decoded->asBlock();
    BINJSON2_REQUIRE(decodedBlock.has_value());
    BINJSON2_CHECK((*decodedBlock)->count() == 100);
    const auto decodedArray = (*decodedBlock)->toArray<Vec3>();
    BINJSON2_REQUIRE(decodedArray.has_value());
    BINJSON2_CHECK(sameVec((*decodedArray)[7], points[7]));
    BINJSON2_CHECK(encodeValue(*decoded, WriterOptions{}.withTypes(&registry)) == bytes);

    // An empty block is a valid one.
    const Block empty = Block::fromTyped(type, std::span<const Vec3>{});
    BINJSON2_CHECK(empty.count() == 0);
    BINJSON2_CHECK(empty.data().empty());
    const auto emptyArray = empty.toArray<Vec3>();
    BINJSON2_REQUIRE(emptyArray.has_value());
    BINJSON2_CHECK(emptyArray->empty());
}

BINJSON2_TEST(typed_block_errors)
{
    const StructLayout layout = vec3Layout();
    TypeRegistry registry;
    const RegisteredType& type = registry.registerStruct<Vec3>(1, "vec3", layout);
    registry.seal();

    TypeRegistry otherRegistry;
    otherRegistry.registerStruct<Other3>(1, "other", layout);
    otherRegistry.seal();

    std::array<Byte, 8> eight{};
    const Block shortBlock = Block::fromRaw(1, 8, 1, Bytes{eight.data(), eight.size()});
    expectCode(shortBlock.toArray<Vec3>(), ErrorCode::UnknownType, "opaque toArray<T>()");
    expectCode(shortBlock.get<Vec3>(0), ErrorCode::UnknownType, "opaque get<T>()");
    expectCode(shortBlock.copyTo<Vec3>(std::span<Vec3>{}), ErrorCode::UnknownType,
               "opaque copyTo<T>()");
    expectCode(shortBlock.toObjects(), ErrorCode::UnknownType, "opaque toObjects()");
    expectCode(shortBlock.toArray<Vec3>(registry), ErrorCode::StructSizeMismatch,
               "short toArray<T>(registry)");

    std::array<Byte, 12> twelve{};
    const Block wrongId = Block::fromRaw(2, 12, 1, Bytes{twelve.data(), twelve.size()});
    expectCode(wrongId.toArray<Vec3>(registry), ErrorCode::CustomTypeMismatch,
               "wrong id toArray<T>(registry)");

    const Block other = Block::fromRaw(1, 12, 1, Bytes{twelve.data(), twelve.size()},
                                       otherRegistry.findStruct(1));
    BINJSON2_REQUIRE(other.type() != nullptr);
    expectCode(other.toArray<Vec3>(), ErrorCode::CustomTypeMismatch, "wrong token toArray<T>()");
    expectCode(other.get<Vec3>(0), ErrorCode::CustomTypeMismatch, "wrong token get<T>()");
    expectCode(other.copyTo<Vec3>(std::span<Vec3>{}), ErrorCode::CustomTypeMismatch,
               "wrong token copyTo<T>()");

    // A block read with the registry keeps its typed access.
    Writer writer{WriterOptions{}.withTypes(&registry)};
    writer.writeBlockRaw(type.id(), 12, 1, Bytes{twelve.data(), twelve.size()});
    const ByteVector bytes = writer.takeBytes();
    const auto decoded = decodeValue(bytes, ReadLimits{}, &registry);
    BINJSON2_REQUIRE(decoded.has_value());
    const auto decodedBlock = decoded->asBlock();
    BINJSON2_REQUIRE(decodedBlock.has_value());
    BINJSON2_CHECK((*decodedBlock)->type() == &type);
}

BINJSON2_TEST(typed_block_objects)
{
    TypeRegistry registry;
    const RegisteredType& type = registry.registerStruct<Vec3>(1, "vec3", vec3Layout());
    registry.seal();

    const std::array<Vec3, 2> points{Vec3{1.0F, 2.0F, 3.0F}, Vec3{-1.0F, -2.0F, -3.0F}};
    const Block block = Block::fromTyped(type, std::span<const Vec3>{points});
    const auto objects = block.toObjects();
    BINJSON2_REQUIRE(objects.has_value());
    BINJSON2_CHECK(objects->size() == 2);

    const Value& first = objects->at(0);
    const auto firstObject = first.asObject();
    BINJSON2_REQUIRE(firstObject.has_value());
    BINJSON2_CHECK((*firstObject)->size() == 3);
    const auto y = (*firstObject)->at("y").asFloat32();
    BINJSON2_REQUIRE(y.has_value());
    BINJSON2_CHECK(sameFloat(*y, 2.0F));

    const Value& second = objects->at(1);
    const auto secondObject = second.asObject();
    BINJSON2_REQUIRE(secondObject.has_value());
    const auto z = (*secondObject)->at("z").asFloat32();
    BINJSON2_REQUIRE(z.has_value());
    BINJSON2_CHECK(sameFloat(*z, -3.0F));
}

// ---------------------------------------------------------------------------- extensions

BINJSON2_TEST(typed_extension_roundtrip)
{
    TagConverter tagConverter;
    TypeRegistry registry;
    const RegisteredType& type = registry.registerExtension<Tag>(40, "tag", tagConverter);
    const RegisteredType& blob = registry.registerExtension(41, "blob");
    registry.seal();
    BINJSON2_CHECK(type.payloadIsValue());
    BINJSON2_CHECK(!blob.payloadIsValue());

    const Tag tag{"first", 1};
    const Extension extension = Extension::fromTyped(type, tag);
    BINJSON2_CHECK(extension.typeId() == 40);
    BINJSON2_CHECK(extension.type() == &type);
    BINJSON2_CHECK(!extension.payload().empty());

    // The payload is one canonical value: it equals the converter's own encoding.
    const auto payloadValue = tagConverter.toValue(tag);
    BINJSON2_REQUIRE(payloadValue.has_value());
    const auto decodedPayload = extension.payloadAsValue();
    BINJSON2_REQUIRE(decodedPayload.has_value());
    BINJSON2_CHECK(*decodedPayload == *payloadValue);

    Writer writer{WriterOptions{}.withTypes(&registry)};
    writer.writeExtensionRaw(extension.typeId(), extension.payload());
    const ByteVector bytes = writer.takeBytes();

    // Known extension: the payload decodes through the converter with the registry.
    const auto decoded = decodeValue(bytes, ReadLimits{}, &registry);
    BINJSON2_REQUIRE(decoded.has_value());
    const auto decodedExtension = decoded->asExtension();
    BINJSON2_REQUIRE(decodedExtension.has_value());
    BINJSON2_CHECK((*decodedExtension)->type() == &type);
    const auto typed = (*decodedExtension)->as<Tag>();
    BINJSON2_REQUIRE(typed.has_value());
    BINJSON2_CHECK(sameTag(*typed, tag));
    const auto typedRegistry = (*decodedExtension)->as<Tag>(registry);
    BINJSON2_REQUIRE(typedRegistry.has_value());
    BINJSON2_CHECK(sameTag(*typedRegistry, tag));
    const auto asValue = (*decodedExtension)->payloadAsValue();
    BINJSON2_REQUIRE(asValue.has_value());
    const auto object = asValue->asObject();
    BINJSON2_REQUIRE(object.has_value());
    const auto name = (*object)->at("name").asString();
    BINJSON2_REQUIRE(name.has_value());
    BINJSON2_CHECK(*name == "first");
    const auto level = (*object)->at("level").asInt32();
    BINJSON2_REQUIRE(level.has_value());
    BINJSON2_CHECK(*level == 1);
    BINJSON2_CHECK(encodeValue(*decoded, WriterOptions{}.withTypes(&registry)) == bytes);

    // Without the registry the extension is opaque: UnknownType for the payload, but the
    // registry overload still resolves it by id.
    const auto plain = decodeValue(bytes);
    BINJSON2_REQUIRE(plain.has_value());
    const auto plainExtension = plain->asExtension();
    BINJSON2_REQUIRE(plainExtension.has_value());
    BINJSON2_CHECK((*plainExtension)->type() == nullptr);
    expectCode((*plainExtension)->as<Tag>(), ErrorCode::UnknownType, "opaque as<T>()");
    const auto opaqueTyped = (*plainExtension)->as<Tag>(registry);
    BINJSON2_REQUIRE(opaqueTyped.has_value());
    BINJSON2_CHECK(sameTag(*opaqueTyped, tag));

    // An extension without a converter keeps its raw payload and is not a value.
    Writer rawWriter;
    rawWriter.writeInt64(7);
    const ByteVector rawPayload = rawWriter.takeBytes();
    const Extension rawExtension =
        Extension::fromRaw(41, Bytes{rawPayload.data(), rawPayload.size()}, &blob);
    expectCode(rawExtension.as<Tag>(), ErrorCode::CustomTypeMismatch, "raw as<T>()");
    const auto rawValue = rawExtension.payloadAsValue();
    BINJSON2_REQUIRE(rawValue.has_value());
    BINJSON2_CHECK(rawValue->isInteger());
    const auto rawInteger = rawValue->asInt64();
    BINJSON2_REQUIRE(rawInteger.has_value());
    BINJSON2_CHECK(*rawInteger == 7);
}

BINJSON2_TEST(typed_extension_value_defaults)
{
    const TagConverter converter;
    const Tag tag{"a", 7};

    const auto value = converter.toValue(tag);
    BINJSON2_REQUIRE(value.has_value());
    BINJSON2_CHECK(value->isObject());
    const auto object = value->asObject();
    BINJSON2_REQUIRE(object.has_value());
    BINJSON2_CHECK((*object)->size() == 2);

    const auto back = converter.fromValue(*value);
    BINJSON2_REQUIRE(back.has_value());
    BINJSON2_CHECK(sameTag(*back, tag));

    // A DOM value that is not this converter's shape is TypeMismatch (a payload data error).
    expectCode(converter.fromValue(Value::int64(5)), ErrorCode::TypeMismatch,
               "fromValue of an integer");

    // An empty string is a valid payload value.
    const Tag empty{"", 0};
    const auto emptyValue = converter.toValue(empty);
    BINJSON2_REQUIRE(emptyValue.has_value());
    const auto emptyBack = converter.fromValue(*emptyValue);
    BINJSON2_REQUIRE(emptyBack.has_value());
    BINJSON2_CHECK(sameTag(*emptyBack, empty));

    // A large bare payload round trips through the default mapping.
    const TextPayloadConverter textConverter;
    const String large(100000, 'a');
    const auto largeValue = textConverter.toValue(TextPayload{large});
    BINJSON2_REQUIRE(largeValue.has_value());
    const auto largeBack = textConverter.fromValue(*largeValue);
    BINJSON2_REQUIRE(largeBack.has_value());
    BINJSON2_CHECK(largeBack->text == large);
}

BINJSON2_TEST(typed_extension_payloads)
{
    TextPayloadConverter textConverter;
    TypeRegistry registry;
    const RegisteredType& type = registry.registerExtension<TextPayload>(50, "text",
                                                                        textConverter);
    registry.seal();

    // Empty and large payloads: the payload writer and reader are independent roots.
    for (const Size size : {Size{0}, Size{100000}})
    {
        const String text(size, 'a');
        const Extension extension = Extension::fromTyped(type, TextPayload{text});
        Writer writer{WriterOptions{}.withTypes(&registry)};
        writer.writeExtensionRaw(extension.typeId(), extension.payload());
        const ByteVector bytes = writer.takeBytes();

        const auto decoded = decodeValue(bytes, ReadLimits{}, &registry);
        BINJSON2_REQUIRE(decoded.has_value());
        const auto decodedExtension = decoded->asExtension();
        BINJSON2_REQUIRE(decodedExtension.has_value());
        const auto typed = (*decodedExtension)->as<TextPayload>();
        BINJSON2_REQUIRE(typed.has_value());
        BINJSON2_CHECK(typed->text.size() == size);
        if (size > 0)
        {
            BINJSON2_CHECK(typed->text.front() == 'a');
            BINJSON2_CHECK(typed->text.back() == 'a');
        }

        const auto payload = (*decodedExtension)->payloadAsValue();
        BINJSON2_REQUIRE(payload.has_value());
        const auto payloadText = payload->asString();
        BINJSON2_REQUIRE(payloadText.has_value());
        BINJSON2_CHECK(payloadText->size() == size);
    }
}

BINJSON2_TEST(typed_extension_errors)
{
    const TagConverter converter;
    TypeRegistry registry;
    const RegisteredType& tagType = registry.registerExtension<Tag>(40, "tag", converter);
    registry.registerExtension(41, "blob");
    registry.seal();

    const Extension extension = Extension::fromTyped(tagType, Tag{"x", 3});

    // A registry that binds Tag to another id: CustomTypeMismatch before any decode.
    TypeRegistry otherRegistry;
    otherRegistry.registerExtension<Tag>(43, "tag", converter);
    otherRegistry.seal();
    expectCode(extension.as<Tag>(otherRegistry), ErrorCode::CustomTypeMismatch,
               "extension id mismatch");

    // A payload that is not one complete value: TrailingBytes from payloadAsValue.
    Writer payloadWriter;
    payloadWriter.writeInt64(7);
    ByteVector trailing = payloadWriter.takeBytes();
    trailing.push_back(0x00);
    const Extension trailingExtension =
        Extension::fromRaw(40, Bytes{trailing.data(), trailing.size()}, &tagType);
    expectCode(trailingExtension.payloadAsValue(), ErrorCode::TrailingBytes,
               "payload with trailing bytes");

    // A payload with no value at all: Truncated.
    const Extension emptyExtension = Extension::fromRaw(40, Bytes{}, &tagType);
    expectCode(emptyExtension.payloadAsValue(), ErrorCode::Truncated, "empty payload");

    // A registered extension without a converter is not a value.
    const std::array<Byte, 2> raw{0xDE, 0xAD};
    const Extension rawExtension =
        Extension::fromRaw(41, Bytes{raw.data(), raw.size()}, registry.findExtension(41));
    expectCode(rawExtension.as<Tag>(), ErrorCode::CustomTypeMismatch, "raw extension as<T>()");
    expectCode(rawExtension.as<Tag>(registry), ErrorCode::CustomTypeMismatch,
               "raw extension as<T>(registry)");
}

BINJSON2_TEST(typed_extension_nested_registry)
{
    HolderConverter holderConverter;
    TypeRegistry registry;
    const RegisteredType& vecType = registry.registerStruct<Vec3>(1, "vec3", vec3Layout());
    const RegisteredType& holderType =
        registry.registerExtension<Holder>(60, "holder", holderConverter);
    registry.seal();

    const Holder holder{Vec3{1.0F, 2.0F, 3.0F}, 9};
    const Extension extension = Extension::fromTyped(holderType, holder);

    Writer writer{WriterOptions{}.withTypes(&registry)};
    writer.writeExtensionRaw(extension.typeId(), extension.payload());
    const ByteVector bytes = writer.takeBytes();

    // The nested payload writer and reader carried the registry: the struct id resolves.
    const auto decoded = decodeValue(bytes, ReadLimits{}, &registry);
    BINJSON2_REQUIRE(decoded.has_value());
    const auto decodedExtension = decoded->asExtension();
    BINJSON2_REQUIRE(decodedExtension.has_value());
    const auto typed = (*decodedExtension)->as<Holder>();
    BINJSON2_REQUIRE(typed.has_value());
    BINJSON2_CHECK(sameVec(typed->point, holder.point));
    BINJSON2_CHECK(typed->tag == holder.tag);

    const auto payload = (*decodedExtension)->payloadAsValue();
    BINJSON2_REQUIRE(payload.has_value());
    const auto payloadObject = payload->asObject();
    BINJSON2_REQUIRE(payloadObject.has_value());
    const auto payloadStruct = (*payloadObject)->at("point").asStruct();
    BINJSON2_REQUIRE(payloadStruct.has_value());
    BINJSON2_CHECK((*payloadStruct)->type() == &vecType);
    const auto payloadPoint = (*payloadStruct)->as<Vec3>();
    BINJSON2_REQUIRE(payloadPoint.has_value());
    BINJSON2_CHECK(sameVec(*payloadPoint, holder.point));

    // An opaque extension resolved by the registry still decodes its payload.
    const auto plain = decodeValue(bytes);
    BINJSON2_REQUIRE(plain.has_value());
    const auto plainExtension = plain->asExtension();
    BINJSON2_REQUIRE(plainExtension.has_value());
    expectCode((*plainExtension)->as<Holder>(), ErrorCode::UnknownType, "opaque holder");
    const auto opaqueTyped = (*plainExtension)->as<Holder>(registry);
    BINJSON2_REQUIRE(opaqueTyped.has_value());
    BINJSON2_CHECK(sameVec(opaqueTyped->point, holder.point));

    // A crafted nested struct of the wrong size is caught by the nested reader's registry
    // check: StructSizeMismatch, never a short record. The payload is written without the
    // registry, so the bad size survives to the decode.
    Writer badWriter;
    const std::array<Byte, 8> eight{};
    badWriter.beginObject(2);
    badWriter.key("tag");
    badWriter.writeInt64(1);
    badWriter.key("point");
    badWriter.writeStructRaw(1, Bytes{eight.data(), eight.size()});
    badWriter.endObject();
    const ByteVector badPayload = badWriter.takeBytes();
    const Extension badExtension =
        Extension::fromRaw(60, Bytes{badPayload.data(), badPayload.size()}, &holderType);
    expectCode(badExtension.as<Holder>(), ErrorCode::StructSizeMismatch,
               "nested struct size mismatch");
    expectCode(badExtension.payloadAsValue(), ErrorCode::StructSizeMismatch,
               "nested payloadAsValue registry");
}

// ---------------------------------------------------------------------------- chrono (Q-012)

BINJSON2_TEST(chrono_roundtrip)
{
    using std::chrono::milliseconds;
    using TimePoint = Value::TimePoint;

    // The canonical type is a whole-millisecond system-clock instant, independent of the
    // implementation-defined system_clock::duration.
    static_assert(std::is_same_v<TimePoint, std::chrono::sys_time<std::chrono::milliseconds>>);
    BINJSON2_CHECK(TimePoint::period::num == 1);
    BINJSON2_CHECK(TimePoint::period::den == 1000);

    const TimePoint epoch{};
    BINJSON2_CHECK(Value::fromTimePoint(epoch) == Value::timestamp(0));
    BINJSON2_CHECK(Value::fromTimePoint(epoch + milliseconds{1234}) == Value::timestamp(1234));
    BINJSON2_CHECK(Value::fromTimePoint(epoch - milliseconds{1234}) == Value::timestamp(-1234));
    // +0 and -0 are the same whole millisecond.
    BINJSON2_CHECK(Value::fromTimePoint(epoch + milliseconds{0}) == Value::timestamp(0));
    BINJSON2_CHECK(Value::fromTimePoint(epoch - milliseconds{0}) == Value::timestamp(0));

    // The canonical type holds the whole .NET range on every compiler, boundaries included.
    for (const Int64 millisecondsValue :
         {Int64{0}, Int64{1}, Int64{-1}, Int64{1000}, Int64{-1000}, Int64{86400000},
          Int64{-86400000}, Value::MinDateTimeMilliseconds, Value::MaxDateTimeMilliseconds})
    {
        const Value value = Value::timestamp(millisecondsValue);
        const auto instant = value.asTimePoint();
        BINJSON2_REQUIRE_MSG(
            instant.has_value(),
            "timestamp " + std::to_string(millisecondsValue) + ": " +
                (instant ? std::string{} : std::string{instant.error().to_string()}));
        BINJSON2_CHECK(*instant == TimePoint{milliseconds{millisecondsValue}});
        BINJSON2_CHECK(Value::fromTimePoint(*instant) == value);
    }

    // The platform-clock convenience round trips an instant the clock can hold.
    const auto clockBack = Value::timestamp(1234).asSystemClock();
    BINJSON2_REQUIRE(clockBack.has_value());
    BINJSON2_CHECK(Value::fromSystemClock(*clockBack) == Value::timestamp(1234));

    // A non-timestamp is TypeMismatch for both views.
    expectCode(Value::int64(0).asTimePoint(), ErrorCode::TypeMismatch, "integer as a time point");
    expectCode(Value::float64(0.0).asTimePoint(), ErrorCode::TypeMismatch,
               "float as a time point");
    expectCode(Value::nullValue().asTimePoint(), ErrorCode::TypeMismatch, "null as a time point");
    expectCode(Value::int64(0).asSystemClock(), ErrorCode::TypeMismatch,
               "integer as a clock instant");
}

BINJSON2_TEST(chrono_flooring)
{
    using std::chrono::microseconds;
    using std::chrono::milliseconds;
    using std::chrono::system_clock;

    const system_clock::time_point epoch{};
    // The C# BJTime rule: sub-millisecond digits are dropped towards the past, so a negative
    // instant floors away from zero.
    BINJSON2_CHECK(Value::fromSystemClock(epoch + microseconds{999}) == Value::timestamp(0));
    BINJSON2_CHECK(Value::fromSystemClock(epoch + milliseconds{1} + microseconds{999}) ==
                   Value::timestamp(1));
    BINJSON2_CHECK(Value::fromSystemClock(epoch - microseconds{1}) == Value::timestamp(-1));
    BINJSON2_CHECK(Value::fromSystemClock(epoch - microseconds{999}) == Value::timestamp(-1));
    BINJSON2_CHECK(Value::fromSystemClock(epoch - milliseconds{1} - microseconds{1}) ==
                   Value::timestamp(-2));

    const auto negative = Value::fromSystemClock(epoch - microseconds{1}).asTimestamp();
    BINJSON2_REQUIRE(negative.has_value());
    BINJSON2_CHECK(*negative == -1);

    // The clock view returns the floored instant at the clock's own precision.
    const auto clock = Value::timestamp(-1).asSystemClock();
    BINJSON2_REQUIRE(clock.has_value());
    BINJSON2_CHECK(Value::fromSystemClock(*clock) == Value::timestamp(-1));
}

BINJSON2_TEST(chrono_range)
{
    using std::chrono::milliseconds;
    using std::chrono::system_clock;
    using TimePoint = Value::TimePoint;

    constexpr Int64 minMilliseconds = Value::MinDateTimeMilliseconds;
    constexpr Int64 maxMilliseconds = Value::MaxDateTimeMilliseconds;
    BINJSON2_CHECK(minMilliseconds == -62135596800000LL);
    BINJSON2_CHECK(maxMilliseconds == 253402300799999LL);

    // Outside the .NET range: NumberOutOfRange from the canonical view and from the clock view.
    expectCode(Value::timestamp(minMilliseconds - 1).asTimePoint(), ErrorCode::NumberOutOfRange,
               "before year 1");
    expectCode(Value::timestamp(maxMilliseconds + 1).asTimePoint(), ErrorCode::NumberOutOfRange,
               "after year 9999");
    expectCode(Value::timestamp(std::numeric_limits<Int64>::min()).asTimePoint(),
               ErrorCode::NumberOutOfRange, "int64 min");
    expectCode(Value::timestamp(std::numeric_limits<Int64>::max()).asTimePoint(),
               ErrorCode::NumberOutOfRange, "int64 max");
    expectCode(Value::timestamp(minMilliseconds - 1).asSystemClock(),
               ErrorCode::NumberOutOfRange, "clock view before year 1");
    expectCode(Value::timestamp(maxMilliseconds + 1).asSystemClock(),
               ErrorCode::NumberOutOfRange, "clock view after year 9999");

    // The canonical type always holds the .NET boundaries.
    for (const Int64 boundary : {minMilliseconds, maxMilliseconds})
    {
        const Value value = Value::timestamp(boundary);
        const auto instant = value.asTimePoint();
        BINJSON2_REQUIRE_MSG(instant.has_value(), "boundary " + std::to_string(boundary));
        BINJSON2_CHECK(*instant == TimePoint{milliseconds{boundary}});
        BINJSON2_CHECK(Value::fromTimePoint(*instant) == value);
    }

    // A .NET-range instant after a nanosecond clock's int64 range (about year 2286): the
    // canonical type still holds it; the platform clock either holds it or reports
    // NumberOutOfRange, never an overflow.
    constexpr Int64 afterNanosecondClock = 10000000000000LL;
    BINJSON2_CHECK(afterNanosecondClock <= maxMilliseconds);
    const Value future = Value::timestamp(afterNanosecondClock);
    const auto canonical = future.asTimePoint();
    BINJSON2_REQUIRE(canonical.has_value());
    BINJSON2_CHECK(*canonical == TimePoint{milliseconds{afterNanosecondClock}});
    BINJSON2_CHECK(Value::fromTimePoint(*canonical) == future);

    // The clock may be finer than a millisecond (100 ns on MSVC, 1 ns in libstdc++) and its
    // signed duration range ends before year 9999 on a nanosecond clock. The clock view reports
    // NumberOutOfRange instead of overflowing; this branch is computed, not hard-coded.
    const auto clockMaxMilliseconds = static_cast<Int64>(
        std::chrono::duration_cast<milliseconds>(system_clock::duration::max()).count());
    const auto clockMinMilliseconds = static_cast<Int64>(
        std::chrono::duration_cast<milliseconds>(system_clock::duration::min()).count());
    const bool clockCoversDateTime =
        clockMinMilliseconds <= minMilliseconds && clockMaxMilliseconds >= maxMilliseconds;

    if (clockCoversDateTime)
    {
        for (const Int64 boundary : {minMilliseconds, maxMilliseconds})
        {
            const auto instant = Value::timestamp(boundary).asSystemClock();
            BINJSON2_REQUIRE_MSG(instant.has_value(),
                                 "clock boundary " + std::to_string(boundary));
            BINJSON2_CHECK(Value::fromSystemClock(*instant) == Value::timestamp(boundary));
        }
    }
    else
    {
        expectCode(Value::timestamp(minMilliseconds).asSystemClock(),
                   ErrorCode::NumberOutOfRange, "year 1 outside the clock range");
        expectCode(Value::timestamp(maxMilliseconds).asSystemClock(),
                   ErrorCode::NumberOutOfRange, "year 9999 outside the clock range");
    }

    const bool clockCoversFuture = clockMinMilliseconds <= afterNanosecondClock &&
                                   clockMaxMilliseconds >= afterNanosecondClock;
    if (clockCoversFuture)
    {
        const auto instant = future.asSystemClock();
        BINJSON2_REQUIRE(instant.has_value());
        BINJSON2_CHECK(Value::fromSystemClock(*instant) == future);
    }
    else
    {
        expectCode(future.asSystemClock(), ErrorCode::NumberOutOfRange,
                   "year 2286 outside a nanosecond clock");
    }
}

} // namespace

int main()
{
    return test_support::runAll();
}

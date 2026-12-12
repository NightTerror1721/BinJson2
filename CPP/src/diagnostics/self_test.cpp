#include <binjson2/diagnostics/self_test.hpp>

#include <binjson2/container/container.hpp>
#include <binjson2/container/document.hpp>
#include <binjson2/container/encode_options.hpp>
#include <binjson2/container/integrity_key.hpp>
#include <binjson2/conversion/converter.hpp>
#include <binjson2/core/errors.hpp>
#include <binjson2/core/fourcc.hpp>
#include <binjson2/diagnostics/canonical.hpp>
#include <binjson2/diagnostics/self_test_vectors.hpp>
#include <binjson2/dom/array.hpp>
#include <binjson2/dom/block.hpp>
#include <binjson2/dom/dom_reader.hpp>
#include <binjson2/dom/dom_writer.hpp>
#include <binjson2/dom/extension.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_value.hpp>
#include <binjson2/dom/typed_array.hpp>
#include <binjson2/dom/typed_dom.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/io/element_type.hpp>
#include <binjson2/io/read_limits.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/io/reader_types.hpp>
#include <binjson2/io/writer.hpp>
#include <binjson2/io/writer_options.hpp>
#include <binjson2/io/writer_types.hpp>
#include <binjson2/json/json.hpp>
#include <binjson2/json/json_options.hpp>
#include <binjson2/types/field_type.hpp>
#include <binjson2/types/registry.hpp>
#include <binjson2/types/struct_layout.hpp>
#include <binjson2/version.hpp>

#include <internal/hex.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace binjson2 {
namespace {

// ---------------------------------------------------------------------------- shared helpers

[[nodiscard]] Bytes asBytes(const ByteVector& data) noexcept
{
    return Bytes{data.data(), data.size()};
}

[[nodiscard]] bool sameBytes(Bytes left, Bytes right) noexcept
{
    return left.size() == right.size() && std::equal(left.begin(), left.end(), right.begin());
}

// The failure text of an error the checks expected, or an empty string when the code and limit
// are the ones the vector names (the C# `e.Code != v.Error || e.Limit != v.Limit` branch).
[[nodiscard]] String expectError(const Error& error, ErrorCode code, LimitKind limit)
{
    if (error.code() == code && error.limit() == limit)
    {
        return {};
    }
    return error.to_string() + ", expected " + String{codeName(code)} + "/" +
           String{limitName(limit)};
}

// One value vector's bytes, or nullopt when the embedded array has no such value (the C#
// `VectorBytes` throws; here the check reports it).
[[nodiscard]] std::optional<ByteVector> vectorBytes(StringView name)
{
    for (const selftest::ValueVector& vector : selftest::values())
    {
        if (vector.name == name)
        {
            return detail::decodeHex(vector.hex);
        }
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------- check collector

// Counts one check per call, catches everything and keeps the failure lines, mirroring the C#
// `Check` helper. Library failures are `Result` values and never throw; a user converter may,
// so every body runs inside the try block.
class SelfTestRun final {
public:
    SelfTestRun() = default;
    SelfTestRun(const SelfTestRun&) = delete;
    SelfTestRun& operator=(const SelfTestRun&) = delete;
    SelfTestRun(SelfTestRun&&) noexcept = delete;
    SelfTestRun& operator=(SelfTestRun&&) noexcept = delete;
    ~SelfTestRun() = default;

    // Runs one check; true when it passed. A non-empty problem, a std::exception and an unknown
    // exception all record a failure with the check's name.
    template <class Body>
    bool check(StringView name, Body&& body)
    {
        ++_checks;
        try
        {
            const String problem = body();
            if (!problem.empty())
            {
                _failures.push_back(String{name} + ": " + problem);
                return false;
            }
            return true;
        }
        catch (const std::exception& error)
        {
            _failures.push_back(String{name} + ": " + error.what());
        }
        catch (...)
        {
            _failures.push_back(String{name} + ": unknown exception");
        }
        return false;
    }

    // A check that fails before it can run a body (bad embedded hex, a broken registry). The C#
    // reference counts these the same way.
    void recordFailure(String text)
    {
        ++_checks;
        _failures.push_back(std::move(text));
    }

    [[nodiscard]] Size checks() const noexcept { return _checks; }

    [[nodiscard]] std::vector<String> takeFailures() { return std::move(_failures); }

private:
    Size _checks = 0;
    std::vector<String> _failures{};
};

// ---------------------------------------------------------------------------- non-finite values

// True when a float32/float64 record field holds NaN or an infinity.
[[nodiscard]] bool recordHasNonFinite(const StructLayout& layout, Bytes record)
{
    if (record.size() < layout.size())
    {
        return false;
    }
    for (Size index = 0; index < layout.fieldCount(); ++index)
    {
        const FieldType type = layout.field(index).type;
        if (type == FieldType::Float32)
        {
            UInt32 bits = 0;
            const FieldValue field = layout.getField(record, index);
            if (field.tryGetFloat32Bits(bits) && !std::isfinite(std::bit_cast<Float32>(bits)))
            {
                return true;
            }
        }
        else if (type == FieldType::Float64)
        {
            UInt64 bits = 0;
            const FieldValue field = layout.getField(record, index);
            if (field.tryGetFloat64Bits(bits) && !std::isfinite(std::bit_cast<Float64>(bits)))
            {
                return true;
            }
        }
    }
    return false;
}

// True when a JSON-incompatible float (NaN or an infinity) is reachable from `value`, including
// typed arrays, known struct/block fields and a converter-backed extension payload. The C#
// reference catches the InvalidOperationException of BJJson.Serialize; C++ asserts instead, so
// it must decide before the call. A tree that deep or a payload that does not decode cannot
// reach a float in the JSON text, so both are treated as finite.
[[nodiscard]] bool hasNonFinite(const Value& value, Size depth = 0)
{
    if (depth > ReadLimits::MaxDepthCap)
    {
        return false;
    }

    switch (value.kind())
    {
        case Value::Kind::Float:
        {
            if (value.numberKind() == NumberKind::Float32)
            {
                const auto bits = static_cast<UInt32>(value.bits());
                return !std::isfinite(std::bit_cast<Float32>(bits));
            }
            return !std::isfinite(std::bit_cast<Float64>(value.bits()));
        }
        case Value::Kind::Array:
        {
            const Result<Array*> array = value.asArray();
            if (!array)
            {
                return false;
            }
            for (const Value& item : (*array)->items())
            {
                if (hasNonFinite(item, depth + 1))
                {
                    return true;
                }
            }
            return false;
        }
        case Value::Kind::Object:
        {
            const Result<Object*> object = value.asObject();
            if (!object)
            {
                return false;
            }
            for (const Object::Field& field : (*object)->fields())
            {
                if (hasNonFinite(field.value, depth + 1))
                {
                    return true;
                }
            }
            return false;
        }
        case Value::Kind::TypedArray:
        {
            const Result<const TypedArray*> array = value.asTypedArray();
            if (!array)
            {
                return false;
            }
            if ((*array)->elementType() == ElementType::Float32)
            {
                const Result<std::span<const Float32>> values = (*array)->float32Values();
                if (values)
                {
                    for (const Float32 number : *values)
                    {
                        if (!std::isfinite(number))
                        {
                            return true;
                        }
                    }
                }
            }
            else if ((*array)->elementType() == ElementType::Float64)
            {
                const Result<std::span<const Float64>> values = (*array)->float64Values();
                if (values)
                {
                    for (const Float64 number : *values)
                    {
                        if (!std::isfinite(number))
                        {
                            return true;
                        }
                    }
                }
            }
            return false;
        }
        case Value::Kind::Struct:
        {
            const Result<const StructValue*> record = value.asStruct();
            if (!record || (*record)->type() == nullptr)
            {
                return false;
            }
            return recordHasNonFinite((*record)->type()->layout(), (*record)->data());
        }
        case Value::Kind::Block:
        {
            const Result<const Block*> block = value.asBlock();
            if (!block || (*block)->type() == nullptr)
            {
                return false;
            }
            const StructLayout& layout = (*block)->type()->layout();
            for (Size index = 0; index < (*block)->count(); ++index)
            {
                if (recordHasNonFinite(layout, (*block)->record(index)))
                {
                    return true;
                }
            }
            return false;
        }
        case Value::Kind::Extension:
        {
            const Result<const Extension*> extension = value.asExtension();
            if (!extension || (*extension)->type() == nullptr ||
                !(*extension)->type()->payloadIsValue())
            {
                return false;
            }
            const Result<Value> payload = (*extension)->payloadAsValue();
            return payload.has_value() && hasNonFinite(*payload, depth + 1);
        }
        case Value::Kind::Null:
        case Value::Kind::Bool:
        case Value::Kind::Integer:
        case Value::Kind::String:
        case Value::Kind::Binary:
        case Value::Kind::Guid:
        case Value::Kind::Timestamp:
            return false;
    }
    return false;
}

// ---------------------------------------------------------------------------- value vectors

void runValueVectors(SelfTestRun& run, const TypeRegistry& registry)
{
    const TypeRegistry* const registryPointer = &registry;
    const WriterOptions plain{};
    const WriterOptions interning{true};

    for (const selftest::ValueVector& vector : selftest::values())
    {
        const std::optional<ByteVector> decoded = detail::decodeHex(vector.hex);
        if (!decoded)
        {
            run.recordFailure(String{vector.name} + ": bad hex");
            continue;
        }
        const Bytes bytes = asBytes(*decoded);

        // The canonical text is the shared oracle: both passes must read the value back to the
        // exact text of the vector. A failure skips the DOM and transcode passes, like C#.
        bool readOk = true;
        for (int pass = 0; pass < 2; ++pass)
        {
            const bool passed = run.check(vector.name, [&]() -> String {
                const TypeRegistry* const types = pass == 1 ? registryPointer : nullptr;
                const Result<String> text = canonicalDump(bytes, ReadLimits{}, types);
                if (!text)
                {
                    return "read failed: " + text.error().to_string();
                }
                if (StringView{*text} != vector.canonical)
                {
                    return String{pass == 1 ? "read (registry) " : "read "} + *text +
                           ", expected " + String{vector.canonical};
                }
                return {};
            });
            readOk = passed && readOk;
        }
        if (!readOk)
        {
            continue;
        }

        const WriterOptions& options = vector.intern ? interning : plain;

        // DOM: bytes -> tree -> bytes, and tree -> JSON -> tree, without and with the registry.
        for (int pass = 0; pass < 2; ++pass)
        {
            run.check(vector.name, [&]() -> String {
                const TypeRegistry* const types = pass == 1 ? registryPointer : nullptr;
                const Result<Value> tree = decodeValue(bytes, ReadLimits{}, types);
                if (!tree)
                {
                    return "DOM failed: " + tree.error().to_string();
                }
                if (!sameBytes(asBytes(encodeValue(*tree, options)), bytes))
                {
                    return "DOM write differs";
                }
                if (hasNonFinite(*tree))
                {
                    // NaN and infinities have no JSON form (spec/FORMAT.md section 13); the C#
                    // reference catches the serializer's InvalidOperationException and skips.
                    return {};
                }
                const JsonOptions jsonOptions =
                    pass == 1 ? JsonOptions{}.withTypes(registryPointer) : JsonOptions{};
                const String json = serializeJson(*tree, jsonOptions);
                const Result<Value> parsed = parseJson(StringView{json}, ReadLimits{}, jsonOptions);
                if (!parsed)
                {
                    return "JSON parse failed: " + parsed.error().to_string();
                }
                if (!parsed->equals(*tree))
                {
                    return "JSON round trip differs: " + json;
                }
                return {};
            });
        }

        // Reader -> writer, with known and with unknown counts.
        for (int pass = 0; pass < 2; ++pass)
        {
            run.check(vector.name, [&]() -> String {
                Writer writer{options};
                Reader reader{bytes};
                if (const Status status = transcode(reader, writer, pass == 1); !status)
                {
                    return "write failed: " + status.error().to_string();
                }
                if (const Status status = reader.finish(); !status)
                {
                    return "write failed: " + status.error().to_string();
                }
                if (!sameBytes(writer.writtenBytes(), bytes))
                {
                    return String{pass == 1 ? "write (unknown counts) " : "write "} +
                           detail::encodeHex(writer.writtenBytes()) + ", expected " +
                           String{vector.hex};
                }
                return {};
            });
        }
    }
}

// ---------------------------------------------------------------------------- invalid values

void runInvalidVectors(SelfTestRun& run, const TypeRegistry& registry)
{
    for (const selftest::InvalidVector& vector : selftest::invalid())
    {
        run.check(vector.name, [&]() -> String {
            ReadLimits limits{};
            // 0 and -1 are the generator's "use the preset" sentinels.
            if (vector.maxDepth > 0)
            {
                limits = limits.withMaxDepth(static_cast<Size>(vector.maxDepth));
            }
            if (vector.maxStringBytes >= 0)
            {
                limits = limits.withMaxStringBytes(static_cast<Size>(vector.maxStringBytes));
            }
            if (vector.maxContainerCount >= 0)
            {
                limits = limits.withMaxContainerCount(
                    static_cast<Size>(vector.maxContainerCount));
            }

            const std::optional<ByteVector> decoded = detail::decodeHex(vector.hex);
            if (!decoded)
            {
                return "bad hex";
            }
            Reader reader{asBytes(*decoded), limits, 0,
                          vector.registry ? &registry : nullptr};
            if (const Status status = reader.skipValue(); !status)
            {
                return expectError(status.error(), vector.error, vector.limit);
            }
            if (const Status status = reader.finish(); !status)
            {
                return expectError(status.error(), vector.error, vector.limit);
            }
            return "accepted, expected " + String{codeName(vector.error)};
        });
    }
}

// ---------------------------------------------------------------------------- typed values

// The three vector layouts as packed C++ records (spec/vectors/README.md).
#pragma pack(push, 1)
struct Point final {
    Float32 x;
    Float32 y;
    Float32 z;
};

struct Record final {
    UInt8 flags;
    Int8 kind;
    UInt16 level;
    Int32 score;
    UInt32 timeMs;
};

struct All final {
    Int8 a;
    UInt8 b;
    Int16 c;
    UInt16 d;
    Int32 e;
    UInt32 f;
    Int64 g;
    UInt64 h;
    Float32 i;
    Float64 j;
    bool k;
};
#pragma pack(pop)

static_assert(sizeof(Point) == 12, "Point must be the 12-byte pt3 record");
static_assert(sizeof(Record) == 12, "Record must be the 12-byte rec record");
static_assert(sizeof(All) == 43, "All must be the 43-byte allf record");

// A converter-backed extension: one object with a name and a level, like the C# SelfTestTag.
struct SelfTestTag final {
    String name{};
    Int32 level = 0;
};

class SelfTestTagConverter final : public Converter<SelfTestTag> {
public:
    SelfTestTagConverter() = default;
    SelfTestTagConverter(const SelfTestTagConverter&) = delete;
    SelfTestTagConverter& operator=(const SelfTestTagConverter&) = delete;
    SelfTestTagConverter(SelfTestTagConverter&&) noexcept = delete;
    SelfTestTagConverter& operator=(SelfTestTagConverter&&) noexcept = delete;
    ~SelfTestTagConverter() override = default;

    void write(Writer& writer, const SelfTestTag& value) const override
    {
        writer.beginObject(2);
        writer.key("name");
        writer.writeString(value.name);
        writer.key("level");
        writer.writeInt64(value.level);
        writer.endObject();
    }

    [[nodiscard]] Result<SelfTestTag> read(Reader& reader) const override
    {
        const Result<Size> count = reader.beginObject();
        if (!count)
        {
            return std::unexpected(count.error());
        }

        SelfTestTag tag;
        for (Size index = 0; index < *count; ++index)
        {
            const Result<StringView> key = reader.readKey();
            if (!key)
            {
                return std::unexpected(key.error());
            }
            if (*key == "name")
            {
                const Result<StringView> name = reader.readStringView();
                if (!name)
                {
                    return std::unexpected(name.error());
                }
                tag.name = String{*name};
            }
            else if (*key == "level")
            {
                const Result<Int64> level = reader.readInt64();
                if (!level)
                {
                    return std::unexpected(level.error());
                }
                tag.level = static_cast<Int32>(*level);
            }
            else if (const Status status = reader.skipValue(); !status)
            {
                return std::unexpected(status.error());
            }
        }

        if (const Status status = reader.endObject(); !status)
        {
            return std::unexpected(status.error());
        }
        return tag;
    }
};

// Registers the packed structs and the converter extension into a fresh registry and seals it.
// True when `typed` is usable. The C# RunTypedStructs does the same in one try block.
[[nodiscard]] bool buildTypedRegistry(const TypeRegistry& layouts, const SelfTestTagConverter& tag,
                                      TypeRegistry& typed)
{
    const RegisteredType* const pointType = layouts.findStruct(1);
    const RegisteredType* const recordType = layouts.findStruct(2);
    const RegisteredType* const allType = layouts.findStruct(3);
    if (pointType == nullptr || recordType == nullptr || allType == nullptr)
    {
        return false;
    }
    if (!TypeRegistry::isStructCompatible<Point>(pointType->layout()) ||
        !TypeRegistry::isStructCompatible<Record>(recordType->layout()) ||
        !TypeRegistry::isStructCompatible<All>(allType->layout()))
    {
        return false;
    }

    typed.registerStruct<Point>(1, "pt3", pointType->layout());
    typed.registerStruct<Record>(2, "rec", recordType->layout());
    typed.registerStruct<All>(3, "allf", allType->layout());
    typed.registerExtension(41, "self_tag", tag);
    typed.seal();
    return true;
}

void runTypedValues(SelfTestRun& run, const TypeRegistry& layouts)
{
    SelfTestTagConverter converter;
    TypeRegistry typed;
    bool ready = false;
    run.check("typed registry", [&]() -> String {
        if (!buildTypedRegistry(layouts, converter, typed))
        {
            return "the packed structs do not match the vector layouts";
        }
        ready = true;
        return {};
    });
    if (!ready)
    {
        return;
    }

    const WriterOptions options = WriterOptions{}.withTypes(&typed);
    const RegisteredType& pointType = typed.getStruct<Point>();
    const RegisteredType& recordType = typed.getStruct<Record>();
    const RegisteredType& allType = typed.getStruct<All>();

    run.check("struct_pt3 as C++", [&]() -> String {
        const std::optional<ByteVector> decoded = vectorBytes("struct_pt3");
        if (!decoded)
        {
            return "no vector struct_pt3";
        }
        const Bytes bytes = asBytes(*decoded);

        Reader reader{bytes, ReadLimits{}, 0, &typed};
        const Result<Point> point = reader.readStruct<Point>();
        if (!point)
        {
            return "read failed: " + point.error().to_string();
        }
        if (const Status status = reader.finish(); !status)
        {
            return "read failed: " + status.error().to_string();
        }
        if (point->x != 1.5F || point->y != -2.0F || point->z != 0.25F)
        {
            return "read " + std::to_string(point->x) + "," + std::to_string(point->y) + "," +
                   std::to_string(point->z);
        }

        Writer writer{options};
        writer.writeStruct(pointType, *point);
        if (!sameBytes(writer.writtenBytes(), bytes))
        {
            return "wrote " + detail::encodeHex(writer.writtenBytes());
        }
        return {};
    });

    run.check("struct_allf as C++", [&]() -> String {
        const std::optional<ByteVector> decoded = vectorBytes("struct_allf");
        if (!decoded)
        {
            return "no vector struct_allf";
        }
        const Bytes bytes = asBytes(*decoded);

        const Result<Value> tree = decodeValue(bytes, ReadLimits{}, &typed);
        if (!tree)
        {
            return "DOM failed: " + tree.error().to_string();
        }
        const Result<All> value = tree->asStruct<All>(typed);
        if (!value)
        {
            return "struct failed: " + value.error().to_string();
        }
        if (value->a != -1 || value->b != 255 || value->c != -2 || value->d != 65535 ||
            value->e != -3 || value->f != std::numeric_limits<UInt32>::max() || value->g != -4 ||
            value->h != std::numeric_limits<UInt64>::max() || value->i != 1.5F ||
            value->j != -2.5 || !value->k)
        {
            return "fields differ";
        }

        Writer writer{options};
        writer.writeStruct(allType, *value);
        if (!sameBytes(writer.writtenBytes(), bytes))
        {
            return "wrote " + detail::encodeHex(writer.writtenBytes());
        }
        return {};
    });

    run.check("block_rec as C++", [&]() -> String {
        const std::optional<ByteVector> decoded = vectorBytes("block_rec");
        if (!decoded)
        {
            return "no vector block_rec";
        }
        const Bytes bytes = asBytes(*decoded);

        Reader reader{bytes, ReadLimits{}, 0, &typed};
        const Result<std::vector<Record>> records = reader.readBlock<Record>();
        if (!records)
        {
            return "read failed: " + records.error().to_string();
        }
        if (const Status status = reader.finish(); !status)
        {
            return "read failed: " + status.error().to_string();
        }
        if (records->size() != 2 || (*records)[0].flags != 5 || (*records)[0].kind != -1 ||
            (*records)[0].level != 156 || (*records)[0].score != 2500000 ||
            (*records)[0].timeMs != 61234 || (*records)[1].level != 1)
        {
            return "records differ";
        }

        Writer writer{options};
        writer.writeBlock(recordType, std::span<const Record>{*records});
        if (!sameBytes(writer.writtenBytes(), bytes))
        {
            return "wrote " + detail::encodeHex(writer.writtenBytes());
        }
        return {};
    });

    run.check("typed arrays through spans", [&]() -> String {
        const std::optional<ByteVector> intBytes = vectorBytes("tarr_int");
        const std::optional<ByteVector> floatBytes = vectorBytes("tarr_f32");
        if (!intBytes || !floatBytes)
        {
            return "no typed-array vector";
        }

        Reader intReader{asBytes(*intBytes)};
        const Result<std::vector<Int64>> ints = intReader.readInt64Array();
        if (!ints)
        {
            return "int array failed: " + ints.error().to_string();
        }
        if (const Status status = intReader.finish(); !status)
        {
            return "int array failed: " + status.error().to_string();
        }

        Reader floatReader{asBytes(*floatBytes)};
        const Result<std::vector<Float32>> singles = floatReader.readSingleArray();
        if (!singles)
        {
            return "float32 array failed: " + singles.error().to_string();
        }
        if (const Status status = floatReader.finish(); !status)
        {
            return "float32 array failed: " + status.error().to_string();
        }

        Writer writer{};
        writer.writeArray(std::span<const Int64>{*ints});
        if (!sameBytes(writer.writtenBytes(), asBytes(*intBytes)))
        {
            return "int array wrote " + detail::encodeHex(writer.writtenBytes());
        }
        writer.reset();
        writer.writeArray(std::span<const Float32>{*singles});
        if (!sameBytes(writer.writtenBytes(), asBytes(*floatBytes)))
        {
            return "float32 array wrote " + detail::encodeHex(writer.writtenBytes());
        }
        return {};
    });

    run.check("extension with a converter", [&]() -> String {
        Writer writer{options};
        writer.beginArray(2);
        writer.writeExtension(SelfTestTag{"self-test", 156});
        writer.writeStruct(Point{1.0F, 2.0F, 3.0F});
        writer.endArray();
        const ByteVector bytes = writer.takeBytes();

        Reader reader{asBytes(bytes), ReadLimits{}, 0, &typed};
        if (const Result<Size> count = reader.beginArray(); !count)
        {
            return "read failed: " + count.error().to_string();
        }
        const Result<SelfTestTag> tag = reader.readExtension<SelfTestTag>();
        if (!tag)
        {
            return "read failed: " + tag.error().to_string();
        }
        if (const Status status = reader.skipValue(); !status)
        {
            return "read failed: " + status.error().to_string();
        }
        if (const Status status = reader.endArray(); !status)
        {
            return "read failed: " + status.error().to_string();
        }
        if (const Status status = reader.finish(); !status)
        {
            return "read failed: " + status.error().to_string();
        }
        if (tag->name != "self-test" || tag->level != 156)
        {
            return "read " + tag->name + "/" + std::to_string(tag->level);
        }

        const JsonOptions jsonOptions = JsonOptions{}.withTypes(&typed);
        const Result<Value> tree = decodeValue(asBytes(bytes), ReadLimits{}, &typed);
        if (!tree)
        {
            return "DOM failed: " + tree.error().to_string();
        }
        const String json = serializeJson(*tree, jsonOptions);
        const Result<Value> parsed = parseJson(StringView{json}, ReadLimits{}, jsonOptions);
        if (!parsed)
        {
            return "JSON parse failed: " + parsed.error().to_string();
        }
        if (!parsed->equals(*tree))
        {
            return "JSON round trip differs: " + json;
        }

        const Result<Array*> array = tree->asArray();
        if (!array || (*array)->size() == 0)
        {
            return "the DOM is not the array written";
        }
        const Result<const Extension*> extension = (*array)->at(0).asExtension();
        if (!extension)
        {
            return "DOM extension differs";
        }
        const Result<SelfTestTag> decodedTag = (*extension)->as<SelfTestTag>(typed);
        if (!decodedTag || decodedTag->level != 156)
        {
            return "DOM extension differs";
        }
        return {};
    });
}

// ---------------------------------------------------------------------------- containers

// The C# SelfTest.Summary shape:
//   <kind 4 bytes lowercase hex>|<content version>|<flags>|<canonical body>
// or, for sections, `name:version=<canonical body>` joined by ';'.
[[nodiscard]] Result<String> containerSummary(const Document& document)
{
    String text;
    const UInt32 kind = document.header().kind().value();
    for (int index = 0; index < 4; ++index)
    {
        detail::appendHexByte(text, static_cast<Byte>(kind >> (8 * index)));
    }
    text.push_back('|');
    text += std::to_string(document.header().contentVersion());
    text.push_back('|');
    text += std::to_string(static_cast<UInt8>(document.header().flags()));
    text.push_back('|');

    if (!document.hasSections())
    {
        const Result<String> body = canonicalDump(document.body(), document.limits());
        if (!body)
        {
            return std::unexpected(body.error());
        }
        text += *body;
        return text;
    }

    bool first = true;
    for (const SectionInfo& section : document.sections())
    {
        if (!first)
        {
            text.push_back(';');
        }
        first = false;
        const Result<String> body =
            canonicalDump(document.sectionValue(section.name), document.limits());
        if (!body)
        {
            return std::unexpected(body.error());
        }
        text += section.name;
        text.push_back(':');
        text += std::to_string(section.version);
        text.push_back('=');
        text += *body;
    }
    return text;
}

// The key a vector names, or nullptr. `key` is left holding zero bytes on the no-key path, which
// is a well-formed key but is never handed to the decoder.
[[nodiscard]] bool decodeKey(StringView hex, IntegrityKey& key,
                             const IntegrityKey*& keyPointer)
{
    keyPointer = nullptr;
    if (hex.empty())
    {
        return true;
    }
    const std::optional<ByteVector> bytes = detail::decodeHex(hex);
    if (!bytes || bytes->size() != IntegrityKey::Size)
    {
        return false;
    }
    key = IntegrityKey::fromBytes(asBytes(*bytes));
    keyPointer = &key;
    return true;
}

void runContainers(SelfTestRun& run)
{
    for (const selftest::ContainerVector& vector : selftest::containers())
    {
        run.check(vector.name, [&]() -> String {
            const std::optional<ByteVector> file = detail::decodeHex(vector.hex);
            if (!file)
            {
                return "bad hex";
            }
            IntegrityKey key;
            const IntegrityKey* keyPointer = nullptr;
            if (!decodeKey(vector.keyHex, key, keyPointer))
            {
                return "bad key hex";
            }

            const Result<Document> document =
                decodeContainer(asBytes(*file), ReadLimits{}, keyPointer);
            if (!document)
            {
                return "container failed: " + document.error().to_string();
            }
            const Result<String> summary = containerSummary(*document);
            if (!summary)
            {
                return "container body failed: " + summary.error().to_string();
            }
            if (StringView{*summary} != vector.summary)
            {
                return "container read as " + *summary + ", expected " + String{vector.summary};
            }
            return {};
        });
    }

    for (const selftest::InvalidContainerVector& vector : selftest::invalidContainers())
    {
        run.check(vector.name, [&]() -> String {
            const std::optional<ByteVector> file = detail::decodeHex(vector.hex);
            if (!file)
            {
                return "bad hex";
            }
            IntegrityKey key;
            const IntegrityKey* keyPointer = nullptr;
            if (!decodeKey(vector.keyHex, key, keyPointer))
            {
                return "bad key hex";
            }

            FourCC expectedKind;
            const FourCC* expectedPointer = nullptr;
            if (!vector.expectKind.empty())
            {
                if (vector.expectKind.size() != FourCC::ByteCount)
                {
                    return "bad expect kind";
                }
                expectedKind = FourCC::fromString(vector.expectKind);
                expectedPointer = &expectedKind;
            }

            const ReadLimits limits =
                vector.preset == "Save" ? ReadLimits::Save : ReadLimits{};
            const Result<Document> document =
                decodeContainer(asBytes(*file), limits, keyPointer, expectedPointer);
            if (document)
            {
                return "container accepted, expected " + String{codeName(vector.error)};
            }
            return expectError(document.error(), vector.error, vector.limit);
        });
    }

    // Encoder: Deflate and HMAC made by this build, read back by this build.
    run.check("container round trip", [&]() -> String {
        const Result<Value> treeValue = [] {
            Value array = Value::array();
            const Result<Array*> items = array.asArray();
            if (!items)
            {
                return Result<Value>{std::unexpected(items.error())};
            }
            for (Int32 index = 0; index < 600; ++index)
            {
                (*items)->add(Value::string("self-test " + std::to_string(index % 7)));
            }
            return Result<Value>{std::move(array)};
        }();
        if (!treeValue)
        {
            return "tree failed: " + treeValue.error().to_string();
        }

        const ByteVector treeBytes = encodeValue(*treeValue);
        const ByteVector numberBytes = encodeValue(Value::int64(-12345));

        std::array<Byte, IntegrityKey::Size> keyBytes{};
        for (Size index = 0; index < keyBytes.size(); ++index)
        {
            keyBytes[index] = static_cast<Byte>(index);
        }
        const IntegrityKey key = IntegrityKey::fromBytes(Bytes{keyBytes});

        const Section sections[]{
            Section{"tree", 1, asBytes(treeBytes)},
            Section{"number", 2, asBytes(numberBytes)},
        };
        EncodeOptions options;
        options.kind = FourCC::fromString("SELF");
        options.contentVersion = 3;
        options.compression = Compression::Deflate;
        options.key = &key;
        const ByteVector file =
            encodeSections(std::span<const Section>{sections}, options);

        const FourCC expectedKind = FourCC::fromString("SELF");
        const Result<Document> document =
            decodeContainer(asBytes(file), ReadLimits{}, &key, &expectedKind);
        if (!document)
        {
            return "decode failed: " + document.error().to_string();
        }
        if (!document->header().isCompressed())
        {
            return "the body is not compressed";
        }
        const Result<Value> tree = document->readSection("tree");
        if (!tree)
        {
            return "tree section failed: " + tree.error().to_string();
        }
        if (!tree->equals(*treeValue))
        {
            return "the tree section differs";
        }
        const Result<Value> number = document->readSection("number");
        if (!number)
        {
            return "number section failed: " + number.error().to_string();
        }
        const Result<Int64> value = number->asInt64();
        if (!value || *value != -12345)
        {
            return "the number section differs";
        }
        return {};
    });
}

// ---------------------------------------------------------------------------- game types

// A distinct valid value per field, like the C# BJStructType.PatternRecord.
[[nodiscard]] FieldValue patternValue(FieldType type, Size index)
{
    switch (type)
    {
        case FieldType::Int8:
            return FieldValue::int64(-5 - static_cast<Int64>(index % 100));
        case FieldType::UInt8:
            return FieldValue::uint64(250 - static_cast<UInt64>(index % 100));
        case FieldType::Int16:
            return FieldValue::int64(-12345 - static_cast<Int64>(index));
        case FieldType::UInt16:
            return FieldValue::uint64(54321 + static_cast<UInt64>(index));
        case FieldType::Int32:
            return FieldValue::int64(-123456789 - static_cast<Int64>(index));
        case FieldType::UInt32:
            return FieldValue::uint64(3000000000ULL + static_cast<UInt64>(index));
        case FieldType::Int64:
            return FieldValue::int64(-1234567890123LL - static_cast<Int64>(index));
        case FieldType::UInt64:
            return FieldValue::uint64(std::numeric_limits<UInt64>::max() -
                                      static_cast<UInt64>(index));
        case FieldType::Float32:
            return FieldValue::float32(1.25F + static_cast<Float32>(index));
        case FieldType::Float64:
            return FieldValue::float64(-2.5 - static_cast<Float64>(index));
        case FieldType::Bool8:
            return FieldValue::boolean((index & 1) == 0);
    }
    return FieldValue{};
}

[[nodiscard]] bool fieldValueEquals(const FieldValue& left, const FieldValue& right) noexcept
{
    if (left.kind() != right.kind())
    {
        return false;
    }
    switch (left.kind())
    {
        case FieldValue::Kind::Bool:
            return left.asBool() == right.asBool();
        case FieldValue::Kind::Int64:
        {
            Int64 leftValue = 0;
            Int64 rightValue = 0;
            return left.tryGetInt64(leftValue) && right.tryGetInt64(rightValue) &&
                   leftValue == rightValue;
        }
        case FieldValue::Kind::UInt64:
        {
            UInt64 leftValue = 0;
            UInt64 rightValue = 0;
            return left.tryGetUInt64(leftValue) && right.tryGetUInt64(rightValue) &&
                   leftValue == rightValue;
        }
        case FieldValue::Kind::Float32:
        {
            UInt32 leftValue = 0;
            UInt32 rightValue = 0;
            return left.tryGetFloat32Bits(leftValue) && right.tryGetFloat32Bits(rightValue) &&
                   leftValue == rightValue;
        }
        case FieldValue::Kind::Float64:
        {
            UInt64 leftValue = 0;
            UInt64 rightValue = 0;
            return left.tryGetFloat64Bits(leftValue) && right.tryGetFloat64Bits(rightValue) &&
                   leftValue == rightValue;
        }
    }
    return false;
}

// Every field of one struct through its layout: write the pattern, read it back and compare.
[[nodiscard]] String selfCheckStruct(const RegisteredType& type)
{
    const StructLayout& layout = type.layout();
    ByteVector record(layout.size(), Byte{0});
    const MutableBytes writable{record.data(), record.size()};

    for (Size index = 0; index < layout.fieldCount(); ++index)
    {
        const Field& field = layout.field(index);
        const FieldValue value = patternValue(field.type, index);
        if (const Status status = layout.setField(writable, index, value); !status)
        {
            return "field " + field.name + " rejects the pattern: " + status.error().to_string();
        }
        const Bytes stored{record.data(), record.size()};
        if (!fieldValueEquals(value, layout.getField(stored, index)))
        {
            return "field " + field.name + " reads back a different value";
        }
    }
    return {};
}

void runGameTypes(SelfTestRun& run, const TypeRegistry& gameTypes)
{
    for (Size index = 0; index < gameTypes.size(); ++index)
    {
        const RegisteredType& type = gameTypes.at(index);
        if (type.kind() != RegisteredKind::Struct)
        {
            continue;
        }
        run.check("game type " + type.toString(),
                  [&]() -> String { return selfCheckStruct(type); });
    }
}

} // namespace

// ---------------------------------------------------------------------------- report

SelfTestReport::SelfTestReport(Size checks, std::vector<String> failures)
    : _checks{checks}, _failures{std::move(failures)}
{
}

String SelfTestReport::summary() const
{
    const Int64 passed = static_cast<Int64>(_checks) - static_cast<Int64>(_failures.size());
    String text = "BinJson2 " + String{LibraryVersion} + " self-test: " +
                  std::to_string(passed) + "/" + std::to_string(_checks) + " checks passed";

    const Size shown = _failures.size() < 10 ? _failures.size() : 10;
    for (Size index = 0; index < shown; ++index)
    {
        text += "\n  FAIL " + _failures[index];
    }
    if (_failures.size() > shown)
    {
        text += "\n  \xE2\x80\xA6 and " + std::to_string(_failures.size() - shown) + " more";
    }
    return text;
}

// ---------------------------------------------------------------------------- self-test

SelfTestReport runSelfTest(const TypeRegistry* gameTypes)
{
    SelfTestRun run;

    run.check("platform", []() -> String {
        if (std::endian::native != std::endian::little)
        {
            return "BinJson2 requires a little-endian platform";
        }
        if (sizeof(Float32) != 4 || !std::numeric_limits<Float32>::is_iec559)
        {
            return "float32 is not a 4-byte IEEE value";
        }
        if (sizeof(Float64) != 8 || !std::numeric_limits<Float64>::is_iec559)
        {
            return "float64 is not an 8-byte IEEE value";
        }
        return {};
    });

    // The vector registry (spec/vectors/README.md): three structs without a C++ type and the
    // raw "blob" extension, sealed like the C# BJSelfTestVectors.Registry().
    std::optional<TypeRegistry> registry;
    registry.emplace();
    try
    {
        selftest::registerTypes(*registry);
        registry->seal();
    }
    catch (const std::exception& error)
    {
        run.recordFailure("vector registry: " + String{error.what()});
        return SelfTestReport{run.checks(), run.takeFailures()};
    }
    catch (...)
    {
        run.recordFailure("vector registry: unknown exception");
        return SelfTestReport{run.checks(), run.takeFailures()};
    }
    const TypeRegistry& vectorRegistry = *registry;

    runValueVectors(run, vectorRegistry);
    runInvalidVectors(run, vectorRegistry);
    runTypedValues(run, vectorRegistry);
    runContainers(run);
    if (gameTypes != nullptr)
    {
        runGameTypes(run, *gameTypes);
    }

    return SelfTestReport{run.checks(), run.takeFailures()};
}

} // namespace binjson2

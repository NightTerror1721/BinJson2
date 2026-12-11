#include "typed_value.hpp"

#include <internal/hex.hpp>

#include <bit>
#include <charconv>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace test_support {

namespace {

using binjson2::ByteVector;

[[nodiscard]] std::uint32_t load32(const std::vector<std::uint8_t>& data) noexcept
{
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
}

[[nodiscard]] std::uint64_t load64(const std::vector<std::uint8_t>& data) noexcept
{
    return static_cast<std::uint64_t>(data[0]) |
           (static_cast<std::uint64_t>(data[1]) << 8) |
           (static_cast<std::uint64_t>(data[2]) << 16) |
           (static_cast<std::uint64_t>(data[3]) << 24) |
           (static_cast<std::uint64_t>(data[4]) << 32) |
           (static_cast<std::uint64_t>(data[5]) << 40) |
           (static_cast<std::uint64_t>(data[6]) << 48) |
           (static_cast<std::uint64_t>(data[7]) << 56);
}

} // namespace

TypedValueError::TypedValueError(std::string caseName, std::string tag, std::string detail)
    : std::runtime_error{caseName + ": tag \"" + tag + "\": " + detail},
      _caseName{std::move(caseName)}, _tag{std::move(tag)}
{
}

std::size_t fieldSize(std::string_view type)
{
    if (type == "int8" || type == "uint8" || type == "bool8")
    {
        return 1;
    }
    if (type == "int16" || type == "uint16")
    {
        return 2;
    }
    if (type == "int32" || type == "uint32" || type == "float32")
    {
        return 4;
    }
    if (type == "int64" || type == "uint64" || type == "float64")
    {
        return 8;
    }
    throw std::runtime_error{"unknown registry field type \"" + std::string{type} + "\""};
}

namespace {

constexpr std::uint64_t Int64Magnitude = std::uint64_t{1} << 63;

struct ParsedInteger final {
    bool negative = false;
    std::uint64_t magnitude = 0;
};

[[nodiscard]] bool fitsSigned(ParsedInteger value, std::int64_t minimum,
                              std::int64_t maximum) noexcept
{
    if (!value.negative)
    {
        return value.magnitude <= static_cast<std::uint64_t>(maximum);
    }
    if (value.magnitude > Int64Magnitude)
    {
        return false;
    }
    if (value.magnitude == Int64Magnitude)
    {
        return minimum == std::numeric_limits<std::int64_t>::min();
    }
    return -static_cast<std::int64_t>(value.magnitude) >= minimum;
}

[[nodiscard]] bool fitsUnsigned(ParsedInteger value, std::uint64_t maximum) noexcept
{
    return !value.negative && value.magnitude <= maximum;
}

class NotationParser final {
public:
    NotationParser(const VectorSet& set, std::string caseName)
        : _set{set}, _caseName{std::move(caseName)}
    {
    }

    NotationParser(const NotationParser&) = delete;
    NotationParser& operator=(const NotationParser&) = delete;
    NotationParser(NotationParser&&) = delete;
    NotationParser& operator=(NotationParser&&) = delete;
    ~NotationParser() = default;

    [[nodiscard]] TypedValue parse(const JsonValue& node) const { return parseNode(node); }

private:
    [[noreturn]] void fail(std::string_view tag, std::string_view detail) const
    {
        throw TypedValueError{_caseName, std::string{tag}, std::string{detail}};
    }

    void requireSize(const std::vector<JsonValue>& items, std::size_t expected,
                     std::string_view tag) const
    {
        if (items.size() != expected)
        {
            fail(tag, "expected " + std::to_string(expected) + " array items, found " +
                          std::to_string(items.size()));
        }
    }

    [[nodiscard]] std::string requireString(const JsonValue& node, std::string_view tag,
                                            std::string_view role) const
    {
        if (!node.isString())
        {
            fail(tag, std::string{role} + " is not a JSON string");
        }
        return std::string{node.asString()};
    }

    [[nodiscard]] ParsedInteger parseInteger(const JsonValue& node, std::string_view tag,
                                             std::string_view role) const
    {
        if (!node.isNumber() || !node.isInteger())
        {
            fail(tag, std::string{role} + " is not a JSON integer");
        }

        try
        {
            const std::int64_t signedValue = node.asInt64();
            if (signedValue < 0)
            {
                return ParsedInteger{true,
                                     static_cast<std::uint64_t>(-(signedValue + 1)) + 1};
            }
            return ParsedInteger{false, static_cast<std::uint64_t>(signedValue)};
        }
        catch (const std::out_of_range&)
        {
            try
            {
                return ParsedInteger{false, node.asUInt64()};
            }
            catch (const std::out_of_range&)
            {
                fail(tag, std::string{role} + " is outside -2^63..2^64-1");
            }
        }
    }

    [[nodiscard]] double parseDouble(const JsonValue& node, std::string_view tag,
                                     std::string_view role) const
    {
        try
        {
            return node.asDouble();
        }
        catch (const std::out_of_range&)
        {
            fail(tag, std::string{role} + " does not fit in a float64");
        }
    }

    [[nodiscard]] std::uint32_t float32FromDouble(const JsonValue& node, std::string_view tag,
                                                  std::string_view role) const
    {
        const double value = parseDouble(node, tag, role);
        constexpr double MaxFloat = static_cast<double>(std::numeric_limits<float>::max());
        // Python struct.pack('<f', x) raises only when the rounded result is infinity: the
        // overflow threshold is FLT_MAX itself plus half an ulp (2^103). Below it the cast is
        // a normal round-to-nearest conversion; at or above it Python raises, and so do we.
        constexpr double OverflowThreshold = MaxFloat + 0x1p103;
        if (value >= OverflowThreshold || value <= -OverflowThreshold)
        {
            fail(tag, std::string{role} + " does not fit in float32");
        }
        return std::bit_cast<std::uint32_t>(static_cast<float>(value));
    }

    [[nodiscard]] std::uint32_t parseFloat32Bits(const JsonValue& node, std::string_view tag,
                                                 std::string_view role) const
    {
        if (node.isString())
        {
            const auto bytes = binjson2::detail::decodeHex(node.asString());
            if (!bytes.has_value() || bytes->size() != 4)
            {
                fail(tag, std::string{role} + " must be 4 bytes of little-endian hex");
            }
            return load32(*bytes);
        }
        if (!node.isNumber())
        {
            fail(tag, std::string{role} + " must be a JSON number or 4 bytes of hex");
        }
        return float32FromDouble(node, tag, role);
    }

    [[nodiscard]] std::uint64_t parseFloat64Bits(const JsonValue& node, std::string_view tag,
                                                 std::string_view role) const
    {
        if (node.isString())
        {
            const auto bytes = binjson2::detail::decodeHex(node.asString());
            if (!bytes.has_value() || bytes->size() != 8)
            {
                fail(tag, std::string{role} + " must be 8 bytes of little-endian hex");
            }
            return load64(*bytes);
        }
        if (!node.isNumber())
        {
            fail(tag, std::string{role} + " must be a JSON number or 8 bytes of hex");
        }
        return std::bit_cast<std::uint64_t>(parseDouble(node, tag, role));
    }

    [[nodiscard]] ByteVector parseHexPayload(const JsonValue& node, std::string_view tag,
                                             std::string_view role) const
    {
        if (!node.isString())
        {
            fail(tag, std::string{role} + " is not a hex string");
        }
        const auto bytes = binjson2::detail::decodeHex(node.asString());
        if (!bytes.has_value())
        {
            fail(tag, std::string{role} + " is not even-length hex");
        }
        return *bytes;
    }

    [[nodiscard]] std::vector<std::uint8_t> decodeGuidGroup(std::string_view text,
                                                            std::string_view tag) const
    {
        const auto bytes = binjson2::detail::decodeHex(text);
        if (!bytes.has_value())
        {
            fail(tag, "the guid contains a non-hex character");
        }
        return *bytes;
    }

    // .NET Guid.TryWriteBytes order: the first three groups are little-endian, the last two
    // are big-endian (spec/FORMAT.md, section 8).
    [[nodiscard]] ByteVector parseGuidBytes(const JsonValue& node, std::string_view tag) const
    {
        if (!node.isString())
        {
            fail(tag, "the guid is not a JSON string");
        }
        const std::string_view text = node.asString();
        if (text.size() != 36 || text[8] != '-' || text[13] != '-' || text[18] != '-' ||
            text[23] != '-')
        {
            fail(tag, "the guid is not the canonical 8-4-4-4-12 form");
        }

        const std::vector<std::uint8_t> first = decodeGuidGroup(text.substr(0, 8), tag);
        const std::vector<std::uint8_t> second = decodeGuidGroup(text.substr(9, 4), tag);
        const std::vector<std::uint8_t> third = decodeGuidGroup(text.substr(14, 4), tag);
        const std::vector<std::uint8_t> fourth = decodeGuidGroup(text.substr(19, 4), tag);
        const std::vector<std::uint8_t> fifth = decodeGuidGroup(text.substr(24, 12), tag);

        ByteVector bytes;
        bytes.reserve(16);
        bytes.push_back(first[3]);
        bytes.push_back(first[2]);
        bytes.push_back(first[1]);
        bytes.push_back(first[0]);
        bytes.push_back(second[1]);
        bytes.push_back(second[0]);
        bytes.push_back(third[1]);
        bytes.push_back(third[0]);
        bytes.insert(bytes.end(), fourth.begin(), fourth.end());
        bytes.insert(bytes.end(), fifth.begin(), fifth.end());
        return bytes;
    }

    [[nodiscard]] const VectorType* findRegistryType(std::uint32_t typeId) const noexcept
    {
        for (const VectorType& type : _set.registry)
        {
            if (type.id == typeId)
            {
                return &type;
            }
        }
        return nullptr;
    }

    [[nodiscard]] bool isRegisteredExtension(std::uint32_t typeId) const noexcept
    {
        for (const auto& extension : _set.extensions)
        {
            if (extension.first == typeId)
            {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] std::uint32_t parseTypeId(const JsonValue& node, std::string_view tag) const
    {
        const ParsedInteger value = parseInteger(node, tag, "the type id");
        if (value.negative || value.magnitude > std::numeric_limits<std::uint32_t>::max())
        {
            fail(tag, "the type id is outside 1..2^32-1");
        }
        if (value.magnitude == 0)
        {
            fail(tag, "type id 0 is not a registered type");
        }
        return static_cast<std::uint32_t>(value.magnitude);
    }

    [[nodiscard]] TypedValue parseFieldValue(const JsonValue& node, const VectorField& field,
                                             std::string_view tag) const
    {
        const std::string role = "field \"" + field.name + "\"";

        if (field.type == "int8")
        {
            return signedField(node, -128, 127, tag, role);
        }
        if (field.type == "uint8")
        {
            return unsignedField(node, 255, tag, role);
        }
        if (field.type == "bool8")
        {
            if (!node.isBool())
            {
                fail(tag, role + " must be a JSON bool");
            }
            return TypedValue::boolean(node.asBool());
        }
        if (field.type == "int16")
        {
            return signedField(node, -32768, 32767, tag, role);
        }
        if (field.type == "uint16")
        {
            return unsignedField(node, 65535, tag, role);
        }
        if (field.type == "int32")
        {
            return signedField(node, std::numeric_limits<std::int32_t>::min(),
                               std::numeric_limits<std::int32_t>::max(), tag, role);
        }
        if (field.type == "uint32")
        {
            return unsignedField(node, std::numeric_limits<std::uint32_t>::max(), tag, role);
        }
        if (field.type == "int64")
        {
            return signedField(node, std::numeric_limits<std::int64_t>::min(),
                               std::numeric_limits<std::int64_t>::max(), tag, role);
        }
        if (field.type == "uint64")
        {
            return unsignedField(node, std::numeric_limits<std::uint64_t>::max(), tag, role);
        }
        if (field.type == "float32")
        {
            // A JSON number is rounded to float32 exactly like Python struct.pack; the
            // little-endian hex form keeps non-finite bits that JSON numbers cannot express.
            return TypedValue::float32(parseFloat32Bits(node, tag, role));
        }
        if (field.type == "float64")
        {
            return TypedValue::float64(parseFloat64Bits(node, tag, role));
        }

        fail(tag, "registry field \"" + field.name + "\" has an unknown type \"" + field.type +
                      "\"");
    }

    [[nodiscard]] TypedValue signedField(const JsonValue& node, std::int64_t minimum,
                                         std::int64_t maximum, std::string_view tag,
                                         const std::string& role) const
    {
        const ParsedInteger value = parseInteger(node, tag, role);
        if (!fitsSigned(value, minimum, maximum))
        {
            fail(tag, role + " is outside " + std::to_string(minimum) + ".." +
                          std::to_string(maximum));
        }
        return TypedValue::integer(value.negative, value.magnitude);
    }

    [[nodiscard]] TypedValue unsignedField(const JsonValue& node, std::uint64_t maximum,
                                           std::string_view tag, const std::string& role) const
    {
        const ParsedInteger value = parseInteger(node, tag, role);
        if (!fitsUnsigned(value, maximum))
        {
            fail(tag, role + " is outside 0.." + std::to_string(maximum));
        }
        return TypedValue::integer(value.negative, value.magnitude);
    }

    [[nodiscard]] TypedValue parseRecord(const JsonValue& node, const VectorType& type,
                                         std::string_view tag) const
    {
        if (!node.isObject())
        {
            fail(tag, "a record of type \"" + type.name + "\" is not a JSON object");
        }

        const auto& fields = node.fields();
        if (fields.size() != type.fields.size())
        {
            fail(tag, "a record of type \"" + type.name + "\" has " +
                          std::to_string(fields.size()) + " fields, the registry has " +
                          std::to_string(type.fields.size()));
        }

        std::vector<std::string> names;
        std::vector<TypedValue> values;
        names.reserve(fields.size());
        values.reserve(fields.size());

        for (std::size_t index = 0; index < fields.size(); ++index)
        {
            const VectorField& field = type.fields[index];
            if (fields[index].first != field.name)
            {
                fail(tag, "field \"" + fields[index].first +
                              "\" is out of registry order (expected \"" + field.name + "\")");
            }
            names.push_back(field.name);
            values.push_back(parseFieldValue(fields[index].second, field, tag));
        }

        return TypedValue::structValue(type.id, std::move(names), std::move(values));
    }

    [[nodiscard]] TypedValue parseTypedArray(const std::vector<JsonValue>& items,
                                             std::string_view tag) const
    {
        requireSize(items, 3, tag);
        const std::string elementType = requireString(items[1], tag, "the element type");
        if (elementType != "int" && elementType != "bool" && elementType != "float32" &&
            elementType != "float64" && elementType != "string" && elementType != "guid")
        {
            // Validate the type even for an empty array, or an unknown type would pass.
            fail(tag, "unknown typed-array element type \"" + elementType + "\"");
        }
        if (!items[2].isArray())
        {
            fail(tag, "the elements are not a JSON array");
        }

        std::vector<TypedValue> values;
        values.reserve(items[2].items().size());
        for (const JsonValue& element : items[2].items())
        {
            if (elementType == "int")
            {
                const ParsedInteger value = parseInteger(element, tag, "an int element");
                values.push_back(TypedValue::integer(value.negative, value.magnitude));
            }
            else if (elementType == "bool")
            {
                if (!element.isBool())
                {
                    fail(tag, "a bool element is not a JSON bool");
                }
                values.push_back(TypedValue::boolean(element.asBool()));
            }
            else if (elementType == "float32")
            {
                values.push_back(TypedValue::float32(parseFloat32Bits(element, tag,
                                                                       "a float32 element")));
            }
            else if (elementType == "float64")
            {
                values.push_back(TypedValue::float64(parseFloat64Bits(element, tag,
                                                                       "a float64 element")));
            }
            else if (elementType == "string")
            {
                if (!element.isString())
                {
                    fail(tag, "a string element is not a JSON string");
                }
                values.push_back(TypedValue::string(std::string{element.asString()}));
            }
            else if (elementType == "guid")
            {
                values.push_back(TypedValue::guid(parseGuidBytes(element, tag)));
            }
            else
            {
                fail(tag, "unknown typed-array element type \"" + elementType + "\"");
            }
        }

        return TypedValue::typedArray(elementType, std::move(values));
    }

    [[nodiscard]] TypedValue parseStruct(const std::vector<JsonValue>& items,
                                         std::string_view tag) const
    {
        requireSize(items, 3, tag);
        const std::uint32_t typeId = parseTypeId(items[1], tag);
        const VectorType* type = findRegistryType(typeId);
        if (type == nullptr)
        {
            fail(tag, "type id " + std::to_string(typeId) + " is not in the vector registry");
        }
        return parseRecord(items[2], *type, tag);
    }

    [[nodiscard]] TypedValue parseBlock(const std::vector<JsonValue>& items,
                                        std::string_view tag) const
    {
        requireSize(items, 3, tag);
        const std::uint32_t typeId = parseTypeId(items[1], tag);
        const VectorType* type = findRegistryType(typeId);
        if (type == nullptr)
        {
            fail(tag, "type id " + std::to_string(typeId) + " is not in the vector registry");
        }
        if (!items[2].isArray())
        {
            fail(tag, "the block records are not a JSON array");
        }

        std::vector<TypedValue> records;
        records.reserve(items[2].items().size());
        for (const JsonValue& record : items[2].items())
        {
            records.push_back(parseRecord(record, *type, tag));
        }
        return TypedValue::block(typeId, std::move(records));
    }

    [[nodiscard]] TypedValue parseExtension(const std::vector<JsonValue>& items,
                                            std::string_view tag) const
    {
        requireSize(items, 3, tag);
        const std::uint32_t typeId = parseTypeId(items[1], tag);
        if (!isRegisteredExtension(typeId))
        {
            fail(tag, "extension id " + std::to_string(typeId) +
                          " is not in the vector extensions");
        }
        return TypedValue::extension(typeId, parseHexPayload(items[2], tag, "the payload"));
    }

    [[nodiscard]] TypedValue parseNode(const JsonValue& node) const
    {
        if (!node.isArray() || node.items().empty())
        {
            fail("value", "expected a typed-notation array");
        }
        const std::vector<JsonValue>& items = node.items();
        if (!items[0].isString())
        {
            fail("value", "the notation tag is not a JSON string");
        }
        const std::string_view tag = items[0].asString();

        if (tag == "null")
        {
            requireSize(items, 1, tag);
            return TypedValue::null();
        }
        if (tag == "bool")
        {
            requireSize(items, 2, tag);
            if (!items[1].isBool())
            {
                fail(tag, "the value is not a JSON bool");
            }
            return TypedValue::boolean(items[1].asBool());
        }
        if (tag == "int")
        {
            requireSize(items, 2, tag);
            const ParsedInteger value = parseInteger(items[1], tag, "the integer");
            return TypedValue::integer(value.negative, value.magnitude);
        }
        if (tag == "f32")
        {
            requireSize(items, 2, tag);
            return TypedValue::float32(parseFloat32Bits(items[1], tag, "the value"));
        }
        if (tag == "f64")
        {
            requireSize(items, 2, tag);
            return TypedValue::float64(parseFloat64Bits(items[1], tag, "the value"));
        }
        if (tag == "str")
        {
            requireSize(items, 2, tag);
            return TypedValue::string(requireString(items[1], tag, "the text"));
        }
        if (tag == "bin")
        {
            requireSize(items, 2, tag);
            return TypedValue::binary(parseHexPayload(items[1], tag, "the binary payload"));
        }
        if (tag == "arr")
        {
            requireSize(items, 2, tag);
            if (!items[1].isArray())
            {
                fail(tag, "the elements are not a JSON array");
            }
            std::vector<TypedValue> values;
            values.reserve(items[1].items().size());
            for (const JsonValue& element : items[1].items())
            {
                values.push_back(parseNode(element));
            }
            return TypedValue::array(std::move(values));
        }
        if (tag == "obj")
        {
            requireSize(items, 2, tag);
            if (!items[1].isArray())
            {
                fail(tag, "the fields are not a JSON array");
            }

            std::vector<std::string> keys;
            std::vector<TypedValue> values;
            keys.reserve(items[1].items().size());
            values.reserve(items[1].items().size());
            for (const JsonValue& field : items[1].items())
            {
                if (!field.isArray() || field.items().size() != 2 || !field.items()[0].isString())
                {
                    fail(tag, "a field is not a [key, value] pair");
                }
                const std::string key{field.items()[0].asString()};
                for (const std::string& previous : keys)
                {
                    if (previous == key)
                    {
                        fail(tag, "duplicate object key \"" + key + "\"");
                    }
                }
                keys.push_back(key);
                values.push_back(parseNode(field.items()[1]));
            }
            return TypedValue::object(std::move(keys), std::move(values));
        }
        if (tag == "tarr")
        {
            return parseTypedArray(items, tag);
        }
        if (tag == "struct")
        {
            return parseStruct(items, tag);
        }
        if (tag == "block")
        {
            return parseBlock(items, tag);
        }
        if (tag == "ext")
        {
            return parseExtension(items, tag);
        }
        if (tag == "guid")
        {
            requireSize(items, 2, tag);
            return TypedValue::guid(parseGuidBytes(items[1], tag));
        }
        if (tag == "time")
        {
            requireSize(items, 2, tag);
            const ParsedInteger value = parseInteger(items[1], tag, "the timestamp");
            if (!fitsSigned(value, std::numeric_limits<std::int64_t>::min(),
                            std::numeric_limits<std::int64_t>::max()))
            {
                fail(tag, "the timestamp is outside the signed 64-bit range");
            }
            return TypedValue::timestamp(value.negative, value.magnitude);
        }

        fail(tag, "unknown notation tag");
    }

    const VectorSet& _set;
    std::string _caseName;
};

// ---------------------------------------------------------------------------- formatting

void appendJsonString(std::string& out, std::string_view text)
{
    constexpr char Digits[] = "0123456789abcdef";

    out.push_back('"');
    for (const char raw : text)
    {
        const auto character = static_cast<unsigned char>(raw);
        switch (character)
        {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (character < 0x20)
                {
                    out += "\\u00";
                    out.push_back(Digits[character >> 4]);
                    out.push_back(Digits[character & 0x0F]);
                }
                else
                {
                    out.push_back(raw);
                }
                break;
        }
    }
    out.push_back('"');
}

void appendInteger(std::string& out, bool negative, std::uint64_t magnitude)
{
    if (negative && magnitude != 0)
    {
        out.push_back('-');
    }
    out += std::to_string(magnitude);
}

void appendHexBytes(std::string& out, const std::vector<std::uint8_t>& bytes)
{
    constexpr char Digits[] = "0123456789abcdef";
    for (const std::uint8_t byte : bytes)
    {
        out.push_back(Digits[byte >> 4]);
        out.push_back(Digits[byte & 0x0F]);
    }
}

void appendFloat32Hex(std::string& out, std::uint32_t bits)
{
    appendHexBytes(out, {static_cast<std::uint8_t>(bits & 0xFF),
                         static_cast<std::uint8_t>((bits >> 8) & 0xFF),
                         static_cast<std::uint8_t>((bits >> 16) & 0xFF),
                         static_cast<std::uint8_t>((bits >> 24) & 0xFF)});
}

void appendFloat64Hex(std::string& out, std::uint64_t bits)
{
    std::vector<std::uint8_t> bytes;
    bytes.reserve(8);
    for (int shift = 0; shift < 64; shift += 8)
    {
        bytes.push_back(static_cast<std::uint8_t>((bits >> shift) & 0xFF));
    }
    appendHexBytes(out, bytes);
}

void appendShortestFloat(std::string& out, float value)
{
    char buffer[48] = {};
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    out.append(buffer, result.ptr);
}

void appendShortestDouble(std::string& out, double value)
{
    char buffer[48] = {};
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    out.append(buffer, result.ptr);
}

// A struct/block float field is a plain JSON number when it is finite. NaN and infinities have
// no JSON number form, so they use the same little-endian hex string as the top-level f32/f64
// kinds; that keeps the notation bit-exact instead of emitting `nan`/`inf`.
void appendStructFloat32(std::string& out, std::uint32_t bits)
{
    const float value = std::bit_cast<float>(bits);
    if (std::isfinite(value))
    {
        appendShortestFloat(out, value);
        return;
    }
    out.push_back('"');
    appendFloat32Hex(out, bits);
    out.push_back('"');
}

void appendStructFloat64(std::string& out, std::uint64_t bits)
{
    const double value = std::bit_cast<double>(bits);
    if (std::isfinite(value))
    {
        appendShortestDouble(out, value);
        return;
    }
    out.push_back('"');
    appendFloat64Hex(out, bits);
    out.push_back('"');
}

void appendGuidText(std::string& out, const std::vector<std::uint8_t>& bytes)
{
    constexpr char Digits[] = "0123456789abcdef";
    if (bytes.size() != 16)
    {
        throw std::logic_error{"a guid must have 16 bytes"};
    }

    auto appendValue = [&out, &Digits](std::uint32_t value, int digits) {
        for (int shift = (digits - 1) * 4; shift >= 0; shift -= 4)
        {
            out.push_back(Digits[(value >> shift) & 0x0F]);
        }
    };

    const std::uint32_t first = static_cast<std::uint32_t>(bytes[0]) |
                                (static_cast<std::uint32_t>(bytes[1]) << 8) |
                                (static_cast<std::uint32_t>(bytes[2]) << 16) |
                                (static_cast<std::uint32_t>(bytes[3]) << 24);
    const std::uint32_t second =
        static_cast<std::uint32_t>(bytes[4]) | (static_cast<std::uint32_t>(bytes[5]) << 8);
    const std::uint32_t third =
        static_cast<std::uint32_t>(bytes[6]) | (static_cast<std::uint32_t>(bytes[7]) << 8);
    const std::uint32_t fourth =
        (static_cast<std::uint32_t>(bytes[8]) << 8) | static_cast<std::uint32_t>(bytes[9]);
    const std::uint64_t fifth =
        (static_cast<std::uint64_t>(bytes[10]) << 40) |
        (static_cast<std::uint64_t>(bytes[11]) << 32) |
        (static_cast<std::uint64_t>(bytes[12]) << 24) |
        (static_cast<std::uint64_t>(bytes[13]) << 16) |
        (static_cast<std::uint64_t>(bytes[14]) << 8) | static_cast<std::uint64_t>(bytes[15]);

    appendValue(first, 8);
    out.push_back('-');
    appendValue(second, 4);
    out.push_back('-');
    appendValue(third, 4);
    out.push_back('-');
    appendValue(fourth, 4);
    out.push_back('-');
    for (int offset = 40; offset >= 0; offset -= 8)
    {
        const auto byte = static_cast<unsigned char>((fifth >> offset) & 0xFF);
        out.push_back(Digits[byte >> 4]);
        out.push_back(Digits[byte & 0x0F]);
    }
}

void appendTypedValue(std::string& out, const TypedValue& value);

// A struct or block record renders as a plain object: the field type, not a `$` tag, gives the
// precision of each field (spec/FORMAT.md, section 13).
void appendRecordObject(std::string& out, const TypedValue& record)
{
    out.push_back('{');
    const auto& names = record.memberNames();
    const auto& values = record.elements();
    for (std::size_t index = 0; index < names.size(); ++index)
    {
        if (index != 0)
        {
            out.push_back(',');
        }
        appendJsonString(out, names[index]);
        out.push_back(':');
        const TypedValue& field = values[index];
        switch (field.kind())
        {
            case TypedValue::Kind::Int:
                appendInteger(out, field.integerIsNegative(), field.integerMagnitude());
                break;
            case TypedValue::Kind::Bool:
                out += field.boolValue() ? "true" : "false";
                break;
            case TypedValue::Kind::Float32:
                appendStructFloat32(out, field.float32Bits());
                break;
            case TypedValue::Kind::Float64:
                appendStructFloat64(out, field.float64Bits());
                break;
            default:
                throw std::logic_error{"a struct field has a non-field typed value"};
        }
    }
    out.push_back('}');
}

void appendTypedArrayElement(std::string& out, const TypedValue& element)
{
    switch (element.kind())
    {
        case TypedValue::Kind::Int:
            appendInteger(out, element.integerIsNegative(), element.integerMagnitude());
            break;
        case TypedValue::Kind::Bool:
            out += element.boolValue() ? "true" : "false";
            break;
        case TypedValue::Kind::Float32:
            // The hex form keeps every bit pattern, NaN and -0 included, re-parseable.
            out.push_back('"');
            appendFloat32Hex(out, element.float32Bits());
            out.push_back('"');
            break;
        case TypedValue::Kind::Float64:
            out.push_back('"');
            appendFloat64Hex(out, element.float64Bits());
            out.push_back('"');
            break;
        case TypedValue::Kind::String:
            appendJsonString(out, element.text());
            break;
        case TypedValue::Kind::Guid:
            out.push_back('"');
            appendGuidText(out, element.bytes());
            out.push_back('"');
            break;
        default:
            throw std::logic_error{"a typed-array element has a non-element typed value"};
    }
}

void appendTypedValue(std::string& out, const TypedValue& value)
{
    switch (value.kind())
    {
        case TypedValue::Kind::Null:
            out += "[\"null\"]";
            break;
        case TypedValue::Kind::Bool:
            out += value.boolValue() ? "[\"bool\",true]" : "[\"bool\",false]";
            break;
        case TypedValue::Kind::Int:
            out += "[\"int\",";
            appendInteger(out, value.integerIsNegative(), value.integerMagnitude());
            out.push_back(']');
            break;
        case TypedValue::Kind::Float32:
            out += "[\"f32\",\"";
            appendFloat32Hex(out, value.float32Bits());
            out += "\"]";
            break;
        case TypedValue::Kind::Float64:
            out += "[\"f64\",\"";
            appendFloat64Hex(out, value.float64Bits());
            out += "\"]";
            break;
        case TypedValue::Kind::String:
            out += "[\"str\",";
            appendJsonString(out, value.text());
            out.push_back(']');
            break;
        case TypedValue::Kind::Binary:
            out += "[\"bin\",\"";
            appendHexBytes(out, value.bytes());
            out += "\"]";
            break;
        case TypedValue::Kind::Array:
            out += "[\"arr\",[";
            for (std::size_t index = 0; index < value.elements().size(); ++index)
            {
                if (index != 0)
                {
                    out.push_back(',');
                }
                appendTypedValue(out, value.elements()[index]);
            }
            out += "]]";
            break;
        case TypedValue::Kind::Object:
            out += "[\"obj\",[";
            for (std::size_t index = 0; index < value.memberNames().size(); ++index)
            {
                if (index != 0)
                {
                    out.push_back(',');
                }
                out.push_back('[');
                appendJsonString(out, value.memberNames()[index]);
                out.push_back(',');
                appendTypedValue(out, value.elements()[index]);
                out.push_back(']');
            }
            out += "]]";
            break;
        case TypedValue::Kind::TypedArray:
            out += "[\"tarr\",";
            appendJsonString(out, value.text());
            out += ",[";
            for (std::size_t index = 0; index < value.elements().size(); ++index)
            {
                if (index != 0)
                {
                    out.push_back(',');
                }
                appendTypedArrayElement(out, value.elements()[index]);
            }
            out += "]]";
            break;
        case TypedValue::Kind::Struct:
            out += "[\"struct\",";
            out += std::to_string(value.typeId());
            out.push_back(',');
            appendRecordObject(out, value);
            out.push_back(']');
            break;
        case TypedValue::Kind::Block:
            out += "[\"block\",";
            out += std::to_string(value.typeId());
            out += ",[";
            for (std::size_t index = 0; index < value.elements().size(); ++index)
            {
                if (index != 0)
                {
                    out.push_back(',');
                }
                appendRecordObject(out, value.elements()[index]);
            }
            out += "]]";
            break;
        case TypedValue::Kind::Extension:
            out += "[\"ext\",";
            out += std::to_string(value.typeId());
            out += ",\"";
            appendHexBytes(out, value.bytes());
            out += "\"]";
            break;
        case TypedValue::Kind::Guid:
            out += "[\"guid\",\"";
            appendGuidText(out, value.bytes());
            out += "\"]";
            break;
        case TypedValue::Kind::Timestamp:
            out += "[\"time\",";
            appendInteger(out, value.integerIsNegative(), value.integerMagnitude());
            out.push_back(']');
            break;
    }
}

// ---------------------------------------------------------------------------- records

[[nodiscard]] std::int64_t signedValue(const TypedValue& value, std::string_view role)
{
    const std::uint64_t magnitude = value.integerMagnitude();
    if (!value.integerIsNegative())
    {
        if (magnitude > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
        {
            throw std::runtime_error{std::string{role} + ": " + std::to_string(magnitude) +
                                     " does not fit in a signed 64-bit value"};
        }
        return static_cast<std::int64_t>(magnitude);
    }
    if (magnitude > Int64Magnitude)
    {
        throw std::runtime_error{std::string{role} + ": -" + std::to_string(magnitude) +
                                 " does not fit in a signed 64-bit value"};
    }
    if (magnitude == Int64Magnitude)
    {
        return std::numeric_limits<std::int64_t>::min();
    }
    return -static_cast<std::int64_t>(magnitude);
}

void appendLittleEndian(std::vector<std::uint8_t>& out, std::uint64_t bits,
                        std::size_t byteCount)
{
    for (std::size_t index = 0; index < byteCount; ++index)
    {
        out.push_back(static_cast<std::uint8_t>((bits >> (8 * index)) & 0xFF));
    }
}

[[nodiscard]] bool isSignedIntegerField(std::string_view type)
{
    return type == "int8" || type == "int16" || type == "int32" || type == "int64";
}

[[nodiscard]] bool isUnsignedIntegerField(std::string_view type)
{
    return type == "uint8" || type == "uint16" || type == "uint32" || type == "uint64";
}

// Little-endian, no padding (spec/FORMAT.md, section 7.1).
void packField(std::vector<std::uint8_t>& out, const TypedValue& value, const VectorField& field)
{
    const std::string role = "field \"" + field.name + "\"";
    const std::size_t size = fieldSize(field.type);

    if (field.type == "bool8")
    {
        if (value.kind() != TypedValue::Kind::Bool)
        {
            throw std::runtime_error{role + " is not a bool value"};
        }
        out.push_back(value.boolValue() ? static_cast<std::uint8_t>(1)
                                        : static_cast<std::uint8_t>(0));
        return;
    }

    if (isSignedIntegerField(field.type))
    {
        if (value.kind() != TypedValue::Kind::Int)
        {
            throw std::runtime_error{role + " is not an integer value"};
        }
        appendLittleEndian(out, static_cast<std::uint64_t>(signedValue(value, role)), size);
        return;
    }

    if (isUnsignedIntegerField(field.type))
    {
        if (value.kind() != TypedValue::Kind::Int || value.integerIsNegative())
        {
            throw std::runtime_error{role + " is not an unsigned integer value"};
        }
        appendLittleEndian(out, value.integerMagnitude(), size);
        return;
    }

    if (field.type == "float32")
    {
        if (value.kind() != TypedValue::Kind::Float32)
        {
            throw std::runtime_error{role + " is not a float32 value"};
        }
        appendLittleEndian(out, value.float32Bits(), size);
        return;
    }

    if (field.type == "float64")
    {
        if (value.kind() != TypedValue::Kind::Float64)
        {
            throw std::runtime_error{role + " is not a float64 value"};
        }
        appendLittleEndian(out, value.float64Bits(), size);
        return;
    }

    throw std::runtime_error{role + " has an unknown type \"" + field.type + "\""};
}

// ---------------------------------------------------------------------------- canonical text

void appendCanonicalElement(std::string& out, std::string_view elementType, const TypedValue& value)
{
    if (elementType == "bool")
    {
        out += value.boolValue() ? "true" : "false";
        return;
    }
    if (elementType == "int")
    {
        out += "i:";
        appendInteger(out, value.integerIsNegative(), value.integerMagnitude());
        return;
    }
    if (elementType == "float32")
    {
        out += "f:";
        appendFloat32Hex(out, value.float32Bits());
        return;
    }
    if (elementType == "float64")
    {
        out += "d:";
        appendFloat64Hex(out, value.float64Bits());
        return;
    }
    if (elementType == "string")
    {
        out += "s:";
        appendHexBytes(out, std::vector<std::uint8_t>(value.text().begin(), value.text().end()));
        return;
    }
    if (elementType == "guid")
    {
        out += "g:";
        appendGuidText(out, value.bytes());
        return;
    }
    throw std::logic_error{"unknown typed-array element type \"" + std::string{elementType} + "\""};
}

void appendCanonical(std::string& out, const TypedValue& value, const VectorSet& set)
{
    switch (value.kind())
    {
        case TypedValue::Kind::Null:
            out += "null";
            return;
        case TypedValue::Kind::Bool:
            out += value.boolValue() ? "true" : "false";
            return;
        case TypedValue::Kind::Int:
            out += "i:";
            appendInteger(out, value.integerIsNegative(), value.integerMagnitude());
            return;
        case TypedValue::Kind::Float32:
            out += "f:";
            appendFloat32Hex(out, value.float32Bits());
            return;
        case TypedValue::Kind::Float64:
            out += "d:";
            appendFloat64Hex(out, value.float64Bits());
            return;
        case TypedValue::Kind::String:
            out += "s:";
            appendHexBytes(out, std::vector<std::uint8_t>(value.text().begin(), value.text().end()));
            return;
        case TypedValue::Kind::Binary:
            out += "b:";
            appendHexBytes(out, value.bytes());
            return;
        case TypedValue::Kind::Guid:
            out += "g:";
            appendGuidText(out, value.bytes());
            return;
        case TypedValue::Kind::Timestamp:
            out += "t:";
            appendInteger(out, value.integerIsNegative(), value.integerMagnitude());
            return;
        case TypedValue::Kind::Array:
        {
            out.push_back('[');
            for (std::size_t index = 0; index < value.elements().size(); ++index)
            {
                if (index != 0)
                {
                    out.push_back(',');
                }
                appendCanonical(out, value.elements()[index], set);
            }
            out.push_back(']');
            return;
        }
        case TypedValue::Kind::Object:
        {
            out.push_back('{');
            for (std::size_t index = 0; index < value.memberNames().size(); ++index)
            {
                if (index != 0)
                {
                    out.push_back(',');
                }
                const std::string& key = value.memberNames()[index];
                appendHexBytes(out, std::vector<std::uint8_t>(key.begin(), key.end()));
                out.push_back('=');
                appendCanonical(out, value.elements()[index], set);
            }
            out.push_back('}');
            return;
        }
        case TypedValue::Kind::TypedArray:
        {
            out += "ta:";
            out += value.text();
            out.push_back('[');
            for (std::size_t index = 0; index < value.elements().size(); ++index)
            {
                if (index != 0)
                {
                    out.push_back(',');
                }
                appendCanonicalElement(out, value.text(), value.elements()[index]);
            }
            out.push_back(']');
            return;
        }
        case TypedValue::Kind::Struct:
        {
            const VectorType& type = requireVectorType(set, value.typeId(), "struct");
            const std::vector<std::uint8_t> record = packRecord(value, type);
            out += "st:";
            out += std::to_string(value.typeId());
            out.push_back(':');
            appendHexBytes(out, record);
            return;
        }
        case TypedValue::Kind::Block:
        {
            const VectorType& type = requireVectorType(set, value.typeId(), "block");
            out += "bl:";
            out += std::to_string(value.typeId());
            out.push_back(':');
            out += std::to_string(recordSize(type));
            out.push_back(':');
            out += std::to_string(value.elements().size());
            out.push_back(':');
            for (const TypedValue& record : value.elements())
            {
                appendHexBytes(out, packRecord(record, type));
            }
            return;
        }
        case TypedValue::Kind::Extension:
            out += "ex:";
            out += std::to_string(value.typeId());
            out.push_back(':');
            appendHexBytes(out, value.bytes());
            return;
    }
}

} // namespace

TypedValue TypedValue::null()
{
    return TypedValue{};
}

TypedValue TypedValue::boolean(bool value)
{
    TypedValue result;
    result._kind = Kind::Bool;
    result._bool = value;
    return result;
}

TypedValue TypedValue::integer(bool negative, std::uint64_t magnitude)
{
    TypedValue result;
    result._kind = Kind::Int;
    result._integerNegative = negative && magnitude != 0;
    result._integerMagnitude = magnitude;
    return result;
}

TypedValue TypedValue::float32(std::uint32_t bits)
{
    TypedValue result;
    result._kind = Kind::Float32;
    result._float32Bits = bits;
    return result;
}

TypedValue TypedValue::float64(std::uint64_t bits)
{
    TypedValue result;
    result._kind = Kind::Float64;
    result._float64Bits = bits;
    return result;
}

TypedValue TypedValue::string(std::string text)
{
    TypedValue result;
    result._kind = Kind::String;
    result._text = std::move(text);
    return result;
}

TypedValue TypedValue::binary(std::vector<std::uint8_t> bytes)
{
    TypedValue result;
    result._kind = Kind::Binary;
    result._bytes = std::move(bytes);
    return result;
}

TypedValue TypedValue::array(std::vector<TypedValue> elements)
{
    TypedValue result;
    result._kind = Kind::Array;
    result._values = std::move(elements);
    return result;
}

TypedValue TypedValue::object(std::vector<std::string> keys, std::vector<TypedValue> values)
{
    TypedValue result;
    result._kind = Kind::Object;
    result._names = std::move(keys);
    result._values = std::move(values);
    return result;
}

TypedValue TypedValue::typedArray(std::string elementType, std::vector<TypedValue> elements)
{
    TypedValue result;
    result._kind = Kind::TypedArray;
    result._text = std::move(elementType);
    result._values = std::move(elements);
    return result;
}

TypedValue TypedValue::structValue(std::uint32_t typeId, std::vector<std::string> fieldNames,
                                   std::vector<TypedValue> fieldValues)
{
    TypedValue result;
    result._kind = Kind::Struct;
    result._typeId = typeId;
    result._names = std::move(fieldNames);
    result._values = std::move(fieldValues);
    return result;
}

TypedValue TypedValue::block(std::uint32_t typeId, std::vector<TypedValue> records)
{
    TypedValue result;
    result._kind = Kind::Block;
    result._typeId = typeId;
    result._values = std::move(records);
    return result;
}

TypedValue TypedValue::extension(std::uint32_t typeId, std::vector<std::uint8_t> payload)
{
    TypedValue result;
    result._kind = Kind::Extension;
    result._typeId = typeId;
    result._bytes = std::move(payload);
    return result;
}

TypedValue TypedValue::guid(std::vector<std::uint8_t> bytes)
{
    TypedValue result;
    result._kind = Kind::Guid;
    result._bytes = std::move(bytes);
    return result;
}

TypedValue TypedValue::timestamp(bool negative, std::uint64_t magnitude)
{
    TypedValue result;
    result._kind = Kind::Timestamp;
    result._integerNegative = negative && magnitude != 0;
    result._integerMagnitude = magnitude;
    return result;
}

std::string formatTypedValue(const TypedValue& value)
{
    std::string text;
    appendTypedValue(text, value);
    return text;
}

std::string formatCanonicalText(const TypedValue& value, const VectorSet& set)
{
    std::string text;
    appendCanonical(text, value, set);
    return text;
}

std::size_t recordSize(const VectorType& type)
{
    std::size_t size = 0;
    for (const VectorField& field : type.fields)
    {
        size += fieldSize(field.type);
    }
    return size;
}

std::int64_t typedInt64(const TypedValue& value, std::string_view role)
{
    return signedValue(value, role);
}

const VectorType& requireVectorType(const VectorSet& set, std::uint32_t typeId,
                                    std::string_view role)
{
    for (const VectorType& type : set.registry)
    {
        if (type.id == typeId)
        {
            return type;
        }
    }
    throw std::runtime_error{std::string{role} + ": type id " + std::to_string(typeId) +
                             " is not in the vector registry"};
}

std::vector<std::uint8_t> packRecord(const TypedValue& record, const VectorType& type)
{
    if (record.kind() != TypedValue::Kind::Struct)
    {
        throw std::runtime_error{"a record of type \"" + type.name + "\" is not a struct value"};
    }

    const auto& names = record.memberNames();
    const auto& values = record.elements();
    if (names.size() != type.fields.size() || values.size() != type.fields.size())
    {
        throw std::runtime_error{"a record of type \"" + type.name +
                                 "\" does not have the registry fields"};
    }

    std::vector<std::uint8_t> bytes;
    bytes.reserve(recordSize(type));
    for (std::size_t index = 0; index < type.fields.size(); ++index)
    {
        if (names[index] != type.fields[index].name)
        {
            throw std::runtime_error{"a record of type \"" + type.name +
                                     "\" is out of registry order"};
        }
        packField(bytes, values[index], type.fields[index]);
    }
    return bytes;
}

TypedValue parseTypedValue(const JsonValue& node, const VectorSet& set, std::string_view caseName)
{
    return NotationParser{set, std::string{caseName}}.parse(node);
}

} // namespace test_support

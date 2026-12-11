#include "conformance_cases.hpp"

#include <internal/hex.hpp>

#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace test_support {

namespace {

using binjson2::ErrorCode;
using binjson2::ErrorCodeCount;
using binjson2::LimitKind;
using binjson2::LimitKindCount;

[[nodiscard]] const JsonValue& requireField(const JsonValue& object, std::string_view key,
                                            const std::string& context)
{
    const JsonValue* value = object.find(key);
    if (value == nullptr)
    {
        throw std::runtime_error{context + ": missing \"" + std::string{key} + "\""};
    }
    return *value;
}

[[nodiscard]] std::string requireString(const JsonValue& object, std::string_view key,
                                        const std::string& context)
{
    const JsonValue& value = requireField(object, key, context);
    if (!value.isString())
    {
        throw std::runtime_error{context + ": \"" + std::string{key} + "\" is not a string"};
    }
    return std::string{value.asString()};
}

[[nodiscard]] std::uint64_t requireUInt64(const JsonValue& node, std::string_view role,
                                          const std::string& context)
{
    if (!node.isNumber() || !node.isInteger())
    {
        throw std::runtime_error{context + ": " + std::string{role} + " is not an integer"};
    }
    try
    {
        return node.asUInt64();
    }
    catch (const std::out_of_range&)
    {
        throw std::runtime_error{context + ": " + std::string{role} + " is out of range"};
    }
}

[[nodiscard]] std::uint32_t requireUInt32(const JsonValue& object, std::string_view key,
                                          const std::string& context)
{
    const std::uint64_t value = requireUInt64(requireField(object, key, context), key, context);
    if (value > std::numeric_limits<std::uint32_t>::max())
    {
        throw std::runtime_error{context + ": \"" + std::string{key} + "\" does not fit in u32"};
    }
    return static_cast<std::uint32_t>(value);
}

[[nodiscard]] std::uint8_t requireByte(const JsonValue& object, std::string_view key,
                                       const std::string& context)
{
    const std::uint64_t value = requireUInt64(requireField(object, key, context), key, context);
    if (value > std::numeric_limits<std::uint8_t>::max())
    {
        throw std::runtime_error{context + ": \"" + std::string{key} + "\" does not fit in u8"};
    }
    return static_cast<std::uint8_t>(value);
}

[[nodiscard]] std::vector<std::uint8_t> decodeHexField(const JsonValue& object,
                                                       std::string_view key,
                                                       const std::string& context)
{
    const std::string text = requireString(object, key, context);
    const auto bytes = binjson2::detail::decodeHex(text);
    if (!bytes.has_value())
    {
        throw std::runtime_error{context + ": \"" + std::string{key} + "\" is not even-length hex"};
    }
    return *bytes;
}

[[nodiscard]] ErrorCode parseErrorCode(std::string_view name, const std::string& context)
{
    for (binjson2::Size index = 0; index < ErrorCodeCount; ++index)
    {
        if (binjson2::codeName(static_cast<ErrorCode>(index)) == name)
        {
            return static_cast<ErrorCode>(index);
        }
    }
    throw std::runtime_error{context + ": unknown error code \"" + std::string{name} + "\""};
}

[[nodiscard]] LimitKind parseLimitKind(std::string_view name, const std::string& context)
{
    for (binjson2::Size index = 0; index < LimitKindCount; ++index)
    {
        if (binjson2::limitName(static_cast<LimitKind>(index)) == name)
        {
            return static_cast<LimitKind>(index);
        }
    }
    throw std::runtime_error{context + ": unknown limit \"" + std::string{name} + "\""};
}

} // namespace

std::vector<ValueCase> loadValueCases(const VectorSet& set)
{
    std::vector<ValueCase> cases;
    cases.reserve(set.vectors.size());

    for (const JsonValue& vector : set.vectors)
    {
        const std::string name = requireString(vector, "name", set.path);
        const std::string context = set.path + " " + name;

        ValueCase testCase;
        testCase.name = name;

        const JsonValue& options = requireField(vector, "options", context);
        if (!options.isObject())
        {
            throw std::runtime_error{context + ": \"options\" is not an object"};
        }
        for (const auto& [key, value] : options.fields())
        {
            if (key != "intern")
            {
                throw std::runtime_error{context + ": unknown writer option \"" + key + "\""};
            }
            if (!value.isBool())
            {
                throw std::runtime_error{context + ": option \"intern\" is not a bool"};
            }
            testCase.options.intern = value.asBool();
        }

        testCase.value = parseTypedValue(requireField(vector, "value", context), set, context);
        testCase.expected = decodeHexField(vector, "hex", context);
        cases.push_back(std::move(testCase));
    }

    return cases;
}

std::vector<ContainerCase> loadContainerCases(const VectorSet& set)
{
    std::vector<ContainerCase> cases;
    cases.reserve(set.vectors.size());

    for (const JsonValue& vector : set.vectors)
    {
        const std::string name = requireString(vector, "name", set.path);
        const std::string context = set.path + " " + name;

        ContainerCase testCase;
        testCase.name = name;
        testCase.kind = requireString(vector, "kind", context);
        if (testCase.kind.size() != 4)
        {
            throw std::runtime_error{context + ": \"kind\" is not four bytes"};
        }
        testCase.contentVersion = requireUInt32(vector, "contentVersion", context);
        testCase.flags = requireByte(vector, "flags", context);
        testCase.input = decodeHexField(vector, "hex", context);

        const JsonValue* valueNode = vector.find("value");
        const JsonValue* sectionsNode = vector.find("sections");
        if ((valueNode != nullptr) == (sectionsNode != nullptr))
        {
            throw std::runtime_error{context + ": expected exactly one of \"value\" and \"sections\""};
        }

        if (valueNode != nullptr)
        {
            testCase.value = parseTypedValue(*valueNode, set, context);
        }

        if (sectionsNode != nullptr)
        {
            if (!sectionsNode->isArray())
            {
                throw std::runtime_error{context + ": \"sections\" is not an array"};
            }
            std::vector<ContainerSection> sections;
            sections.reserve(sectionsNode->items().size());
            for (const JsonValue& node : sectionsNode->items())
            {
                if (!node.isObject())
                {
                    throw std::runtime_error{context + ": a section is not an object"};
                }
                ContainerSection section;
                section.name = requireString(node, "name", context + " section");
                section.version = requireUInt32(node, "version", context + " section");
                section.value =
                    parseTypedValue(requireField(node, "value", context + " section"), set,
                                    context + " section");
                sections.push_back(std::move(section));
            }
            testCase.sections = std::move(sections);
        }

        if (vector.find("hmacKey") != nullptr)
        {
            testCase.hmacKey = decodeHexField(vector, "hmacKey", context);
        }

        cases.push_back(std::move(testCase));
    }

    return cases;
}

std::vector<InvalidCase> loadInvalidCases(const VectorSet& set)
{
    std::vector<InvalidCase> cases;
    cases.reserve(set.vectors.size());

    for (const JsonValue& vector : set.vectors)
    {
        const std::string name = requireString(vector, "name", set.path);
        const std::string context = set.path + " " + name;

        InvalidCase testCase;
        testCase.name = name;

        const std::string root = requireString(vector, "root", context);
        if (root == "value")
        {
            testCase.root = RootKind::Value;
        }
        else if (root == "container")
        {
            testCase.root = RootKind::Container;
        }
        else
        {
            throw std::runtime_error{context + ": \"root\" is neither value nor container"};
        }

        testCase.input = decodeHexField(vector, "hex", context);
        testCase.error = parseErrorCode(requireString(vector, "error", context), context);

        if (const JsonValue* limit = vector.find("limit"); limit != nullptr)
        {
            if (!limit->isString())
            {
                throw std::runtime_error{context + ": \"limit\" is not a string"};
            }
            testCase.limit = parseLimitKind(limit->asString(), context);
        }

        if (const JsonValue* limits = vector.find("limits"); limits != nullptr)
        {
            if (!limits->isObject())
            {
                throw std::runtime_error{context + ": \"limits\" is not an object"};
            }
            for (const auto& [key, value] : limits->fields())
            {
                LimitOverride entry;
                entry.name = key;
                if (key == "preset")
                {
                    if (!value.isString())
                    {
                        throw std::runtime_error{context + ": limits.preset is not a string"};
                    }
                    entry.preset = std::string{value.asString()};
                }
                else
                {
                    entry.value = requireUInt64(value, "limits." + key, context);
                }
                testCase.limits.push_back(std::move(entry));
            }
        }

        if (const JsonValue* registry = vector.find("registry"); registry != nullptr)
        {
            if (!registry->isBool())
            {
                throw std::runtime_error{context + ": \"registry\" is not a bool"};
            }
            testCase.registry = registry->asBool();
        }

        if (const JsonValue* expectKind = vector.find("expectKind"); expectKind != nullptr)
        {
            if (!expectKind->isString())
            {
                throw std::runtime_error{context + ": \"expectKind\" is not a string"};
            }
            testCase.expectKind = std::string{expectKind->asString()};
        }

        if (const JsonValue* requireHmac = vector.find("requireHmac"); requireHmac != nullptr)
        {
            if (!requireHmac->isBool())
            {
                throw std::runtime_error{context + ": \"requireHmac\" is not a bool"};
            }
            testCase.requireHmac = requireHmac->asBool();
        }

        if (vector.find("hmacKey") != nullptr)
        {
            testCase.hmacKey = decodeHexField(vector, "hmacKey", context);
        }

        cases.push_back(std::move(testCase));
    }

    return cases;
}

binjson2::ReadLimits limitsFor(const InvalidCase& testCase)
{
    binjson2::ReadLimits limits{};
    for (const LimitOverride& entry : testCase.limits)
    {
        if (entry.preset.has_value())
        {
            if (*entry.preset == "Save")
            {
                limits = binjson2::ReadLimits::Save;
            }
            else if (*entry.preset == "Pack")
            {
                limits = binjson2::ReadLimits::Pack;
            }
            else if (*entry.preset == "Trusted")
            {
                limits = binjson2::ReadLimits::Trusted;
            }
            else
            {
                throw std::runtime_error{"unknown read-limit preset \"" + *entry.preset + "\""};
            }
            continue;
        }

        const std::uint64_t value = entry.value.value_or(0);
        if (entry.name == "maxDecodedBytes")
        {
            limits = limits.withMaxDecodedBytes(value);
        }
        else if (entry.name == "maxDepth")
        {
            limits = limits.withMaxDepth(static_cast<binjson2::Size>(value));
        }
        else if (entry.name == "maxStringBytes")
        {
            limits = limits.withMaxStringBytes(static_cast<binjson2::Size>(value));
        }
        else if (entry.name == "maxBinaryBytes")
        {
            limits = limits.withMaxBinaryBytes(static_cast<binjson2::Size>(value));
        }
        else if (entry.name == "maxContainerCount")
        {
            limits = limits.withMaxContainerCount(static_cast<binjson2::Size>(value));
        }
        else if (entry.name == "maxKeys")
        {
            limits = limits.withMaxKeys(static_cast<binjson2::Size>(value));
        }
        else if (entry.name == "maxStrings")
        {
            limits = limits.withMaxStrings(static_cast<binjson2::Size>(value));
        }
        else if (entry.name == "maxNodes")
        {
            limits = limits.withMaxNodes(value);
        }
        else if (entry.name == "maxSections")
        {
            limits = limits.withMaxSections(static_cast<binjson2::Size>(value));
        }
        else if (entry.name == "validateUtf8")
        {
            limits = limits.withValidateUtf8(value != 0);
        }
        else
        {
            throw std::runtime_error{"unknown read limit \"" + entry.name + "\""};
        }
    }
    return limits;
}

void registerVectorRegistry(binjson2::TypeRegistry& registry, const VectorSet& set)
{
    for (const VectorType& type : set.registry)
    {
        std::vector<binjson2::FieldSpec> fields;
        fields.reserve(type.fields.size());
        for (const VectorField& field : type.fields)
        {
            binjson2::FieldType fieldType{};
            if (!binjson2::tryParseFieldType(field.type, fieldType))
            {
                throw std::runtime_error{set.path + " registry " + std::to_string(type.id) +
                                         ": unknown field type \"" + field.type + "\""};
            }
            fields.push_back(binjson2::FieldSpec{field.name, fieldType});
        }
        registry.registerStruct(type.id, type.name, binjson2::StructLayout::create(fields));
    }

    for (const auto& [id, name] : set.extensions)
    {
        registry.registerExtension(id, name);
    }
    registry.seal();
}

} // namespace test_support

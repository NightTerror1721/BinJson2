#include <binjson2/core/errors.hpp>

#include "support/json.hpp"
#include "support/test_support.hpp"
#include "support/vectors.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace {

using binjson2::ErrorCode;
using binjson2::LimitKind;
using test_support::JsonValue;
using test_support::VectorSet;

constexpr std::string_view ExpectedFormat = "BinJson 2 test vectors";
constexpr std::string_view ExpectedGenerator = "tools/bj2ref.py";
constexpr std::int64_t ExpectedFormatVersion = 1;

struct AllVectors final {
    VectorSet values;
    VectorSet containers;
    VectorSet invalid;
};

const AllVectors& allVectors()
{
    static const AllVectors loaded = [] {
        AllVectors all;
        all.values = test_support::loadVectorSet("values.json");
        all.containers = test_support::loadVectorSet("containers.json");
        all.invalid = test_support::loadVectorSet("invalid.json");
        return all;
    }();
    return loaded;
}

[[nodiscard]] bool isLowerHex(std::string_view text)
{
    if (text.size() % 2 != 0)
    {
        return false;
    }
    for (const char character : text)
    {
        const bool digit = character >= '0' && character <= '9';
        const bool letter = character >= 'a' && character <= 'f';
        if (!digit && !letter)
        {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool hasNonEmptyString(const JsonValue& object, std::string_view key)
{
    const JsonValue* value = object.find(key);
    return value != nullptr && value->isString() && !value->asString().empty();
}

[[nodiscard]] bool hasInteger(const JsonValue& object, std::string_view key)
{
    const JsonValue* value = object.find(key);
    return value != nullptr && value->isInteger();
}

[[nodiscard]] bool hasHex(const JsonValue& object, std::string_view key)
{
    const JsonValue* value = object.find(key);
    return value != nullptr && value->isString() && isLowerHex(value->asString());
}

[[nodiscard]] bool hasOnlyKeys(const JsonValue& object, const std::vector<std::string_view>& allowed)
{
    for (const auto& field : object.fields())
    {
        bool known = false;
        for (const std::string_view name : allowed)
        {
            if (field.first == name)
            {
                known = true;
                break;
            }
        }
        if (!known)
        {
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::string describe(const VectorSet& set, const JsonValue& vector, std::string_view problem)
{
    const JsonValue* name = vector.find("name");
    std::string text = set.path;
    text += ' ';
    text += name != nullptr && name->isString() ? std::string{name->asString()} : std::string{"<unnamed>"};
    text += ": ";
    text += problem;
    return text;
}

[[nodiscard]] bool isKnownCodeName(std::string_view name)
{
    for (binjson2::Size index = 0; index < binjson2::ErrorCodeCount; ++index)
    {
        if (binjson2::codeName(static_cast<ErrorCode>(index)) == name)
        {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool isKnownLimitName(std::string_view name)
{
    for (binjson2::Size index = 0; index < binjson2::LimitKindCount; ++index)
    {
        if (binjson2::limitName(static_cast<LimitKind>(index)) == name)
        {
            return true;
        }
    }
    return false;
}

void checkHeader(const VectorSet& set)
{
    BINJSON2_CHECK_MSG(set.format == ExpectedFormat, set.path);
    BINJSON2_CHECK_MSG(set.formatVersion == ExpectedFormatVersion, set.path);
    BINJSON2_CHECK_MSG(set.generator == ExpectedGenerator, set.path);
    BINJSON2_CHECK_MSG(!set.registry.empty(), set.path);

    // Registry ids 1 (pt3), 2 (rec) and 3 (allf), plus extension 40 (blob).
    BINJSON2_REQUIRE_MSG(set.registry.size() == 3, set.path);
    BINJSON2_CHECK(set.registry[0].id == 1);
    BINJSON2_CHECK(set.registry[0].name == "pt3");
    BINJSON2_CHECK(set.registry[1].id == 2);
    BINJSON2_CHECK(set.registry[1].name == "rec");
    BINJSON2_CHECK(set.registry[2].id == 3);
    BINJSON2_CHECK(set.registry[2].name == "allf");
    for (const auto& type : set.registry)
    {
        BINJSON2_CHECK_MSG(!type.fields.empty(), describe(set, JsonValue{}, "registry type without fields"));
        for (const auto& field : type.fields)
        {
            BINJSON2_CHECK_MSG(!field.name.empty(), describe(set, JsonValue{}, "registry field without a name"));
            BINJSON2_CHECK_MSG(!field.type.empty(), describe(set, JsonValue{}, "registry field without a type"));
        }
    }

    BINJSON2_REQUIRE_MSG(set.extensions.size() == 1, set.path);
    BINJSON2_CHECK(set.extensions[0].first == 40);
    BINJSON2_CHECK(set.extensions[0].second == "blob");

    std::vector<std::string_view> names;
    for (const JsonValue& vector : set.vectors)
    {
        const JsonValue* name = vector.find("name");
        BINJSON2_REQUIRE_MSG(name != nullptr && name->isString(), set.path);
        for (const std::string_view other : names)
        {
            BINJSON2_CHECK_MSG(other != name->asString(), describe(set, vector, "duplicate vector name"));
        }
        names.push_back(name->asString());
    }
}

} // namespace

BINJSON2_TEST(vector_counts)
{
    const AllVectors& all = allVectors();
    const std::string directory = test_support::findVectorsDirectory();

    std::printf("vectors from %s\n", directory.c_str());
    std::printf("vectors: %zu values, %zu containers, %zu invalid\n",
                all.values.vectors.size(), all.containers.vectors.size(), all.invalid.vectors.size());

    BINJSON2_CHECK(all.values.vectors.size() == 55);
    BINJSON2_CHECK(all.containers.vectors.size() == 6);
    BINJSON2_CHECK(all.invalid.vectors.size() == 50);
}

BINJSON2_TEST(vector_headers_and_registry)
{
    const AllVectors& all = allVectors();
    checkHeader(all.values);
    checkHeader(all.containers);
    checkHeader(all.invalid);
}

BINJSON2_TEST(value_vectors_are_well_formed)
{
    const AllVectors& all = allVectors();
    const std::vector<std::string_view> required{"name", "description", "options", "value", "hex"};

    for (const JsonValue& vector : all.values.vectors)
    {
        BINJSON2_REQUIRE(vector.isObject());
        for (const std::string_view key : required)
        {
            BINJSON2_CHECK_MSG(vector.find(key) != nullptr,
                               describe(all.values, vector, "missing \"" + std::string{key} + "\""));
        }
        BINJSON2_CHECK_MSG(hasNonEmptyString(vector, "name"), describe(all.values, vector, "bad name"));
        BINJSON2_CHECK_MSG(hasNonEmptyString(vector, "description"),
                           describe(all.values, vector, "bad description"));
        BINJSON2_CHECK_MSG(hasHex(vector, "hex"), describe(all.values, vector, "bad hex"));

        const JsonValue* value = vector.find("value");
        BINJSON2_CHECK_MSG(value != nullptr && value->isArray() && !value->items().empty(),
                           describe(all.values, vector, "value is not a non-empty typed array"));
        if (value != nullptr && value->isArray() && !value->items().empty())
        {
            BINJSON2_CHECK_MSG(value->items()[0].isString(),
                               describe(all.values, vector, "value[0] is not a notation tag"));
        }

        const JsonValue* options = vector.find("options");
        BINJSON2_CHECK_MSG(options != nullptr && options->isObject(),
                           describe(all.values, vector, "options is not an object"));
        if (options != nullptr && options->isObject())
        {
            BINJSON2_CHECK_MSG(hasOnlyKeys(*options, {"intern"}), describe(all.values, vector, "unknown option"));
            if (const JsonValue* intern = options->find("intern"); intern != nullptr)
            {
                BINJSON2_CHECK_MSG(intern->isBool(), describe(all.values, vector, "intern is not a bool"));
            }
        }
    }
}

BINJSON2_TEST(container_vectors_are_well_formed)
{
    const AllVectors& all = allVectors();
    const std::vector<std::string_view> required{
        "name", "description", "hex", "kind", "contentVersion", "flags"};
    const std::vector<std::string_view> optional{"value", "sections", "hmacKey"};

    for (const JsonValue& vector : all.containers.vectors)
    {
        BINJSON2_REQUIRE(vector.isObject());
        for (const std::string_view key : required)
        {
            BINJSON2_CHECK_MSG(vector.find(key) != nullptr,
                               describe(all.containers, vector, "missing \"" + std::string{key} + "\""));
        }
        BINJSON2_CHECK_MSG(hasNonEmptyString(vector, "name"), describe(all.containers, vector, "bad name"));
        BINJSON2_CHECK_MSG(hasNonEmptyString(vector, "description"),
                           describe(all.containers, vector, "bad description"));
        BINJSON2_CHECK_MSG(hasHex(vector, "hex"), describe(all.containers, vector, "bad hex"));
        BINJSON2_CHECK_MSG(hasInteger(vector, "contentVersion"),
                           describe(all.containers, vector, "bad contentVersion"));
        BINJSON2_CHECK_MSG(hasInteger(vector, "flags"), describe(all.containers, vector, "bad flags"));

        const JsonValue* kind = vector.find("kind");
        BINJSON2_CHECK_MSG(kind != nullptr && kind->isString() && kind->asString().size() == 4,
                           describe(all.containers, vector, "kind is not a four-character code"));

        const JsonValue* value = vector.find("value");
        const JsonValue* sections = vector.find("sections");
        BINJSON2_CHECK_MSG((value != nullptr) != (sections != nullptr),
                           describe(all.containers, vector, "must have exactly one of value or sections"));

        if (value != nullptr)
        {
            BINJSON2_CHECK_MSG(value->isArray(), describe(all.containers, vector, "value is not an array"));
        }
        if (sections != nullptr)
        {
            BINJSON2_REQUIRE_MSG(sections->isArray() && !sections->items().empty(),
                                 describe(all.containers, vector, "sections is not a non-empty array"));
            for (const JsonValue& section : sections->items())
            {
                BINJSON2_CHECK_MSG(section.isObject() && hasNonEmptyString(section, "name") &&
                                       hasInteger(section, "version") && section.find("value") != nullptr,
                                   describe(all.containers, vector, "bad section"));
            }
        }

        if (const JsonValue* key = vector.find("hmacKey"); key != nullptr)
        {
            BINJSON2_CHECK_MSG(key->isString() && isLowerHex(key->asString()) &&
                                   key->asString().size() == 64,
                               describe(all.containers, vector, "hmacKey is not 32 bytes of hex"));
        }

        BINJSON2_CHECK_MSG(hasOnlyKeys(vector, [&] {
                               std::vector<std::string_view> keys = required;
                               keys.insert(keys.end(), optional.begin(), optional.end());
                               return keys;
                           }()),
                           describe(all.containers, vector, "unknown key"));
    }
}

BINJSON2_TEST(invalid_vectors_are_well_formed)
{
    const AllVectors& all = allVectors();
    const std::vector<std::string_view> allowed{"name", "description", "root", "hex", "error", "limit",
                                                "limits", "registry", "expectKind", "requireHmac", "hmacKey"};
    const std::vector<std::string_view> limitKeys{"preset", "maxDecodedBytes", "maxDepth", "maxStringBytes",
                                                  "maxBinaryBytes", "maxContainerCount", "maxKeys", "maxStrings",
                                                  "maxNodes", "maxSections"};

    for (const JsonValue& vector : all.invalid.vectors)
    {
        BINJSON2_REQUIRE(vector.isObject());
        for (const std::string_view key : {"name", "description", "root", "hex", "error"})
        {
            BINJSON2_CHECK_MSG(vector.find(key) != nullptr,
                               describe(all.invalid, vector, "missing \"" + std::string{key} + "\""));
        }
        BINJSON2_CHECK_MSG(hasOnlyKeys(vector, allowed),
                           describe(all.invalid, vector, "unknown key"));
        BINJSON2_CHECK_MSG(hasNonEmptyString(vector, "name"), describe(all.invalid, vector, "bad name"));
        BINJSON2_CHECK_MSG(hasNonEmptyString(vector, "description"),
                           describe(all.invalid, vector, "bad description"));
        BINJSON2_CHECK_MSG(hasHex(vector, "hex"), describe(all.invalid, vector, "bad hex"));

        const JsonValue* root = vector.find("root");
        BINJSON2_CHECK_MSG(root != nullptr && root->isString() &&
                               (root->asString() == "value" || root->asString() == "container"),
                           describe(all.invalid, vector, "root is not value or container"));

        const JsonValue* error = vector.find("error");
        BINJSON2_REQUIRE_MSG(error != nullptr && error->isString(),
                             describe(all.invalid, vector, "error is not a string"));
        BINJSON2_CHECK_MSG(isKnownCodeName(error->asString()),
                           describe(all.invalid, vector, "unknown error code \"" + std::string{error->asString()} + "\""));

        const JsonValue* limit = vector.find("limit");
        if (error->asString() == "LimitExceeded")
        {
            BINJSON2_REQUIRE_MSG(limit != nullptr && limit->isString(),
                                 describe(all.invalid, vector, "LimitExceeded without a limit"));
            BINJSON2_CHECK_MSG(isKnownLimitName(limit->asString()),
                               describe(all.invalid, vector, "unknown limit \"" + std::string{limit->asString()} + "\""));
        }
        else
        {
            BINJSON2_CHECK_MSG(limit == nullptr,
                               describe(all.invalid, vector, "limit on a non-LimitExceeded error"));
        }

        if (const JsonValue* limits = vector.find("limits"); limits != nullptr)
        {
            BINJSON2_CHECK_MSG(limits->isObject(), describe(all.invalid, vector, "limits is not an object"));
            BINJSON2_CHECK_MSG(hasOnlyKeys(*limits, limitKeys),
                               describe(all.invalid, vector, "unknown limit key"));
        }

        if (const JsonValue* registry = vector.find("registry"); registry != nullptr)
        {
            BINJSON2_CHECK_MSG(registry->isBool() && registry->asBool(),
                               describe(all.invalid, vector, "registry is not true"));
        }

        if (const JsonValue* expectKind = vector.find("expectKind"); expectKind != nullptr)
        {
            BINJSON2_CHECK_MSG(expectKind->isString() && expectKind->asString().size() == 4,
                               describe(all.invalid, vector, "expectKind is not a four-character code"));
        }

        if (const JsonValue* requireHmac = vector.find("requireHmac"); requireHmac != nullptr)
        {
            BINJSON2_CHECK_MSG(requireHmac->isBool(), describe(all.invalid, vector, "requireHmac is not a bool"));
        }

        if (const JsonValue* key = vector.find("hmacKey"); key != nullptr)
        {
            BINJSON2_CHECK_MSG(key->isString() && isLowerHex(key->asString()) && key->asString().size() == 64,
                               describe(all.invalid, vector, "hmacKey is not 32 bytes of hex"));
        }
    }
}

int main()
{
    return test_support::runAll();
}
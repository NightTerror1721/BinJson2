#include <binjson2/core/errors.hpp>

#include <internal/hex.hpp>

#include "support/conformance_cases.hpp"
#include "support/json.hpp"
#include "support/test_support.hpp"
#include "support/typed_value.hpp"
#include "support/vectors.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using binjson2::ErrorCode;
using binjson2::LimitKind;
using binjson2::codeName;
using binjson2::limitName;
using test_support::ContainerCase;
using test_support::InvalidCase;
using test_support::JsonValue;
using test_support::RootKind;
using test_support::TypedValue;
using test_support::TypedValueError;
using test_support::ValueCase;
using test_support::VectorSet;

struct AllCases final {
    VectorSet valuesSet;
    VectorSet containersSet;
    VectorSet invalidSet;
    std::vector<ValueCase> values;
    std::vector<ContainerCase> containers;
    std::vector<InvalidCase> invalid;
};

const AllCases& allCases()
{
    static const AllCases loaded = [] {
        AllCases all;
        all.valuesSet = test_support::loadVectorSet("values.json");
        all.containersSet = test_support::loadVectorSet("containers.json");
        all.invalidSet = test_support::loadVectorSet("invalid.json");
        all.values = test_support::loadValueCases(all.valuesSet);
        all.containers = test_support::loadContainerCases(all.containersSet);
        all.invalid = test_support::loadInvalidCases(all.invalidSet);
        return all;
    }();
    return loaded;
}

// Formatting must be canonical and parse back to an equal model. The formatted text is a
// failure detail only; parsing uses the same JSON reader the vector loader uses.
void checkRoundTrip(const TypedValue& value, const VectorSet& set, const std::string& label)
{
    std::string text;
    try
    {
        text = test_support::formatTypedValue(value);
    }
    catch (const std::exception& error)
    {
        BINJSON2_CHECK_MSG(false, label + ": formatting threw: " + error.what());
        return;
    }

    TypedValue reparsed;
    try
    {
        const JsonValue document = test_support::parseJson(text, label);
        reparsed = test_support::parseTypedValue(document, set, label);
    }
    catch (const std::exception& error)
    {
        BINJSON2_CHECK_MSG(false, label + ": re-parsing threw: " + error.what() + " | " + text);
        return;
    }

    BINJSON2_CHECK_MSG(reparsed == value, label + ": format/parse changed the value: " + text);
}

void checkRejected(const VectorSet& set, std::string_view notation, std::string_view name)
{
    try
    {
        const JsonValue document = test_support::parseJson(notation, name);
        const TypedValue value = test_support::parseTypedValue(document, set, name);
        (void)value;
        BINJSON2_CHECK_MSG(false, "notation was accepted: " + std::string{name});
    }
    catch (const TypedValueError& error)
    {
        BINJSON2_CHECK_MSG(std::string_view{error.what()}.find(name) != std::string_view::npos,
                           "the error does not name the case: " + std::string{name});
        BINJSON2_CHECK_MSG(!error.tag().empty(), "the error has no tag: " + std::string{name});
    }
    catch (const std::exception& error)
    {
        BINJSON2_CHECK_MSG(false, std::string{name} + ": wrong exception: " + error.what());
    }
}

[[nodiscard]] const JsonValue& findVector(const VectorSet& set, std::string_view name)
{
    for (const JsonValue& vector : set.vectors)
    {
        const JsonValue* vectorName = vector.find("name");
        if (vectorName != nullptr && vectorName->isString() && vectorName->asString() == name)
        {
            return vector;
        }
    }
    throw std::runtime_error{"missing vector \"" + std::string{name} + "\" in " + set.path};
}

} // namespace

BINJSON2_TEST(case_counts)
{
    const AllCases& all = allCases();

    std::printf("typed cases from %s\n", test_support::findVectorsDirectory().c_str());
    std::printf("typed cases: %zu values, %zu containers, %zu invalid\n", all.values.size(),
                all.containers.size(), all.invalid.size());

    BINJSON2_CHECK(all.values.size() == 55);
    BINJSON2_CHECK(all.containers.size() == 6);
    BINJSON2_CHECK(all.invalid.size() == 50);
}

BINJSON2_TEST(value_cases_parse_and_round_trip)
{
    const AllCases& all = allCases();
    BINJSON2_REQUIRE(all.values.size() == all.valuesSet.vectors.size());

    for (std::size_t index = 0; index < all.values.size(); ++index)
    {
        const ValueCase& testCase = all.values[index];
        const JsonValue& vector = all.valuesSet.vectors[index];

        BINJSON2_CHECK_MSG(!testCase.name.empty(), "a value case has no name");

        bool expectedIntern = false;
        if (const JsonValue* options = vector.find("options"); options != nullptr)
        {
            if (const JsonValue* intern = options->find("intern"); intern != nullptr)
            {
                BINJSON2_REQUIRE(intern->isBool());
                expectedIntern = intern->asBool();
            }
        }
        BINJSON2_CHECK_MSG(testCase.options.intern == expectedIntern,
                           testCase.name + ": writer option differs");

        checkRoundTrip(testCase.value, all.valuesSet, testCase.name);
    }
}

BINJSON2_TEST(container_cases_parse_and_round_trip)
{
    const AllCases& all = allCases();
    BINJSON2_REQUIRE(all.containers.size() == all.containersSet.vectors.size());

    for (std::size_t index = 0; index < all.containers.size(); ++index)
    {
        const ContainerCase& testCase = all.containers[index];
        const JsonValue& vector = all.containersSet.vectors[index];
        const std::string context = testCase.name;

        BINJSON2_CHECK_MSG(testCase.kind.size() == 4, context + ": kind is not four bytes");
        BINJSON2_CHECK_MSG(std::string_view{testCase.kind} == vector.at("kind").asString(),
                           context + ": kind differs");
        BINJSON2_CHECK_MSG(testCase.contentVersion ==
                               static_cast<std::uint32_t>(vector.at("contentVersion").asUInt64()),
                           context + ": contentVersion differs");
        BINJSON2_CHECK_MSG(testCase.flags ==
                               static_cast<std::uint8_t>(vector.at("flags").asUInt64()),
                           context + ": flags differ");
        BINJSON2_CHECK_MSG(testCase.input.size() == vector.at("hex").asString().size() / 2,
                           context + ": input bytes differ");
        BINJSON2_CHECK_MSG(testCase.value.has_value() != testCase.sections.has_value(),
                           context + ": expected exactly one of value and sections");

        if (testCase.value.has_value())
        {
            checkRoundTrip(*testCase.value, all.containersSet, testCase.name);
        }
        if (testCase.sections.has_value())
        {
            for (const auto& section : *testCase.sections)
            {
                checkRoundTrip(section.value, all.containersSet,
                               testCase.name + " section " + section.name);
            }
        }
    }
}

BINJSON2_TEST(invalid_cases_map_error_and_limit)
{
    const AllCases& all = allCases();
    BINJSON2_REQUIRE(all.invalid.size() == all.invalidSet.vectors.size());

    for (std::size_t index = 0; index < all.invalid.size(); ++index)
    {
        const InvalidCase& testCase = all.invalid[index];
        const JsonValue& vector = all.invalidSet.vectors[index];

        BINJSON2_CHECK_MSG(testCase.error != ErrorCode::None,
                           testCase.name + ": no error code was parsed");

        const JsonValue* error = vector.find("error");
        BINJSON2_REQUIRE(error != nullptr && error->isString());
        BINJSON2_CHECK_MSG(codeName(testCase.error) == error->asString(),
                           testCase.name + ": error code does not map back");

        const JsonValue* limit = vector.find("limit");
        if (limit != nullptr && limit->isString())
        {
            BINJSON2_CHECK_MSG(limitName(testCase.limit) == limit->asString(),
                               testCase.name + ": limit does not map back");
        }
        else
        {
            BINJSON2_CHECK_MSG(testCase.limit == LimitKind::None,
                               testCase.name + ": unexpected limit");
        }

        const JsonValue* root = vector.find("root");
        BINJSON2_REQUIRE(root != nullptr && root->isString());
        const RootKind expectedRoot =
            root->asString() == "container" ? RootKind::Container : RootKind::Value;
        BINJSON2_CHECK_MSG(testCase.root == expectedRoot, testCase.name + ": wrong root");

        const JsonValue* limits = vector.find("limits");
        if (limits == nullptr)
        {
            BINJSON2_CHECK_MSG(testCase.limits.empty(), testCase.name + ": unexpected limits");
        }
        else
        {
            BINJSON2_CHECK_MSG(testCase.limits.size() == limits->fields().size(),
                               testCase.name + ": limits count differs");
        }

        const JsonValue* registry = vector.find("registry");
        if (registry == nullptr)
        {
            BINJSON2_CHECK_MSG(!testCase.registry, testCase.name + ": unexpected registry flag");
        }
        else
        {
            BINJSON2_REQUIRE(registry->isBool());
            BINJSON2_CHECK_MSG(testCase.registry == registry->asBool(),
                               testCase.name + ": registry flag differs");
        }

        const JsonValue* expectKind = vector.find("expectKind");
        if (expectKind == nullptr)
        {
            BINJSON2_CHECK_MSG(testCase.expectKind.empty(), testCase.name + ": unexpected expectKind");
        }
        else
        {
            BINJSON2_REQUIRE(expectKind->isString());
            BINJSON2_CHECK_MSG(std::string_view{testCase.expectKind} == expectKind->asString(),
                               testCase.name + ": expectKind differs");
        }

        const JsonValue* requireHmac = vector.find("requireHmac");
        if (requireHmac == nullptr)
        {
            BINJSON2_CHECK_MSG(!testCase.requireHmac, testCase.name + ": unexpected requireHmac");
        }
        else
        {
            BINJSON2_REQUIRE(requireHmac->isBool());
            BINJSON2_CHECK_MSG(testCase.requireHmac == requireHmac->asBool(),
                               testCase.name + ": requireHmac differs");
        }

        const JsonValue* hmacKey = vector.find("hmacKey");
        BINJSON2_CHECK_MSG(testCase.hmacKey.has_value() == (hmacKey != nullptr),
                           testCase.name + ": hmacKey presence differs");
    }
}

// Guid byte order is spec/FORMAT.md section 8: the 16 bytes of .NET Guid.TryWriteBytes. The
// expectation is derived from the vector, not restated: its `hex` is the 0x12 tag followed by
// those 16 bytes, and its `value` carries the canonical text.
BINJSON2_TEST(guid_uses_the_dotnet_byte_order)
{
    const AllCases& all = allCases();
    const JsonValue& vector = findVector(all.valuesSet, "guid");

    const JsonValue* valueNode = vector.find("value");
    BINJSON2_REQUIRE(valueNode != nullptr && valueNode->isArray());
    BINJSON2_REQUIRE(valueNode->items().size() == 2);
    BINJSON2_REQUIRE(valueNode->items()[1].isString());
    const std::string canonical{valueNode->items()[1].asString()};

    const JsonValue* hex = vector.find("hex");
    BINJSON2_REQUIRE(hex != nullptr && hex->isString());
    const auto decoded = binjson2::detail::decodeHex(hex->asString());
    BINJSON2_REQUIRE(decoded.has_value());
    BINJSON2_REQUIRE_MSG(decoded->size() == 17, "a guid value is the 12 tag plus 16 bytes");
    BINJSON2_REQUIRE((*decoded)[0] == 0x12);
    const std::vector<std::uint8_t> expected{decoded->begin() + 1, decoded->end()};

    const TypedValue value = test_support::parseTypedValue(*valueNode, all.valuesSet, "guid");
    BINJSON2_CHECK(value.kind() == TypedValue::Kind::Guid);
    BINJSON2_CHECK(value.bytes() == expected);

    const std::string formatted = test_support::formatTypedValue(value);
    BINJSON2_CHECK_MSG(formatted == "[\"guid\",\"" + canonical + "\"]",
                       "the formatter does not reverse the .NET byte order");

    const JsonValue reparsedDocument = test_support::parseJson(formatted, "guid");
    BINJSON2_CHECK(test_support::parseTypedValue(reparsedDocument, all.valuesSet, "guid") == value);
}

BINJSON2_TEST(float_numbers_round_to_the_target_width)
{
    const AllCases& all = allCases();

    struct Case final {
        const char* notation;
        bool is32;
        std::uint64_t expectedBits;
    };

    // 0.1 does not survive a round trip through text; the expected bits are the IEEE nearest
    // values that Python struct.pack('<f'/ '<d', 0.1) produces.
    constexpr Case Cases[] = {
        {R"(["f32", 0.1])", true, 0x3DCCCCCDULL},
        {R"(["f32", 1.5])", true, 0x3FC00000ULL},
        {R"(["f32", -0.0])", true, 0x80000000ULL},
        {R"(["f32", 3])", true, 0x40400000ULL},
        {R"(["f32", "0000c07f"])", true, 0x7FC00000ULL},
        {R"(["f32", 3.402823466385289e+38])", true, 0x7F7FFFFFULL},
        {R"(["f32", -3.402823466385289e+38])", true, 0xFF7FFFFFULL},
        {R"(["f64", 0.1])", false, 0x3FB999999999999AULL},
        {R"(["f64", "9a9999999999b93f"])", false, 0x3FB999999999999AULL},
        {R"(["f64", -0.0])", false, 0x8000000000000000ULL},
    };

    for (const Case& testCase : Cases)
    {
        const JsonValue document = test_support::parseJson(testCase.notation, "float_parsing");
        const TypedValue value =
            test_support::parseTypedValue(document, all.valuesSet, "float_parsing");
        const std::uint64_t bits =
            testCase.is32 ? static_cast<std::uint64_t>(value.float32Bits()) : value.float64Bits();
        BINJSON2_CHECK_MSG(bits == testCase.expectedBits, std::string{"wrong bits: "} + testCase.notation);
    }
}

// Struct/block float fields use the same little-endian hex form as top-level f32/f64 when the
// JSON number form cannot represent the value. NaN and infinities therefore survive the
// notation round trip with their exact bits (registry type 3, fields i and j).
BINJSON2_TEST(struct_float_fields_keep_non_finite_bits)
{
    const AllCases& all = allCases();

    struct Case final {
        const char* name;
        const char* notation;
        const char* float32Hex;
        const char* float64Hex;
        std::uint32_t float32Bits;
        std::uint64_t float64Bits;
    };

    constexpr Case Cases[] = {
        {"struct_nan",
         R"(["struct", 3, {"a": -1, "b": 255, "c": -2, "d": 65535, "e": -3, "f": 4294967295, "g": -4, "h": 18446744073709551615, "i": "0100c07f", "j": "000000000000f87f", "k": true}])",
         "0100c07f", "000000000000f87f", 0x7FC00001U, 0x7FF8000000000000ULL},
        {"struct_infinity",
         R"(["struct", 3, {"a": 0, "b": 0, "c": 0, "d": 0, "e": 0, "f": 0, "g": 0, "h": 0, "i": "0000807f", "j": "000000000000f0ff", "k": false}])",
         "0000807f", "000000000000f0ff", 0x7F800000U, 0xFFF0000000000000ULL},
    };

    for (const Case& testCase : Cases)
    {
        const JsonValue document = test_support::parseJson(testCase.notation, testCase.name);
        const TypedValue value =
            test_support::parseTypedValue(document, all.valuesSet, testCase.name);

        BINJSON2_REQUIRE_MSG(value.kind() == TypedValue::Kind::Struct,
                             std::string{testCase.name} + ": not a struct");
        BINJSON2_REQUIRE_MSG(value.elements().size() == 11,
                             std::string{testCase.name} + ": wrong field count");
        BINJSON2_CHECK_MSG(value.elements()[8].float32Bits() == testCase.float32Bits,
                           std::string{testCase.name} + ": float32 bits differ");
        BINJSON2_CHECK_MSG(value.elements()[9].float64Bits() == testCase.float64Bits,
                           std::string{testCase.name} + ": float64 bits differ");

        const std::string text = test_support::formatTypedValue(value);
        BINJSON2_CHECK_MSG(text.find(std::string{"\""} + testCase.float32Hex + "\"") !=
                               std::string::npos,
                           std::string{testCase.name} + ": float32 is not formatted as hex");
        BINJSON2_CHECK_MSG(text.find(std::string{"\""} + testCase.float64Hex + "\"") !=
                               std::string::npos,
                           std::string{testCase.name} + ": float64 is not formatted as hex");

        checkRoundTrip(value, all.valuesSet, testCase.name);
    }
}

// The validators must reject malformed notation instead of silently accepting it, so the
// format -> parse test above cannot pass by accident.
BINJSON2_TEST(malformed_notation_is_rejected)
{
    const AllCases& all = allCases();

    struct Case final {
        const char* name;
        const char* notation;
    };

    constexpr Case Cases[] = {
        {"int_above_uint64", R"(["int", 18446744073709551616])"},
        {"int_below_int64", R"(["int", -9223372036854775809])"},
        {"int_fraction", R"(["int", 1.5])"},
        {"f32_short_hex", R"(["f32", "0000c0"])"},
        {"f32_bad_hex", R"(["f32", "zzzzc07f"])"},
        {"f32_overflow", R"(["f32", 3.4028235677973366e+38])"},
        {"f32_negative_overflow", R"(["f32", -3.4028235677973366e+38])"},
        {"f32_huge", R"(["f32", 1e39])"},
        {"f64_short_hex", R"(["f64", "00"])"},
        {"duplicate_key", R"(["obj", [["a", ["null"]], ["a", ["null"]]]])"},
        {"unknown_struct_type", R"(["struct", 99, {}])"},
        {"struct_missing_field", R"(["struct", 1, {"x": 1.5, "y": -2.0}])"},
        {"struct_wrong_order", R"(["struct", 1, {"z": 0.25, "x": 1.5, "y": -2.0}])"},
        {"struct_extra_field", R"(["struct", 1, {"x": 1.5, "y": -2.0, "z": 0.25, "w": 0.0}])"},
        {"struct_range", R"(["struct", 2, {"flags": 256, "kind": 0, "level": 0, "score": 0, "time_ms": 0}])"},
        {"struct_negative_unsigned", R"(["struct", 2, {"flags": -1, "kind": 0, "level": 0, "score": 0, "time_ms": 0}])"},
        {"struct_bool_is_not_bool", R"(["struct", 3, {"a": -1, "b": 255, "c": -2, "d": 65535, "e": -3, "f": 4294967295, "g": -4, "h": 18446744073709551615, "i": 1.5, "j": -2.5, "k": 1}])"},
        {"struct_short_float_hex", R"(["struct", 1, {"x": "0000c0", "y": -2.0, "z": 0.25}])"},
        {"struct_bad_float_hex", R"(["struct", 1, {"x": "zzzzc03f", "y": -2.0, "z": 0.25}])"},
        {"struct_short_double_hex", R"(["struct", 3, {"a": 0, "b": 0, "c": 0, "d": 0, "e": 0, "f": 0, "g": 0, "h": 0, "i": 0.0, "j": "00", "k": false}])"},
        {"block_missing_field", R"(["block", 2, [{"flags": 5}]])"},
        {"block_not_an_array", R"(["block", 2, {}])"},
        {"tarr_bad_type", R"(["tarr", "bogus", []])"},
        {"tarr_bad_bool", R"(["tarr", "bool", [1]])"},
        {"tarr_short_float_hex", R"(["tarr", "float32", ["00"]])"},
        {"tarr_bad_guid", R"(["tarr", "guid", ["nope"]])"},
        {"unknown_extension", R"(["ext", 41, ""])"},
        {"ext_odd_hex", R"(["ext", 40, "deadbee"])"},
        {"guid_short", R"(["guid", "00112233-4455-6677-8899-aabbccddeef"])"},
        {"guid_no_dashes", R"(["guid", "00112233445566778899aabbccddeeff"])"},
        {"guid_bad_digit", R"(["guid", "00112233-4455-6677-8899-aabbccddeezz"])"},
        {"time_above_int64", R"(["time", 9223372036854775808])"},
        {"null_with_operand", R"(["null", true])"},
        {"bool_not_bool", R"(["bool", 1])"},
        {"str_missing_operand", R"(["str"])"},
        {"bin_odd_hex", R"(["bin", "0"])"},
        {"unknown_tag", R"(["bogus"])"},
        {"empty_array", R"([])"},
        {"not_an_array", R"("null")"},
    };

    for (const Case& testCase : Cases)
    {
        checkRejected(all.valuesSet, testCase.notation, testCase.name);
    }
}

int main()
{
    return test_support::runAll();
}

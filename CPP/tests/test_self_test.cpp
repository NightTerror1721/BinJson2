// The embedded self-test (spec/vectors, PORT-013b, ADR 0016).
//
// Two halves, like the C# SelfTestTests: the report of `runSelfTest` (the embedded vectors
// through this build, with and without a game registry, and the report's own failure path) and
// a freshness check that re-reads spec/vectors and compares the generated arrays, so a stale
// `self_test_vectors.hpp` fails here instead of passing silently.

#include <binjson2/diagnostics/self_test.hpp>
#include <binjson2/diagnostics/self_test_vectors.hpp>
#include <binjson2/types/field_type.hpp>
#include <binjson2/types/registry.hpp>
#include <binjson2/types/struct_layout.hpp>

#include <binjson2/version.hpp>

#include <internal/hex.hpp>

#include "support/conformance_cases.hpp"
#include "support/test_support.hpp"
#include "support/typed_value.hpp"
#include "support/vectors.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using binjson2::Byte;
using binjson2::ByteVector;
using binjson2::ErrorCode;
using binjson2::FieldType;
using binjson2::Float32;
using binjson2::Int32;
using binjson2::LimitKind;
using binjson2::RegisteredKind;
using binjson2::RegisteredType;
using binjson2::SelfTestReport;
using binjson2::Size;
using binjson2::String;
using binjson2::StringView;
using binjson2::StructLayout;
using binjson2::TypeRegistry;
using binjson2::UInt8;
using binjson2::UInt16;
using test_support::ContainerCase;
using test_support::ContainerSection;
using test_support::InvalidCase;
using test_support::LimitOverride;
using test_support::RootKind;
using test_support::ValueCase;
using test_support::VectorSet;
using test_support::VectorType;

// A game registry's structs: the same shapes as the vector registry, bound to C++ types.
struct Vec3 final {
    Float32 x;
    Float32 y;
    Float32 z;
};

#pragma pack(push, 1)
struct TestRecord final {
    UInt8 flags;
    binjson2::Int8 kind;
    UInt16 level;
    Int32 score;
    binjson2::UInt32 timeMs;
};
#pragma pack(pop)

static_assert(sizeof(Vec3) == 12, "Vec3 must be a 12-byte packed record");
static_assert(sizeof(TestRecord) == 12, "TestRecord must be a 12-byte packed record");

// The expected container summary the generator embeds (the C# SelfTest.Summary shape). The
// values come from spec/vectors through the typed-notation oracle, never from a pasted byte.
[[nodiscard]] std::string expectedSummary(const ContainerCase& testCase, const VectorSet& set)
{
    constexpr char Digits[] = "0123456789abcdef";

    std::string text;
    for (const char character : testCase.kind)
    {
        const auto byte = static_cast<unsigned char>(character);
        text.push_back(Digits[byte >> 4]);
        text.push_back(Digits[byte & 0x0F]);
    }
    text.push_back('|');
    text += std::to_string(testCase.contentVersion);
    text.push_back('|');
    text += std::to_string(static_cast<unsigned int>(testCase.flags));
    text.push_back('|');

    if (testCase.value.has_value())
    {
        text += test_support::formatCanonicalText(*testCase.value, set);
        return text;
    }
    if (testCase.sections.has_value())
    {
        bool first = true;
        for (const ContainerSection& section : *testCase.sections)
        {
            if (!first)
            {
                text.push_back(';');
            }
            first = false;
            text += section.name;
            text.push_back(':');
            text += std::to_string(section.version);
            text.push_back('=');
            text += test_support::formatCanonicalText(section.value, set);
        }
    }
    return text;
}

// The bare values of a case's `hmacKey`, or an empty vector when it has none.
[[nodiscard]] std::vector<std::uint8_t> keyBytesOf(const ContainerCase& testCase)
{
    return testCase.hmacKey.value_or(std::vector<std::uint8_t>{});
}

[[nodiscard]] std::vector<std::uint8_t> keyBytesOf(const InvalidCase& testCase)
{
    return testCase.hmacKey.value_or(std::vector<std::uint8_t>{});
}

// The `preset` of an invalid container, or an empty string for the default limits.
[[nodiscard]] std::string presetOf(const InvalidCase& testCase)
{
    for (const LimitOverride& entry : testCase.limits)
    {
        if (entry.preset.has_value())
        {
            return *entry.preset;
        }
    }
    return {};
}

[[nodiscard]] Int32 limitOf(const InvalidCase& testCase, std::string_view name, Int32 preset)
{
    for (const LimitOverride& entry : testCase.limits)
    {
        if (entry.name == name && entry.value.has_value())
        {
            return static_cast<Int32>(*entry.value);
        }
    }
    return preset;
}

// ---------------------------------------------------------------------------- the self-test

BINJSON2_TEST(self_test_passes)
{
    const SelfTestReport report = binjson2::runSelfTest();
    const String summary = report.summary();
    std::printf("%s\n", summary.c_str());

    BINJSON2_CHECK_MSG(report.passed(), summary);
    BINJSON2_CHECK_MSG(report.failures().empty(), summary);
    // The C# SelfTestTests bound: 55 values x 6 checks + 27 invalid + 6 typed + 6 containers +
    // 23 invalid containers + the platform and the round trip.
    BINJSON2_CHECK(report.checks() > 230);
    const String version{binjson2::LibraryVersion.data(), binjson2::LibraryVersion.size()};
    BINJSON2_CHECK(summary.rfind("BinJson2 " + version + " self-test: ", 0) == 0);
    BINJSON2_CHECK(summary.find(" checks passed") != String::npos);
}

BINJSON2_TEST(self_test_with_game_types)
{
    const SelfTestReport base = binjson2::runSelfTest();
    BINJSON2_REQUIRE_MSG(base.passed(), base.summary());

    TypeRegistry gameTypes;
    gameTypes.registerStruct<Vec3>(
        100, "vec3",
        StructLayout::create({{"x", FieldType::Float32},
                              {"y", FieldType::Float32},
                              {"z", FieldType::Float32}}));
    gameTypes.registerStruct<TestRecord>(
        101, "player",
        StructLayout::create({{"flags", FieldType::UInt8},
                              {"kind", FieldType::Int8},
                              {"level", FieldType::UInt16},
                              {"score", FieldType::Int32},
                              {"time_ms", FieldType::UInt32}}));
    gameTypes.seal();

    const SelfTestReport withGame = binjson2::runSelfTest(&gameTypes);
    const String summary = withGame.summary();
    std::printf("%s\n", summary.c_str());

    BINJSON2_CHECK_MSG(withGame.passed(), summary);
    BINJSON2_CHECK(withGame.checks() == base.checks() + 2);

    // Extensions are skipped by the game-type pass, so an extension-only registry adds no check.
    TypeRegistry extensionOnly;
    extensionOnly.registerExtension(102, "tag_only");
    extensionOnly.seal();
    const SelfTestReport withExtension = binjson2::runSelfTest(&extensionOnly);
    BINJSON2_CHECK_MSG(withExtension.passed(), withExtension.summary());
    BINJSON2_CHECK(withExtension.checks() == base.checks());
}

BINJSON2_TEST(self_test_report_failure_path)
{
    // A run never aborts on a failure; the report carries it. The public constructor is the
    // same shape the run builds, so the failure path is exercised without a broken library.
    const SelfTestReport clean;
    BINJSON2_CHECK(clean.passed());
    BINJSON2_CHECK(clean.checks() == 0);
    BINJSON2_CHECK(clean.failures().empty());
    const String version{binjson2::LibraryVersion.data(), binjson2::LibraryVersion.size()};
    BINJSON2_CHECK(clean.summary() == "BinJson2 " + version + " self-test: 0/0 checks passed");

    std::vector<String> failures;
    failures.push_back("a: first");
    failures.push_back("b: second");
    const SelfTestReport report{3, failures};
    BINJSON2_CHECK(!report.passed());
    BINJSON2_CHECK(report.checks() == 3);
    BINJSON2_CHECK(report.failures().size() == 2);

    const String summary = report.summary();
    BINJSON2_CHECK(summary.rfind("BinJson2 " + version + " self-test: 1/3 checks passed", 0) == 0);
    BINJSON2_CHECK(summary.find("FAIL a: first") != String::npos);
    BINJSON2_CHECK(summary.find("FAIL b: second") != String::npos);

    // The C# summary prints the first ten failures, then the rest as a count with U+2026.
    std::vector<String> many;
    for (int index = 0; index < 11; ++index)
    {
        many.push_back("v: " + std::to_string(index));
    }
    const SelfTestReport truncated{20, many};
    const String text = truncated.summary();
    BINJSON2_CHECK(text.find("FAIL v: 9") != String::npos);
    BINJSON2_CHECK(text.find("FAIL v: 10") == String::npos);
    BINJSON2_CHECK(text.find("\xE2\x80\xA6 and 1 more") != String::npos);
}

// ---------------------------------------------------------------------------- freshness

BINJSON2_TEST(self_test_embedded_values_match_the_files)
{
    const VectorSet set = test_support::loadVectorSet("values.json");
    const std::vector<ValueCase> cases = test_support::loadValueCases(set);
    const std::span<const binjson2::selftest::ValueVector> vectors =
        binjson2::selftest::values();

    BINJSON2_CHECK_MSG(vectors.size() == cases.size(),
                       "run python tools/gen_selftest_cpp.py");
    BINJSON2_REQUIRE(vectors.size() == cases.size());

    Size matched = 0;
    for (Size index = 0; index < cases.size(); ++index)
    {
        const ValueCase& testCase = cases[index];
        const binjson2::selftest::ValueVector& embedded = vectors[index];
        const std::optional<ByteVector> bytes = binjson2::detail::decodeHex(embedded.hex);

        const bool ok = StringView{embedded.name} == StringView{testCase.name} &&
                        bytes.has_value() && *bytes == testCase.expected &&
                        embedded.intern == testCase.options.intern &&
                        StringView{embedded.canonical} ==
                            StringView{test_support::formatCanonicalText(testCase.value, set)};
        if (ok)
        {
            ++matched;
        }
        else
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": embedded value vector is stale");
        }
    }
    BINJSON2_CHECK(matched == cases.size());
}

BINJSON2_TEST(self_test_embedded_invalid_match_the_files)
{
    const VectorSet set = test_support::loadVectorSet("invalid.json");
    const std::vector<InvalidCase> cases = test_support::loadInvalidCases(set);

    std::vector<const InvalidCase*> valueRoot;
    std::vector<const InvalidCase*> containerRoot;
    for (const InvalidCase& testCase : cases)
    {
        (testCase.root == RootKind::Value ? valueRoot : containerRoot).push_back(&testCase);
    }

    const std::span<const binjson2::selftest::InvalidVector> values =
        binjson2::selftest::invalid();
    BINJSON2_CHECK_MSG(values.size() == valueRoot.size(),
                       "run python tools/gen_selftest_cpp.py");
    BINJSON2_REQUIRE(values.size() == valueRoot.size());

    Size matched = 0;
    for (Size index = 0; index < valueRoot.size(); ++index)
    {
        const InvalidCase& testCase = *valueRoot[index];
        const binjson2::selftest::InvalidVector& embedded = values[index];
        const std::optional<ByteVector> bytes = binjson2::detail::decodeHex(embedded.hex);

        const bool ok = StringView{embedded.name} == StringView{testCase.name} &&
                        bytes.has_value() && *bytes == testCase.input &&
                        embedded.error == testCase.error && embedded.limit == testCase.limit &&
                        embedded.maxDepth == limitOf(testCase, "maxDepth", 0) &&
                        embedded.maxStringBytes == limitOf(testCase, "maxStringBytes", -1) &&
                        embedded.maxContainerCount ==
                            limitOf(testCase, "maxContainerCount", -1) &&
                        embedded.registry == testCase.registry;
        if (ok)
        {
            ++matched;
        }
        else
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": embedded invalid vector is stale");
        }
    }
    BINJSON2_CHECK(matched == valueRoot.size());

    const std::span<const binjson2::selftest::InvalidContainerVector> containers =
        binjson2::selftest::invalidContainers();
    BINJSON2_CHECK_MSG(containers.size() == containerRoot.size(),
                       "run python tools/gen_selftest_cpp.py");
    BINJSON2_REQUIRE(containers.size() == containerRoot.size());

    Size containersMatched = 0;
    for (Size index = 0; index < containerRoot.size(); ++index)
    {
        const InvalidCase& testCase = *containerRoot[index];
        const binjson2::selftest::InvalidContainerVector& embedded = containers[index];
        const std::optional<ByteVector> bytes = binjson2::detail::decodeHex(embedded.hex);
        const std::optional<ByteVector> key = binjson2::detail::decodeHex(embedded.keyHex);

        const bool ok = StringView{embedded.name} == StringView{testCase.name} &&
                        bytes.has_value() && *bytes == testCase.input &&
                        embedded.error == testCase.error && embedded.limit == testCase.limit &&
                        key.has_value() && *key == keyBytesOf(testCase) &&
                        StringView{embedded.expectKind} == StringView{testCase.expectKind} &&
                        StringView{embedded.preset} == StringView{presetOf(testCase)};
        if (ok)
        {
            ++containersMatched;
        }
        else
        {
            BINJSON2_CHECK_MSG(false,
                               testCase.name + ": embedded invalid container is stale");
        }
    }
    BINJSON2_CHECK(containersMatched == containerRoot.size());
}

BINJSON2_TEST(self_test_embedded_containers_match_the_files)
{
    const VectorSet set = test_support::loadVectorSet("containers.json");
    const std::vector<ContainerCase> cases = test_support::loadContainerCases(set);
    const std::span<const binjson2::selftest::ContainerVector> vectors =
        binjson2::selftest::containers();

    BINJSON2_CHECK_MSG(vectors.size() == cases.size(),
                       "run python tools/gen_selftest_cpp.py");
    BINJSON2_REQUIRE(vectors.size() == cases.size());

    Size matched = 0;
    for (Size index = 0; index < cases.size(); ++index)
    {
        const ContainerCase& testCase = cases[index];
        const binjson2::selftest::ContainerVector& embedded = vectors[index];
        const std::optional<ByteVector> bytes = binjson2::detail::decodeHex(embedded.hex);
        const std::optional<ByteVector> key = binjson2::detail::decodeHex(embedded.keyHex);

        const bool ok = StringView{embedded.name} == StringView{testCase.name} &&
                        bytes.has_value() && *bytes == testCase.input &&
                        key.has_value() && *key == keyBytesOf(testCase) &&
                        StringView{embedded.summary} ==
                            StringView{expectedSummary(testCase, set)};
        if (ok)
        {
            ++matched;
        }
        else
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": embedded container vector is stale");
        }
    }
    BINJSON2_CHECK(matched == cases.size());
}

BINJSON2_TEST(self_test_embedded_registry_matches_the_files)
{
    const VectorSet set = test_support::loadVectorSet("values.json");

    TypeRegistry registry;
    binjson2::selftest::registerTypes(registry);

    BINJSON2_CHECK(registry.size() == set.registry.size() + set.extensions.size());
    BINJSON2_CHECK(registry.size() == 4);

    Size expectedFields = 0;
    for (const VectorType& expected : set.registry)
    {
        expectedFields += expected.fields.size();
    }

    Size structFields = 0;
    for (const VectorType& expected : set.registry)
    {
        const RegisteredType* const type = registry.findStruct(expected.id);
        BINJSON2_REQUIRE_MSG(type != nullptr, expected.name + ": no embedded struct");
        BINJSON2_CHECK(type->kind() == RegisteredKind::Struct);
        BINJSON2_CHECK(type->name() == StringView{expected.name});
        BINJSON2_CHECK(type->size() == test_support::recordSize(expected));
        BINJSON2_CHECK(type->layout().fieldCount() == expected.fields.size());
        if (type->layout().fieldCount() != expected.fields.size())
        {
            continue;
        }
        for (Size index = 0; index < expected.fields.size(); ++index)
        {
            const test_support::VectorField& field = expected.fields[index];
            BINJSON2_CHECK(type->layout().field(index).name == StringView{field.name});
            BINJSON2_CHECK(binjson2::fieldTypeName(type->layout().field(index).type) ==
                           StringView{field.type});
            ++structFields;
        }
    }
    BINJSON2_CHECK(structFields == expectedFields);

    Size extensions = 0;
    for (const auto& [id, name] : set.extensions)
    {
        const RegisteredType* const type = registry.findExtension(id);
        BINJSON2_REQUIRE_MSG(type != nullptr, name + ": no embedded extension");
        BINJSON2_CHECK(type->kind() == RegisteredKind::Extension);
        BINJSON2_CHECK(type->name() == StringView{name});
        ++extensions;
    }
    BINJSON2_CHECK(extensions == set.extensions.size());
}

} // namespace

int main()
{
    return test_support::runAll();
}

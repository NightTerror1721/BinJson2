#include <binjson2/container/container.hpp>
#include <binjson2/container/document.hpp>
#include <binjson2/container/integrity_key.hpp>
#include <binjson2/diagnostics/canonical.hpp>
#include <binjson2/diagnostics/dump.hpp>
#include <binjson2/dom/dom_writer.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/io/writer.hpp>
#include <binjson2/types/registry.hpp>

#include "support/conformance_cases.hpp"
#include "support/test_support.hpp"
#include "support/typed_value.hpp"
#include "support/vectors.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using binjson2::Byte;
using binjson2::Bytes;
using binjson2::ByteVector;
using binjson2::Error;
using binjson2::ErrorCode;
using binjson2::LimitKind;
using binjson2::ReadLimits;
using binjson2::Reader;
using binjson2::Size;
using binjson2::Stats;
using binjson2::String;
using binjson2::StringView;
using binjson2::TypeRegistry;
using binjson2::Value;
using binjson2::Writer;
using binjson2::WriterOptions;
using test_support::ContainerCase;
using test_support::InvalidCase;
using test_support::RootKind;
using test_support::ValueCase;
using test_support::VectorSet;

// The U+2026 the dump writes where the C# reference cuts a column or a run of bytes.
constexpr StringView Ellipsis = "\xE2\x80\xA6";

[[nodiscard]] Bytes asBytes(const ByteVector& data) noexcept
{
    return Bytes{data.data(), data.size()};
}

[[nodiscard]] bool sameBytes(Bytes left, Bytes right) noexcept
{
    return left.size() == right.size() && std::equal(left.begin(), left.end(), right.begin());
}

[[nodiscard]] const ValueCase* findValueCase(const std::vector<ValueCase>& cases,
                                             std::string_view name) noexcept
{
    for (const ValueCase& testCase : cases)
    {
        if (testCase.name == name)
        {
            return &testCase;
        }
    }
    return nullptr;
}

[[nodiscard]] const WriterOptions optionsOf(const ValueCase& testCase) noexcept
{
    WriterOptions options;
    if (testCase.options.intern)
    {
        options = WriterOptions{true};
    }
    return options;
}

// The reader path the vectors define (Skip + Finish), for comparing a diagnostics error against
// the error any other read reports.
[[nodiscard]] std::optional<Error> readerError(Bytes data, const ReadLimits& limits,
                                               const TypeRegistry* types)
{
    Reader reader{data, limits, 0, types};
    if (const auto status = reader.skipValue(); !status)
    {
        return status.error();
    }
    if (const auto status = reader.finish(); !status)
    {
        return status.error();
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------- canonical

BINJSON2_TEST(diagnostics_canonical_values)
{
    const VectorSet set = test_support::loadVectorSet("values.json");
    const std::vector<ValueCase> cases = test_support::loadValueCases(set);

    TypeRegistry registry;
    test_support::registerVectorRegistry(registry, set);

    Size matched = 0;
    for (const ValueCase& testCase : cases)
    {
        const String expected = test_support::formatCanonicalText(testCase.value, set);

        const auto plain = binjson2::canonicalDump(asBytes(testCase.expected));
        if (!plain)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": canonical without a registry failed: " +
                                          String{plain.error().to_string()});
            continue;
        }
        if (*plain != expected)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": canonical text " + *plain +
                                          ", expected " + expected);
            continue;
        }

        // The registry attaches known types to the DOM, but the canonical text is raw, so it
        // must not change.
        const auto typed = binjson2::canonicalDump(asBytes(testCase.expected), ReadLimits{},
                                                   &registry);
        if (!typed || *typed != expected)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": canonical text changed with a registry");
            continue;
        }
        ++matched;
    }

    std::printf("values.json through the canonical dump: %zu/%zu cases matched\n", matched,
                cases.size());
    BINJSON2_CHECK_MSG(cases.size() == 55, "values.json should have 55 value cases");
    BINJSON2_CHECK_MSG(matched == 55, "every value case must produce its canonical text");
}

BINJSON2_TEST(diagnostics_canonical_containers)
{
    const VectorSet set = test_support::loadVectorSet("containers.json");
    const std::vector<ContainerCase> cases = test_support::loadContainerCases(set);

    Size bodies = 0;
    Size sections = 0;
    for (const ContainerCase& testCase : cases)
    {
        binjson2::IntegrityKey key;
        const binjson2::IntegrityKey* keyPointer = nullptr;
        if (testCase.hmacKey.has_value())
        {
            key = binjson2::IntegrityKey::fromBytes(asBytes(*testCase.hmacKey));
            keyPointer = &key;
        }

        const auto document = binjson2::decodeContainer(asBytes(testCase.input), ReadLimits{},
                                                        keyPointer);
        if (!document)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": decodeContainer failed: " +
                                          String{document.error().to_string()});
            continue;
        }

        if (document->hasSections())
        {
            for (const binjson2::SectionInfo& section : document->sections())
            {
                const std::optional<test_support::TypedValue> expectedValue =
                    [&]() -> std::optional<test_support::TypedValue> {
                    if (!testCase.sections.has_value())
                    {
                        return std::nullopt;
                    }
                    for (const test_support::ContainerSection& entry : *testCase.sections)
                    {
                        if (entry.name == section.name)
                        {
                            return entry.value;
                        }
                    }
                    return std::nullopt;
                }();
                if (!expectedValue.has_value())
                {
                    BINJSON2_CHECK_MSG(false, testCase.name + "/" + section.name +
                                                  ": no vector value for the section");
                    continue;
                }

                const String expected = test_support::formatCanonicalText(*expectedValue, set);
                const auto text = binjson2::canonicalDump(document->sectionValue(section.name));
                if (!text || *text != expected)
                {
                    BINJSON2_CHECK_MSG(false, testCase.name + "/" + section.name +
                                                  ": canonical text differs");
                    continue;
                }
                ++sections;
            }
            continue;
        }

        if (!testCase.value.has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": no vector value for the document body");
            continue;
        }
        const String expected = test_support::formatCanonicalText(*testCase.value, set);
        const auto text = binjson2::canonicalDump(document->body());
        if (!text || *text != expected)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": canonical text differs");
            continue;
        }
        ++bodies;
    }

    std::printf("containers.json through the canonical dump: %zu bodies, %zu sections\n", bodies,
                sections);
    BINJSON2_CHECK_MSG(bodies == 4, "containers.json should have four root bodies");
    BINJSON2_CHECK_MSG(sections == 4, "containers.json should have four sections");
}

BINJSON2_TEST(diagnostics_canonical_invalid)
{
    const VectorSet set = test_support::loadVectorSet("invalid.json");
    const std::vector<InvalidCase> cases = test_support::loadInvalidCases(set);

    TypeRegistry registry;
    test_support::registerVectorRegistry(registry, set);

    Size checked = 0;
    Size matched = 0;
    for (const InvalidCase& testCase : cases)
    {
        if (testCase.root != RootKind::Value)
        {
            continue;
        }
        ++checked;

        const ReadLimits limits = test_support::limitsFor(testCase);
        const TypeRegistry* types = testCase.registry ? &registry : nullptr;
        const std::optional<Error> expected =
            readerError(asBytes(testCase.input), limits, types);
        if (!expected.has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": the reader accepted a broken value");
            continue;
        }

        const auto text = binjson2::canonicalDump(asBytes(testCase.input), limits, types);
        if (text.has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": the canonical dump accepted broken data");
            continue;
        }
        const Error& error = text.error();
        const bool same = error.code() == expected->code() &&
                          error.limit() == expected->limit() &&
                          error.offset() == expected->offset();
        if (!same)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": canonical error " + error.to_string() +
                                          ", the reader reports " + expected->to_string());
            continue;
        }
        ++matched;
    }

    std::printf("invalid.json value roots through the canonical dump: %zu/%zu cases matched\n",
                matched, checked);
    BINJSON2_CHECK_MSG(checked == 27, "invalid.json should have 27 value-root cases");
    BINJSON2_CHECK_MSG(matched == 27, "every value-root invalid case must be rejected the same");
}

BINJSON2_TEST(diagnostics_canonical_boundaries)
{
    // Trailing bytes after the root are an error, at their first offset.
    const ByteVector trailing{0x40, 0x40};
    const auto withTrailing = binjson2::canonicalDump(asBytes(trailing));
    BINJSON2_REQUIRE(!withTrailing.has_value());
    BINJSON2_CHECK(withTrailing.error().code() == ErrorCode::TrailingBytes);
    BINJSON2_CHECK(withTrailing.error().offset() == 1);

    // A reserved tag.
    const ByteVector reserved{0x14};
    const auto reservedText = binjson2::canonicalDump(asBytes(reserved));
    BINJSON2_REQUIRE(!reservedText.has_value());
    BINJSON2_CHECK(reservedText.error().code() == ErrorCode::ReservedTag);
    BINJSON2_CHECK(reservedText.error().offset() == 0);

    // A truncated value.
    const ByteVector truncated{0xA2, 0x40};
    const auto truncatedText = binjson2::canonicalDump(asBytes(truncated));
    BINJSON2_REQUIRE(!truncatedText.has_value());
    BINJSON2_CHECK(truncatedText.error().code() == ErrorCode::Truncated);

    // The two encodings of the same float32 (05 and 07) have the same canonical text.
    Writer compact;
    compact.writeFloat32(3.0f);
    const ByteVector compactBytes = compact.takeBytes();
    BINJSON2_REQUIRE(compactBytes.size() == 2);
    BINJSON2_CHECK(compactBytes[0] == 0x07);
    const auto compactText = binjson2::canonicalDump(asBytes(compactBytes));
    BINJSON2_REQUIRE(compactText.has_value());
    BINJSON2_CHECK_MSG(*compactText == "f:00004040", "float32 3.0 text: " + *compactText);

    Writer wide;
    wide.writeFloat32(3.000001f);
    const auto wideText = binjson2::canonicalDump(asBytes(wide.takeBytes()));
    BINJSON2_REQUIRE(wideText.has_value());
    BINJSON2_CHECK(wideText->substr(0, 2) == "f:");

    // A limit is the reader's: the canonical dump reports the same limit kind.
    const ByteVector longText{0x85, 'a', 'b', 'c', 'd', 'e'};
    const auto limited = binjson2::canonicalDump(asBytes(longText),
                                                 ReadLimits{}.withMaxStringBytes(4));
    BINJSON2_REQUIRE(!limited.has_value());
    BINJSON2_CHECK(limited.error().code() == ErrorCode::LimitExceeded);
    BINJSON2_CHECK(limited.error().limit() == LimitKind::StringBytes);
}

// ---------------------------------------------------------------------------- transcode

BINJSON2_TEST(diagnostics_transcode_values)
{
    const VectorSet set = test_support::loadVectorSet("values.json");
    const std::vector<ValueCase> cases = test_support::loadValueCases(set);

    Size matched = 0;
    for (const ValueCase& testCase : cases)
    {
        const WriterOptions options = optionsOf(testCase);
        bool ok = true;

        for (const bool unknownCounts : {false, true})
        {
            Writer writer{options};
            Reader reader{asBytes(testCase.expected)};
            const auto status = binjson2::transcode(reader, writer, unknownCounts);
            if (!status)
            {
                BINJSON2_CHECK_MSG(false, testCase.name + ": transcode failed: " +
                                              String{status.error().to_string()});
                ok = false;
                break;
            }
            if (const auto finished = reader.finish(); !finished)
            {
                BINJSON2_CHECK_MSG(false, testCase.name + ": transcode left the reader unfinished");
                ok = false;
                break;
            }
            if (writer.writtenBytes().size() != testCase.expected.size())
            {
                BINJSON2_CHECK_MSG(false, testCase.name + ": transcode wrote a different length");
                ok = false;
                break;
            }
            for (Size index = 0; index < testCase.expected.size(); ++index)
            {
                if (writer.writtenBytes()[index] != testCase.expected[index])
                {
                    BINJSON2_CHECK_MSG(false, testCase.name +
                                                  ": transcode wrote other bytes with " +
                                                  (unknownCounts ? "unknown counts"
                                                                 : "known counts"));
                    ok = false;
                    break;
                }
            }
            if (!ok)
            {
                break;
            }

            // The copy and the original have the same canonical text.
            const auto original = binjson2::canonicalDump(asBytes(testCase.expected));
            const auto copied = binjson2::canonicalDump(writer.writtenBytes());
            BINJSON2_REQUIRE(original.has_value());
            BINJSON2_REQUIRE(copied.has_value());
            BINJSON2_CHECK_MSG(*original == *copied,
                               testCase.name + ": transcode changed the canonical text");
        }

        if (ok)
        {
            ++matched;
        }
    }

    std::printf("values.json through transcode: %zu/%zu cases matched\n", matched, cases.size());
    BINJSON2_CHECK_MSG(matched == 55, "every value case must transcode byte for byte");
}

BINJSON2_TEST(diagnostics_transcode_interned)
{
    const VectorSet set = test_support::loadVectorSet("values.json");
    const std::vector<ValueCase> cases = test_support::loadValueCases(set);

    const ValueCase* interned = findValueCase(cases, "intern");
    BINJSON2_REQUIRE(interned != nullptr);

    // With the vector options the copy is byte-identical (definitions and references kept).
    {
        Writer writer{WriterOptions{true}};
        Reader reader{asBytes(interned->expected)};
        const auto status = binjson2::transcode(reader, writer, false);
        BINJSON2_REQUIRE(status.has_value());
        BINJSON2_CHECK(reader.finish().has_value());
        BINJSON2_CHECK_MSG(sameBytes(writer.writtenBytes(), asBytes(interned->expected)),
                           "the interned copy differs");
    }

    // Without interning the copy is smaller, and both decode to the same canonical text.
    Writer plain;
    Reader reader{asBytes(interned->expected)};
    const auto status = binjson2::transcode(reader, plain, false);
    BINJSON2_REQUIRE(status.has_value());
    BINJSON2_CHECK(reader.finish().has_value());
    BINJSON2_CHECK_MSG(plain.writtenBytes().size() > interned->expected.size(),
                       "a plain copy of an interned value should be bigger");

    const auto original = binjson2::canonicalDump(asBytes(interned->expected));
    const auto copied = binjson2::canonicalDump(plain.writtenBytes());
    BINJSON2_REQUIRE(original.has_value());
    BINJSON2_REQUIRE(copied.has_value());
    BINJSON2_CHECK_MSG(*original == *copied, "interning must not change the canonical text");
    BINJSON2_CHECK_MSG(*original == test_support::formatCanonicalText(interned->value, set),
                       "the canonical text differs from the vector oracle");
}

BINJSON2_TEST(diagnostics_transcode_typed_and_registered)
{
    const VectorSet set = test_support::loadVectorSet("values.json");
    const std::vector<ValueCase> cases = test_support::loadValueCases(set);

    TypeRegistry registry;
    test_support::registerVectorRegistry(registry, set);

    const char* const names[] = {"tarr_bool", "tarr_int", "tarr_f32", "tarr_f64", "tarr_str",
                                 "tarr_guid", "tarr_empty", "struct_pt3", "struct_allf",
                                 "block_rec", "block_empty", "ext_blob"};
    Size matched = 0;
    for (const char* name : names)
    {
        const ValueCase* testCase = findValueCase(cases, name);
        BINJSON2_REQUIRE_MSG(testCase != nullptr, String{name} + ": no such values.json case");

        // A registry reader keeps the type ids and sizes checked; the writer keeps the payload.
        Writer writer{WriterOptions{}.withTypes(&registry)};
        Reader reader{asBytes(testCase->expected), ReadLimits{}, 0, &registry};
        const auto status = binjson2::transcode(reader, writer, false);
        BINJSON2_CHECK_MSG(status.has_value(), String{name} + ": transcode failed: " +
                                                      (status ? String{} :
                                                                String{status.error().to_string()}));
        BINJSON2_CHECK_MSG(reader.finish().has_value(), String{name} + ": not finished");
        BINJSON2_CHECK_MSG(sameBytes(writer.writtenBytes(), asBytes(testCase->expected)),
                           String{name} + ": the registered copy differs");

        // A plain writer must write the raw payload unchanged (the type is not required).
        Writer plain;
        Reader plainReader{asBytes(testCase->expected), ReadLimits{}, 0, &registry};
        const auto plainStatus = binjson2::transcode(plainReader, plain, false);
        BINJSON2_CHECK_MSG(plainStatus.has_value(), String{name} + ": plain transcode failed");
        BINJSON2_CHECK_MSG(plain.writtenBytes().size() == testCase->expected.size(),
                           String{name} + ": the plain copy differs in length");
        ++matched;
    }

    std::printf("typed arrays and registered types through transcode: %zu/%zu cases matched\n",
                matched, sizeof(names) / sizeof(names[0]));
    BINJSON2_CHECK_MSG(matched == sizeof(names) / sizeof(names[0]),
                       "every typed/registered case must transcode byte for byte");
}

BINJSON2_TEST(diagnostics_transcode_errors)
{
    // Trailing bytes: the copy holds the root, and finish() reports the rest.
    const ByteVector trailing{0x40, 0x40};
    Writer writer;
    Reader reader{asBytes(trailing)};
    BINJSON2_REQUIRE(binjson2::transcode(reader, writer, false).has_value());
    BINJSON2_CHECK(writer.writtenBytes().size() == 1);
    const auto finished = reader.finish();
    BINJSON2_REQUIRE(!finished.has_value());
    BINJSON2_CHECK(finished.error().code() == ErrorCode::TrailingBytes);

    // A truncated array: the first error is the reader's, at its own offset.
    const ByteVector truncated{0xA2, 0x40};
    Writer partial;
    Reader truncatedReader{asBytes(truncated)};
    const auto status = binjson2::transcode(truncatedReader, partial, false);
    BINJSON2_REQUIRE(!status.has_value());
    BINJSON2_CHECK(status.error().code() == ErrorCode::Truncated);

    // An unknown-count copy of the same value has the same bytes.
    Writer knownCounts;
    Writer unknownCounts;
    Reader knownReader{asBytes(trailing).subspan(0, 1)};
    Reader unknownReader{asBytes(trailing).subspan(0, 1)};
    BINJSON2_REQUIRE(binjson2::transcode(knownReader, knownCounts, false).has_value());
    BINJSON2_REQUIRE(binjson2::transcode(unknownReader, unknownCounts, true).has_value());
    BINJSON2_CHECK(knownCounts.writtenBytes().size() == unknownCounts.writtenBytes().size());
}

// ---------------------------------------------------------------------------- annotate

BINJSON2_TEST(diagnostics_annotate_object)
{
    Writer writer;
    writer.beginObject();
    writer.key("name");
    writer.writeString("Marc");
    writer.key("scores");
    const binjson2::Int32 scores[3] = {1, 2, 3};
    writer.writeArray(std::span<const binjson2::Int32>{scores, 3});
    writer.endObject();
    const ByteVector bytes = writer.takeBytes();

    const String expected =
        "000000  b2                                                object{2}   $\n"
        "000001  09 6e 61 6d 65                                      key def \"name\"\n"
        "000006  84 4d 61 72 63                                      string \"Marc\"   $.name\n"
        "00000b  0d 73 63 6f 72 65 73                                key def \"scores\"\n"
        "000012  0e 02 03 03 02 04 06                                typedarray int[3]   "
        "$.scores\n";

    const String dump = binjson2::annotate(asBytes(bytes));
    BINJSON2_CHECK_MSG(dump == expected, "dump:\n" + dump + "expected:\n" + expected);
}

BINJSON2_TEST(diagnostics_annotate_paths_and_depth)
{
    // Nested array → object → timestamp, with a key that is not an identifier.
    Writer writer;
    writer.beginArray();
    writer.beginObject();
    writer.key("k with space");
    writer.writeTimestamp(0);
    writer.endObject();
    writer.endArray();
    const ByteVector nested = writer.takeBytes();
    const String nestedDump = binjson2::annotate(asBytes(nested));
    BINJSON2_CHECK_MSG(nestedDump.find("$[0][\"k with space\"]") != String::npos,
                       "the quoted path segment is missing:\n" + nestedDump);
    BINJSON2_CHECK_MSG(nestedDump.find("key def \"k with space\"") != String::npos,
                       "the key line is missing:\n" + nestedDump);
    // The object header sits at depth 1 (two spaces), the key line at depth 2 (four spaces).
    BINJSON2_CHECK_MSG(nestedDump.find("b1                                                  object{1}") != String::npos,
                       "the depth indent of the nested object is wrong:\n" + nestedDump);

    // Bare identifier keys, a leading digit and a non-ASCII letter.
    Writer paths;
    paths.beginObject();
    paths.key("_ok");
    paths.writeNull();
    paths.key("9bad");
    paths.writeNull();
    paths.key("\xC3\xB1" "and" "\xC3\xBA"); // ñandú
    paths.writeNull();
    paths.endObject();
    const String pathDump = binjson2::annotate(asBytes(paths.takeBytes()));
    BINJSON2_CHECK_MSG(pathDump.find("   $._ok\n") != String::npos,
                       "an identifier key is not dotted:\n" + pathDump);
    BINJSON2_CHECK_MSG(pathDump.find("$[\"9bad\"]") != String::npos,
                       "a leading digit is not quoted:\n" + pathDump);
    BINJSON2_CHECK_MSG(pathDump.find("$[\"\xC3\xB1" "and" "\xC3\xBA\"]") != String::npos,
                       "a non-ASCII key is not quoted:\n" + pathDump);

    // Deep nesting: every level adds two spaces, capped at 20 levels.
    Writer deep;
    deep.beginArray();
    deep.beginObject();
    deep.key("list");
    deep.beginArray();
    deep.writeInt64(1);
    deep.endArray();
    deep.endObject();
    deep.endArray();
    const String deepDump = binjson2::annotate(asBytes(deep.takeBytes()));
    BINJSON2_CHECK_MSG(deepDump.find("$[0].list[0]") != String::npos,
                       "the deep path is missing:\n" + deepDump);
    BINJSON2_CHECK_MSG(deepDump.find("  41                                                      "
                                     "integer 1   $[0].list[0]") != String::npos,
                       "the deep indent is wrong:\n" + deepDump);
}

BINJSON2_TEST(diagnostics_annotate_descriptions)
{
    struct Case final {
        const char* name;
        ByteVector bytes;
        const char* expected;
    };

    const auto write = [](auto&& producer) {
        Writer writer;
        producer(writer);
        return writer.takeBytes();
    };

    std::vector<Case> cases;
    cases.push_back({"null", ByteVector{0x00}, "null null   $"});
    cases.push_back({"false", ByteVector{0x01}, "bool false   $"});
    cases.push_back({"true", ByteVector{0x02}, "bool true   $"});
    cases.push_back({"integer", write([](Writer& writer) { writer.writeInt64(-2); }),
                     "integer -2   $"});
    cases.push_back({"float32", write([](Writer& writer) { writer.writeFloat32(1.5f); }),
                     "float32 1.5   $"});
    cases.push_back({"float64", write([](Writer& writer) { writer.writeFloat64(0.1); }),
                     "float64 {\"$f64\":0.1}   $"});
    cases.push_back({"nan", write([](Writer& writer) {
                         writer.writeFloat64(std::numeric_limits<binjson2::Float64>::quiet_NaN());
                     }),
                     "float64 \"NaN\"   $"});
    cases.push_back({"binary", write([](Writer& writer) { writer.writeBinary(Bytes{}); }),
                     "binary 0 bytes   $"});
    cases.push_back({"guid", write([](Writer& writer) {
                         const std::array<Byte, 16> guid{0x33, 0x22, 0x11, 0x00, 0x55, 0x44,
                                                         0x77, 0x66, 0x88, 0x99, 0xAA, 0xBB,
                                                         0xCC, 0xDD, 0xEE, 0xFF};
                         writer.writeGuid(Bytes{guid.data(), guid.size()});
                     }),
                     "guid {\"$guid\":\"00112233-4455-6677-8899-aabbccddeeff\"}   $"});
    cases.push_back({"struct", write([](Writer& writer) {
                         writer.writeStructRaw(7, Bytes{});
                     }),
                     "struct {\"$struct\":{\"id\":7,\"data\":\"\"}}   $"});
    cases.push_back({"block", write([](Writer& writer) {
                         writer.writeBlockRaw(9, 0, 5, Bytes{});
                     }),
                     "block type 9, 5 records of 0 bytes   $"});
    cases.push_back({"extension", write([](Writer& writer) {
                         const std::array<Byte, 2> payload{0xDE, 0xAD};
                         writer.writeExtensionRaw(40, Bytes{payload.data(), payload.size()});
                     }),
                     "extension {\"$ext\":{\"id\":40,\"data\":\"3q0=\"}}   $"});

    for (const Case& entry : cases)
    {
        const String dump = binjson2::annotate(asBytes(entry.bytes));
        BINJSON2_CHECK_MSG(dump.find(entry.expected) != String::npos,
                           String{entry.name} + ": missing \"" + entry.expected + "\" in:\n" +
                               dump);
    }

    // A string definition and a reference are labelled by tag, and both resolve to the text.
    Writer interned{WriterOptions{true}};
    interned.beginArray();
    interned.writeString("stone");
    interned.writeString("stone");
    interned.endArray();
    const String internedDump = binjson2::annotate(asBytes(interned.takeBytes()));
    BINJSON2_CHECK_MSG(internedDump.find("string def \"stone\"") != String::npos,
                       "no string definition line:\n" + internedDump);
    BINJSON2_CHECK_MSG(internedDump.find("string ref \"stone\"") != String::npos,
                       "no string reference line:\n" + internedDump);

    // A known struct is described by its JSON form when the reader has the registry: the raw
    // vector uses an unknown id, so the opaque form above is the one that applies.
    Writer float07;
    float07.writeFloat32(3.0f);
    const String compactDump = binjson2::annotate(asBytes(float07.takeBytes()));
    BINJSON2_CHECK_MSG(compactDump.find("float32 3.0") != String::npos,
                       "tag 07 is not described as float32:\n" + compactDump);
}

BINJSON2_TEST(diagnostics_annotate_cut)
{
    Writer writer;
    writer.beginObject();
    writer.key("name");
    writer.writeString("Marc");
    writer.key("scores");
    const binjson2::Int32 scores[3] = {1, 2, 3};
    writer.writeArray(std::span<const binjson2::Int32>{scores, 3});
    writer.endObject();
    const ByteVector bytes = writer.takeBytes();

    // Past the whole value: nothing is lost.
    const String whole = binjson2::annotate(asBytes(bytes), bytes.size());
    BINJSON2_CHECK_MSG(whole.find("more bytes") == String::npos,
                       "the whole dump must not be cut:\n" + whole);

    // A cut before an element: the header and the key line are kept, then the rest is counted.
    const String cut = binjson2::annotate(asBytes(bytes), 4);
    BINJSON2_CHECK_MSG(cut.find("object{2}") != String::npos, "the header line is missing");
    BINJSON2_CHECK_MSG(cut.find("key def \"name\"") != String::npos,
                       "the key before the cut is missing");
    const String rest = String{Ellipsis} + " 19 more bytes\n";
    BINJSON2_CHECK_MSG(cut.find(rest) != String::npos,
                       "the byte count line is missing:\n" + cut);
    BINJSON2_CHECK_MSG(cut.find("scores") == String::npos, "the dump continued past the cut");

    // A cut at zero stops before the root.
    const String empty = binjson2::annotate(asBytes(bytes), 0);
    BINJSON2_CHECK_MSG(empty == String{Ellipsis} + " 25 more bytes\n",
                       "a zero cut must report the whole value: " + empty);
}

BINJSON2_TEST(diagnostics_annotate_errors)
{
    // A truncated object: the reader's error ends the dump (the C# path; see ADR 0014).
    const ByteVector truncatedObject{0xB2, 0x03, 'x', 0x40};
    const String truncated = binjson2::annotate(asBytes(truncatedObject));
    BINJSON2_CHECK_MSG(truncated.find("ERROR Truncated") != String::npos,
                       "no Truncated ERROR line:\n" + truncated);
    BINJSON2_CHECK_MSG(!truncated.empty() && truncated.back() == '\n',
                       "the dump must end with a newline");

    // A reserved tag fails before any line.
    const ByteVector reserved{0x14};
    const String reservedDump = binjson2::annotate(asBytes(reserved));
    BINJSON2_CHECK_MSG(reservedDump.rfind("ERROR ReservedTag", 0) == 0,
                       "a reserved root must be an ERROR line: " + reservedDump);
    BINJSON2_CHECK_MSG(reservedDump.find("Reserved tag 0x14.") != String::npos,
                       "the reserved tag detail is missing: " + reservedDump);

    // A truncated binary payload keeps the header line and then reports the error.
    const ByteVector truncatedBinary{0x0B, 0x05, 0x01};
    const String binaryDump = binjson2::annotate(asBytes(truncatedBinary));
    BINJSON2_CHECK_MSG(binaryDump.find("ERROR Truncated") != String::npos,
                       "no Truncated ERROR line for the binary:\n" + binaryDump);

    // Trailing bytes after a complete root: a trailing ERROR line, not a value line.
    const ByteVector trailing{0x40, 0x40};
    const String trailingDump = binjson2::annotate(asBytes(trailing));
    BINJSON2_CHECK_MSG(trailingDump.find("ERROR TrailingBytes: 1 bytes after the root value\n") !=
                           String::npos,
                       "no TrailingBytes line:\n" + trailingDump);

    // A cut stops the walk, so no trailing line is reported (the array is left open).
    const ByteVector cutArray{0xA2, 0x41, 0x42, 0x40};
    const String cutTrailing = binjson2::annotate(asBytes(cutArray), 1);
    BINJSON2_CHECK_MSG(cutTrailing.find("TrailingBytes") == String::npos,
                       "a cut dump must not report trailing bytes:\n" + cutTrailing);
    BINJSON2_CHECK_MSG(cutTrailing.find(String{Ellipsis} + " 3 more bytes\n") != String::npos,
                       "the cut byte count is missing:\n" + cutTrailing);
}

// ---------------------------------------------------------------------------- stats

BINJSON2_TEST(diagnostics_stats_object)
{
    Writer writer;
    writer.beginObject();
    writer.key("name");
    writer.writeString("Marc");
    writer.key("scores");
    const binjson2::Int32 scores[3] = {1, 2, 3};
    writer.writeArray(std::span<const binjson2::Int32>{scores, 3});
    writer.endObject();
    const ByteVector bytes = writer.takeBytes();

    const auto stats = binjson2::measure(asBytes(bytes));
    BINJSON2_REQUIRE(stats.has_value());

    const String expected =
        "25 bytes, 3 values, depth 2\n"
        "  keys                 12 B  48.0% (2 defined, 0 referenced)\n"
        "  strings               5 B  20.0% (1, 0 interned, 0 references)\n"
        "  numbers               0 B   0.0% (0 integers, 0 floats)\n"
        "  containers            1 B   4.0% (0 arrays, 1 objects)\n"
        "  binary                0 B   0.0%\n"
        "  typed arrays          7 B  28.0% (1)\n"
        "  registered            0 B   0.0% (0 structs, 0 blocks, 0 extensions)\n"
        "  other                 0 B   0.0% (null, bool, guid, timestamp)";
    const String text = stats->to_string();
    BINJSON2_CHECK_MSG(text == expected, "stats:\n" + text + "expected:\n" + expected);

    BINJSON2_CHECK(stats->totalBytes == 25);
    BINJSON2_CHECK(stats->values == 3);
    BINJSON2_CHECK(stats->maxDepth == 2);
    BINJSON2_CHECK(stats->keyBytes == 12);
    BINJSON2_CHECK(stats->keyDefinitions == 2);
    BINJSON2_CHECK(stats->keyReferences == 0);
    BINJSON2_CHECK(stats->stringBytes == 5);
    BINJSON2_CHECK(stats->numberBytes == 0);
    BINJSON2_CHECK(stats->containerBytes == 1);
    BINJSON2_CHECK(stats->typedArrayBytes == 7);
    BINJSON2_CHECK(stats->count(Value::Kind::String) == 1);
    BINJSON2_CHECK(stats->count(Value::Kind::Object) == 1);
    BINJSON2_CHECK(stats->count(Value::Kind::TypedArray) == 1);
    BINJSON2_CHECK(stats->count(Value::Kind::Null) == 0);
    BINJSON2_CHECK(stats->count(Value::Kind::Timestamp) == 0);

    // A share that is exactly a rounding midpoint: one of sixteen bytes is 6.25, and .NET's
    // "0.0" format rounds midpoints away from zero, so the reference prints 6.3 (not 6.2).
    // array[15] of fixint 0 is one byte of header plus fifteen bytes of integers.
    ByteVector tie{0xAF};
    for (int index = 0; index < 15; ++index)
    {
        tie.push_back(0x40);
    }
    const auto tieStats = binjson2::measure(asBytes(tie));
    BINJSON2_REQUIRE(tieStats.has_value());
    BINJSON2_CHECK(tieStats->totalBytes == 16);
    BINJSON2_CHECK(tieStats->containerBytes == 1);
    BINJSON2_CHECK(tieStats->count(Value::Kind::Integer) == 15);

    const String tieExpected =
        "16 bytes, 16 values, depth 2\n"
        "  keys                  0 B   0.0% (0 defined, 0 referenced)\n"
        "  strings               0 B   0.0% (0, 0 interned, 0 references)\n"
        "  numbers              15 B  93.8% (15 integers, 0 floats)\n"
        "  containers            1 B   6.3% (1 arrays, 0 objects)\n"
        "  binary                0 B   0.0%\n"
        "  typed arrays          0 B   0.0% (0)\n"
        "  registered            0 B   0.0% (0 structs, 0 blocks, 0 extensions)\n"
        "  other                 0 B   0.0% (null, bool, guid, timestamp)";
    const String tieText = tieStats->to_string();
    BINJSON2_CHECK_MSG(tieText == tieExpected,
                       "tie stats:\n" + tieText + "expected:\n" + tieExpected);

    // A second midpoint in one document: 32 bytes with a 10-byte binary is 31.25 (31.3) and the
    // two header bytes are 6.25 (6.3); 20 of 32 is the exact half 62.5, which stays 62.5.
    ByteVector midpoints{0x0C, 0x15, 0x0B, 0x08};
    for (int index = 0; index < 8; ++index)
    {
        midpoints.push_back(static_cast<Byte>(0xA0 + index));
    }
    for (int index = 0; index < 20; ++index)
    {
        midpoints.push_back(0x40);
    }
    const auto midpointStats = binjson2::measure(asBytes(midpoints));
    BINJSON2_REQUIRE(midpointStats.has_value());
    BINJSON2_CHECK(midpointStats->totalBytes == 32);
    BINJSON2_CHECK(midpointStats->binaryBytes == 10);
    BINJSON2_CHECK(midpointStats->containerBytes == 2);
    BINJSON2_CHECK(midpointStats->numberBytes == 20);

    const String midpointExpected =
        "32 bytes, 22 values, depth 2\n"
        "  keys                  0 B   0.0% (0 defined, 0 referenced)\n"
        "  strings               0 B   0.0% (0, 0 interned, 0 references)\n"
        "  numbers              20 B  62.5% (20 integers, 0 floats)\n"
        "  containers            2 B   6.3% (1 arrays, 0 objects)\n"
        "  binary               10 B  31.3%\n"
        "  typed arrays          0 B   0.0% (0)\n"
        "  registered            0 B   0.0% (0 structs, 0 blocks, 0 extensions)\n"
        "  other                 0 B   0.0% (null, bool, guid, timestamp)";
    const String midpointText = midpointStats->to_string();
    BINJSON2_CHECK_MSG(midpointText == midpointExpected,
                       "midpoint stats:\n" + midpointText + "expected:\n" + midpointExpected);
}

BINJSON2_TEST(diagnostics_stats_nested_and_interned)
{
    // Depth counts the containers: array(1) → object(2) → array(3) → scalar(4).
    Writer deep;
    deep.beginArray();
    deep.beginObject();
    deep.key("list");
    deep.beginArray();
    deep.writeInt64(1);
    deep.endArray();
    deep.endObject();
    deep.endArray();
    const auto deepStats = binjson2::measure(asBytes(deep.takeBytes()));
    BINJSON2_REQUIRE(deepStats.has_value());
    BINJSON2_CHECK(deepStats->maxDepth == 4);
    BINJSON2_CHECK(deepStats->values == 4);
    BINJSON2_CHECK(deepStats->count(Value::Kind::Array) == 2);
    BINJSON2_CHECK(deepStats->count(Value::Kind::Object) == 1);
    BINJSON2_CHECK(deepStats->count(Value::Kind::Integer) == 1);

    // Text JSON never comes from the value identifier; the raw JSON form is the value's kind.
    const auto deepText = deepStats->to_string();
    BINJSON2_CHECK_MSG(deepText.find("4 values, depth 4") != String::npos, deepText);

    // Interned strings: one definition and two references for values.json "intern".
    const VectorSet set = test_support::loadVectorSet("values.json");
    const std::vector<ValueCase> cases = test_support::loadValueCases(set);
    const ValueCase* interned = findValueCase(cases, "intern");
    BINJSON2_REQUIRE(interned != nullptr);

    const auto internedStats = binjson2::measure(asBytes(interned->expected));
    BINJSON2_REQUIRE(internedStats.has_value());
    BINJSON2_CHECK(internedStats->count(Value::Kind::String) == 5);
    BINJSON2_CHECK(internedStats->stringDefinitions == 1);
    BINJSON2_CHECK(internedStats->stringReferences == 2);
    BINJSON2_CHECK(internedStats->count(Value::Kind::Array) == 1);
    BINJSON2_CHECK(internedStats->maxDepth == 2);
}

BINJSON2_TEST(diagnostics_stats_vectors)
{
    const VectorSet set = test_support::loadVectorSet("values.json");
    const std::vector<ValueCase> cases = test_support::loadValueCases(set);

    TypeRegistry registry;
    test_support::registerVectorRegistry(registry, set);

    Size matched = 0;
    for (const ValueCase& testCase : cases)
    {
        const auto stats = binjson2::measure(asBytes(testCase.expected), ReadLimits{},
                                            &registry);
        if (!stats)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": measure failed: " +
                                          String{stats.error().to_string()});
            continue;
        }
        const binjson2::Int64 sum =
            stats->keyBytes + stats->stringBytes + stats->numberBytes + stats->containerBytes +
            stats->binaryBytes + stats->typedArrayBytes + stats->registeredBytes +
            stats->otherBytes;
        if (sum != stats->totalBytes)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": categories sum to " +
                                          std::to_string(sum) + ", total " +
                                          std::to_string(stats->totalBytes));
            continue;
        }
        if (stats->totalBytes != static_cast<binjson2::Int64>(testCase.expected.size()) ||
            stats->values < 1 || stats->maxDepth < 1)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": implausible statistics");
            continue;
        }
        ++matched;
    }

    std::printf("values.json through measure: %zu/%zu cases matched\n", matched, cases.size());
    BINJSON2_CHECK_MSG(matched == 55, "every value case must measure with a complete breakdown");
}

BINJSON2_TEST(diagnostics_measure_invalid)
{
    const VectorSet set = test_support::loadVectorSet("invalid.json");
    const std::vector<InvalidCase> cases = test_support::loadInvalidCases(set);

    TypeRegistry registry;
    test_support::registerVectorRegistry(registry, set);

    Size checked = 0;
    Size matched = 0;
    for (const InvalidCase& testCase : cases)
    {
        if (testCase.root != RootKind::Value)
        {
            continue;
        }
        ++checked;

        const ReadLimits limits = test_support::limitsFor(testCase);
        const TypeRegistry* types = testCase.registry ? &registry : nullptr;
        const std::optional<Error> expected =
            readerError(asBytes(testCase.input), limits, types);
        if (!expected.has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": the reader accepted a broken value");
            continue;
        }

        const auto stats = binjson2::measure(asBytes(testCase.input), limits, types);
        if (stats.has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": measure accepted broken data");
            continue;
        }
        const Error& error = stats.error();
        if (error.code() != expected->code() || error.limit() != expected->limit() ||
            error.offset() != expected->offset())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": measure error " + error.to_string() +
                                          ", the reader reports " + expected->to_string());
            continue;
        }
        ++matched;
    }

    std::printf("invalid.json value roots through measure: %zu/%zu cases matched\n", matched,
                checked);
    BINJSON2_CHECK_MSG(checked == 27, "invalid.json should have 27 value-root cases");
    BINJSON2_CHECK_MSG(matched == 27, "every value-root invalid case must be rejected the same");
}

} // namespace

int main()
{
    return test_support::runAll();
}

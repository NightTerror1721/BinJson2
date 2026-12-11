#include <binjson2/io/reader.hpp>
#include <binjson2/io/writer.hpp>

#include "support/conformance_cases.hpp"
#include "support/reader_typed.hpp"
#include "support/test_support.hpp"
#include "support/typed_value.hpp"
#include "support/vectors.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using binjson2::Byte;
using binjson2::Bytes;
using binjson2::ByteVector;
using binjson2::ElementType;
using binjson2::Error;
using binjson2::ErrorCode;
using binjson2::Int64;
using binjson2::LimitKind;
using binjson2::ReadLimits;
using binjson2::Reader;
using binjson2::Size;
using binjson2::Status;
using binjson2::UInt32;
using binjson2::UInt64;
using binjson2::Writer;
using test_support::InvalidCase;
using test_support::ReaderTypedError;
using test_support::RootKind;
using test_support::TypedValue;
using test_support::ValueCase;
using test_support::VectorSet;

[[nodiscard]] Bytes asBytes(const std::vector<std::uint8_t>& data) noexcept
{
    return Bytes{data.data(), data.size()};
}

[[nodiscard]] std::string expectedText(ErrorCode code, LimitKind limit, std::int64_t offset)
{
    std::string text{binjson2::codeName(code)};
    if (limit != LimitKind::None)
    {
        text += '/';
        text += binjson2::limitName(limit);
    }
    if (offset >= 0)
    {
        text += " at offset ";
        text += std::to_string(offset);
    }
    return text;
}

template <class T>
void expectFailure(const binjson2::Result<T>& result, ErrorCode code, LimitKind limit,
                   std::int64_t offset, std::string_view what)
{
    if (result.has_value())
    {
        BINJSON2_CHECK_MSG(false, std::string{what} + ": expected " +
                                     expectedText(code, limit, offset) +
                                     ", but the read succeeded");
        return;
    }

    const Error& error = result.error();
    BINJSON2_CHECK_MSG(error.code() == code,
                       std::string{what} + ": expected " + expectedText(code, limit, offset) +
                           ", got " + std::string{error.to_string()});
    if (limit != LimitKind::None)
    {
        BINJSON2_CHECK_MSG(error.limit() == limit,
                           std::string{what} + ": expected limit " +
                               std::string{binjson2::limitName(limit)} + ", got " +
                               std::string{binjson2::limitName(error.limit())} + " (" +
                               std::string{error.to_string()} + ")");
    }
    if (offset >= 0)
    {
        BINJSON2_CHECK_MSG(error.offset() == offset,
                           std::string{what} + ": expected offset " + std::to_string(offset) +
                               ", got " + std::to_string(error.offset()) + " (" +
                               std::string{error.to_string()} + ")");
    }
}

// The first error the reader reports for one value, or None when it accepts it completely.
[[nodiscard]] Error firstFailure(Reader& reader)
{
    try
    {
        test_support::consumeTypedValue(reader);
    }
    catch (const ReaderTypedError& error)
    {
        return error.error();
    }

    const Status finished = reader.finish();
    return finished ? Error{ErrorCode::None} : finished.error();
}

// ---------------------------------------------------------------------------- vectors

BINJSON2_TEST(reader_values_conformance)
{
    const VectorSet set = test_support::loadVectorSet("values.json");
    const std::vector<ValueCase> cases = test_support::loadValueCases(set);

    Size passed = 0;
    for (const ValueCase& testCase : cases)
    {
        Reader reader{asBytes(testCase.expected)};
        try
        {
            const TypedValue decoded = test_support::readTypedValue(reader, set);
            const Status finished = reader.finish();
            if (!finished)
            {
                BINJSON2_CHECK_MSG(false, testCase.name + ": finish() failed: " +
                                             std::string{finished.error().to_string()});
                continue;
            }
            if (decoded == testCase.value)
            {
                ++passed;
                continue;
            }
            BINJSON2_CHECK_MSG(false, testCase.name + ": expected " +
                                         test_support::formatTypedValue(testCase.value) +
                                         ", got " + test_support::formatTypedValue(decoded));
        }
        catch (const ReaderTypedError& error)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": reader failed: " +
                                         std::string{error.error().to_string()});
        }
    }

    std::printf("values.json decode: %zu/%zu cases matched\n", passed, cases.size());
    BINJSON2_CHECK_MSG(cases.size() == 55, "values.json should have 55 cases");
    BINJSON2_CHECK_MSG(passed == cases.size(),
                       "not every values.json case decoded to the expected value");
}

BINJSON2_TEST(reader_invalid_conformance)
{
    const VectorSet set = test_support::loadVectorSet("invalid.json");
    const std::vector<InvalidCase> cases = test_support::loadInvalidCases(set);

    Size valueCases = 0;
    Size checked = 0;
    Size passed = 0;
    std::vector<std::string> pending;

    for (const InvalidCase& testCase : cases)
    {
        if (testCase.root != RootKind::Value)
        {
            continue;
        }
        ++valueCases;

        if (testCase.registry)
        {
            // These two need a type registry and the typed struct/block wrappers (PORT-012).
            // There is no skip mechanism: they are counted and named below instead.
            pending.push_back(testCase.name);
            continue;
        }
        ++checked;

        Reader reader{asBytes(testCase.input), test_support::limitsFor(testCase)};
        const Error actual = firstFailure(reader);

        const bool matches = actual.code() == testCase.error &&
                             (testCase.limit == LimitKind::None ||
                              actual.limit() == testCase.limit);
        if (matches)
        {
            ++passed;
            continue;
        }

        BINJSON2_CHECK_MSG(false, testCase.name + ": expected " +
                                     expectedText(testCase.error, testCase.limit, -1) +
                                     ", got " + std::string{actual.to_string()});
    }

    std::printf("invalid.json value roots: %zu/%zu covered cases matched, %zu pending\n", passed,
                checked, pending.size());
    for (const std::string& name : pending)
    {
        std::printf("  pending PORT-012 (needs the type registry): %s\n", name.c_str());
    }

    BINJSON2_CHECK_MSG(valueCases == 27, "invalid.json should have 27 value-root cases");
    BINJSON2_CHECK_MSG(checked == 25 && valueCases - checked == 2,
                       "25 of the 27 value-root cases must be covered and 2 stay for PORT-012");
    BINJSON2_CHECK_MSG(passed == checked,
                       "not every covered value-root invalid case reported the expected error");
    BINJSON2_CHECK_MSG(pending.size() == 2 && pending[0] == "struct_size_mismatch" &&
                           pending[1] == "block_size_mismatch",
                       "the pending cases must be struct_size_mismatch and block_size_mismatch");
}

// ---------------------------------------------------------------------------- limits

BINJSON2_TEST(reader_limits_presets)
{
    constexpr UInt64 Mebibyte = 1024 * 1024;

    const ReadLimits defaults{};
    BINJSON2_CHECK(defaults.isValid());
    BINJSON2_CHECK(defaults.maxDecodedBytes() == 64 * Mebibyte);
    BINJSON2_CHECK(defaults.maxDepth() == 64);
    BINJSON2_CHECK(defaults.maxStringBytes() == 4 * Mebibyte);
    BINJSON2_CHECK(defaults.maxBinaryBytes() == 32 * Mebibyte);
    BINJSON2_CHECK(defaults.maxContainerCount() == 1 * Mebibyte);
    BINJSON2_CHECK(defaults.maxKeys() == 65536);
    BINJSON2_CHECK(defaults.maxStrings() == 1 * Mebibyte);
    BINJSON2_CHECK(defaults.maxNodes() == 16 * Mebibyte);
    BINJSON2_CHECK(defaults.maxSections() == 256);
    BINJSON2_CHECK(defaults.validateUtf8());

    BINJSON2_CHECK(ReadLimits::Pack.maxDecodedBytes() == defaults.maxDecodedBytes());
    BINJSON2_CHECK(ReadLimits::Pack.maxDepth() == defaults.maxDepth());
    BINJSON2_CHECK(ReadLimits::Pack.maxStringBytes() == defaults.maxStringBytes());
    BINJSON2_CHECK(ReadLimits::Pack.maxBinaryBytes() == defaults.maxBinaryBytes());
    BINJSON2_CHECK(ReadLimits::Pack.maxContainerCount() == defaults.maxContainerCount());
    BINJSON2_CHECK(ReadLimits::Pack.maxKeys() == defaults.maxKeys());
    BINJSON2_CHECK(ReadLimits::Pack.maxStrings() == defaults.maxStrings());
    BINJSON2_CHECK(ReadLimits::Pack.maxNodes() == defaults.maxNodes());
    BINJSON2_CHECK(ReadLimits::Pack.maxSections() == defaults.maxSections());
    BINJSON2_CHECK(ReadLimits::Pack.validateUtf8());

    BINJSON2_CHECK(ReadLimits::Save.maxDecodedBytes() == 32 * Mebibyte);
    BINJSON2_CHECK(ReadLimits::Save.maxDepth() == 64);
    BINJSON2_CHECK(ReadLimits::Save.maxStringBytes() == 1 * Mebibyte);
    BINJSON2_CHECK(ReadLimits::Save.maxBinaryBytes() == 8 * Mebibyte);
    BINJSON2_CHECK(ReadLimits::Save.maxContainerCount() == 1 * Mebibyte);
    BINJSON2_CHECK(ReadLimits::Save.maxKeys() == 65536);
    BINJSON2_CHECK(ReadLimits::Save.maxStrings() == 1 * Mebibyte);
    BINJSON2_CHECK(ReadLimits::Save.maxNodes() == 16 * Mebibyte);
    BINJSON2_CHECK(ReadLimits::Save.maxSections() == 256);
    BINJSON2_CHECK(ReadLimits::Save.validateUtf8());

    BINJSON2_CHECK(ReadLimits::Trusted.maxDecodedBytes() == 256 * Mebibyte);
    BINJSON2_CHECK(ReadLimits::Trusted.maxDepth() == 128);
    BINJSON2_CHECK(ReadLimits::Trusted.maxStringBytes() == 16 * Mebibyte);
    BINJSON2_CHECK(ReadLimits::Trusted.maxBinaryBytes() == 128 * Mebibyte);
    BINJSON2_CHECK(ReadLimits::Trusted.maxContainerCount() == 4 * Mebibyte);
    BINJSON2_CHECK(ReadLimits::Trusted.maxKeys() == 65536);
    BINJSON2_CHECK(ReadLimits::Trusted.maxStrings() == 4 * Mebibyte);
    BINJSON2_CHECK(ReadLimits::Trusted.maxNodes() == 64 * Mebibyte);
    BINJSON2_CHECK(ReadLimits::Trusted.maxSections() == 1024);
    BINJSON2_CHECK(!ReadLimits::Trusted.validateUtf8());

    BINJSON2_CHECK(ReadLimits::MaxDepthCap == 1000);

    // The immutable builders replace one field and preserve the rest.
    const ReadLimits adjusted = defaults.withMaxDepth(7).withValidateUtf8(false);
    BINJSON2_CHECK(adjusted.maxDepth() == 7);
    BINJSON2_CHECK(!adjusted.validateUtf8());
    BINJSON2_CHECK(adjusted.maxStringBytes() == defaults.maxStringBytes());
    BINJSON2_CHECK(adjusted.maxNodes() == defaults.maxNodes());
}

BINJSON2_TEST(reader_decoded_bytes_limit)
{
    const std::vector<std::uint8_t> data{0x40, 0x40};
    Reader reader{asBytes(data), ReadLimits{}.withMaxDecodedBytes(1)};

    BINJSON2_CHECK(reader.position() == 0);
    const auto tag = reader.peekTag();
    expectFailure(tag, ErrorCode::LimitExceeded, LimitKind::DecodedBytes, 0, "peekTag");
    if (!tag)
    {
        BINJSON2_CHECK(tag.error().path() == "$");
    }

    // Every later operation returns the same stored error (ADR 0005).
    expectFailure(reader.readInt64(), ErrorCode::LimitExceeded, LimitKind::DecodedBytes, 0,
                  "readInt64 after the constructor error");
}

BINJSON2_TEST(reader_depth_limit)
{
    const std::vector<std::uint8_t> data{0xA1, 0xA1, 0xA0};

    Reader reader{asBytes(data), ReadLimits{}.withMaxDepth(2)};
    BINJSON2_CHECK(reader.beginArray().has_value());
    BINJSON2_CHECK(reader.depth() == 1);
    BINJSON2_CHECK(reader.beginArray().has_value());
    BINJSON2_CHECK(reader.depth() == 2);
    expectFailure(reader.beginArray(), ErrorCode::LimitExceeded, LimitKind::Depth, 2,
                  "third nesting level");

    // The same value is accepted when the limit allows it.
    Reader allowed{asBytes(data), ReadLimits{}.withMaxDepth(3)};
    BINJSON2_CHECK(allowed.beginArray().has_value());
    BINJSON2_CHECK(allowed.beginArray().has_value());
    BINJSON2_CHECK(allowed.beginArray().has_value());
    BINJSON2_CHECK(allowed.endArray().has_value());
    BINJSON2_CHECK(allowed.endArray().has_value());
    BINJSON2_CHECK(allowed.endArray().has_value());
    BINJSON2_CHECK(allowed.finish().has_value());
}

BINJSON2_TEST(reader_string_and_binary_limits)
{
    const std::vector<std::uint8_t> text{0x85, 'a', 'a', 'a', 'a', 'a'};
    Reader limited{asBytes(text), ReadLimits{}.withMaxStringBytes(4)};
    expectFailure(limited.readStringView(), ErrorCode::LimitExceeded, LimitKind::StringBytes, 0,
                  "5-byte FixStr with maxStringBytes 4");

    Reader exact{asBytes(text), ReadLimits{}.withMaxStringBytes(5)};
    const auto view = exact.readStringView();
    BINJSON2_REQUIRE(view.has_value());
    BINJSON2_CHECK(view->size() == 5);
    BINJSON2_CHECK(exact.finish().has_value());

    const std::vector<std::uint8_t> binary{0x0B, 0x05, 0x00, 0x01, 0x02, 0x03, 0x04};
    Reader binaryLimited{asBytes(binary), ReadLimits{}.withMaxBinaryBytes(4)};
    expectFailure(binaryLimited.readBinaryView(), ErrorCode::LimitExceeded,
                  LimitKind::BinaryBytes, 1, "5-byte binary with maxBinaryBytes 4");

    Reader binaryExact{asBytes(binary), ReadLimits{}.withMaxBinaryBytes(5)};
    BINJSON2_CHECK(binaryExact.readBinaryView().has_value());
    BINJSON2_CHECK(binaryExact.finish().has_value());
}

BINJSON2_TEST(reader_container_count_and_nodes_limits)
{
    const std::vector<std::uint8_t> fixedArray{0xA3, 0x40, 0x40, 0x40};
    Reader limited{asBytes(fixedArray), ReadLimits{}.withMaxContainerCount(2)};
    expectFailure(limited.beginArray(), ErrorCode::LimitExceeded, LimitKind::ContainerCount, 0,
                  "3-element FixArray with maxContainerCount 2");

    // The ContainerCount limit is checked before the remaining-bytes check.
    const std::vector<std::uint8_t> declaredOnly{0x0C, 0x03};
    Reader declared{asBytes(declaredOnly), ReadLimits{}.withMaxContainerCount(2)};
    expectFailure(declared.beginArray(), ErrorCode::LimitExceeded, LimitKind::ContainerCount, 1,
                  "count limit before truncation");

    // Nodes counts the container and every value inside it. Integer, bool and null reads use
    // the C# EndScalar(), which reports the position *after* the scalar; string/binary/guid and
    // the container kinds report the value's start. This is a BJReader detail with no vector.
    const std::vector<std::uint8_t> twoInts{0xA2, 0x40, 0x40};
    Reader nodes{asBytes(twoInts), ReadLimits{}.withMaxNodes(2)};
    BINJSON2_CHECK(nodes.beginArray().has_value());
    BINJSON2_CHECK(nodes.readInt64().has_value());
    expectFailure(nodes.readInt64(), ErrorCode::LimitExceeded, LimitKind::Nodes, 3,
                  "third value with maxNodes 2");
}

BINJSON2_TEST(reader_key_and_string_table_limits)
{
    // Two distinct keys with maxKeys 1: the second definition is over the limit.
    const std::vector<std::uint8_t> twoKeys{0xB2, 0x03, 'x', 0x40, 0x03, 'y', 0x41};
    Reader keys{asBytes(twoKeys), ReadLimits{}.withMaxKeys(1)};
    BINJSON2_REQUIRE(keys.beginObject().has_value());
    const auto firstKey = keys.readKey();
    BINJSON2_REQUIRE(firstKey.has_value() && *firstKey == "x");
    BINJSON2_CHECK(keys.readInt64().has_value());
    expectFailure(keys.readKey(), ErrorCode::LimitExceeded, LimitKind::Keys, 4,
                  "second key with maxKeys 1");

    // A StringDef over the string-table limit is reported at its tag.
    const std::vector<std::uint8_t> def{0x0A, 0x01, 'a'};
    Reader strings{asBytes(def), ReadLimits{}.withMaxStrings(0)};
    expectFailure(strings.readStringView(), ErrorCode::LimitExceeded, LimitKind::Strings, 0,
                  "StringDef with maxStrings 0");
}

BINJSON2_TEST(reader_validate_utf8_toggle)
{
    const std::vector<std::uint8_t> invalid{0x81, 0xFF};

    Reader strict{asBytes(invalid)};
    expectFailure(strict.readStringView(), ErrorCode::InvalidUtf8, LimitKind::None, 1,
                  "0xFF in a FixStr");

    Reader lenient{asBytes(invalid), ReadLimits{}.withValidateUtf8(false)};
    const auto view = lenient.readStringView();
    BINJSON2_REQUIRE(view.has_value());
    BINJSON2_CHECK(view->size() == 1);
    BINJSON2_CHECK(static_cast<unsigned char>((*view)[0]) == 0xFF);
    // Zero-copy: the view points into the caller's buffer, not a decoded copy.
    BINJSON2_CHECK(view->data() == reinterpret_cast<const char*>(invalid.data() + 1));
    BINJSON2_CHECK(lenient.finish().has_value());
}

BINJSON2_TEST(reader_trailing_bytes_and_prefixes)
{
    const std::vector<std::uint8_t> doubled{0x40, 0x40};
    Reader trailing{asBytes(doubled)};
    BINJSON2_CHECK(trailing.readInt64().has_value());
    BINJSON2_CHECK(trailing.isComplete());
    expectFailure(trailing.finish(), ErrorCode::TrailingBytes, LimitKind::None, 1,
                  "second value after the root");

    // One representative document through every truncation point.
    const std::array<Byte, 16> guid{0x33, 0x22, 0x11, 0x00, 0x55, 0x44, 0x77, 0x66,
                                    0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    const std::uint8_t floatData[8] = {0x00, 0x00, 0x80, 0x3F, 0x00, 0x00, 0x00, 0xC0};
    const std::uint8_t record[4] = {0xDE, 0xAD, 0xBE, 0xEF};
    const std::uint8_t payload[3] = {0xAA, 0xBB, 0xCC};

    Writer writer;
    writer.beginArray(9);
    writer.writeUInt64(UInt64{1} << 63);
    writer.writeString("hello");
    writer.writeBinary(Bytes{payload, 3});
    writer.beginObject(1);
    writer.key("k");
    writer.writeNull();
    writer.endObject();
    writer.writeGuid(Bytes{guid.data(), guid.size()});
    writer.writeTimestamp(1793440800000);
    writer.writeTypedArrayRaw(ElementType::Float32, 2, Bytes{floatData, 8});
    writer.writeStructRaw(1, Bytes{record, 4});
    writer.writeExtensionRaw(40, Bytes{payload, 3});
    writer.endArray();
    const ByteVector document = writer.takeBytes();

    Reader complete{Bytes{document.data(), document.size()}};
    BINJSON2_CHECK(firstFailure(complete).code() == ErrorCode::None);

    for (Size prefix = 0; prefix < document.size(); ++prefix)
    {
        Reader reader{Bytes{document.data(), prefix}};
        const Error error = firstFailure(reader);
        BINJSON2_CHECK_MSG(error.code() == ErrorCode::Truncated,
                           "prefix of " + std::to_string(prefix) + " bytes: expected Truncated, got " +
                               std::string{error.to_string()});
    }
}

// ---------------------------------------------------------------------------- tables

BINJSON2_TEST(reader_key_and_string_tables)
{
    // Keys are defined once per root and referenced by later objects, even in sibling fields.
    Writer writer;
    writer.beginArray(2);
    writer.beginObject(1);
    writer.key("x");
    writer.writeInt64(1);
    writer.endObject();
    writer.beginObject(1);
    writer.key("x");
    writer.writeInt64(2);
    writer.endObject();
    writer.endArray();
    const ByteVector repeatedKeys = writer.takeBytes();

    Reader keys{Bytes{repeatedKeys.data(), repeatedKeys.size()}};
    BINJSON2_REQUIRE(keys.beginArray().has_value());
    BINJSON2_REQUIRE(keys.beginObject().has_value());
    const auto key1 = keys.readKey();
    BINJSON2_REQUIRE(key1.has_value() && *key1 == "x");
    const auto value1 = keys.readInt64();
    BINJSON2_REQUIRE(value1.has_value() && *value1 == 1);
    BINJSON2_CHECK(keys.endObject().has_value());
    BINJSON2_REQUIRE(keys.beginObject().has_value());
    const auto key2 = keys.readKey();
    BINJSON2_REQUIRE(key2.has_value() && *key2 == "x");
    const auto value2 = keys.readInt64();
    BINJSON2_REQUIRE(value2.has_value() && *value2 == 2);
    BINJSON2_CHECK(keys.endObject().has_value());
    BINJSON2_CHECK(keys.endArray().has_value());
    BINJSON2_CHECK(keys.finish().has_value());

    // A StringDef followed by two references.
    const std::vector<std::uint8_t> interned{0xA3, 0x0A, 0x03, 'a', 'b', 'c',
                                              0x09, 0x00, 0x09, 0x00};
    Reader strings{asBytes(interned)};
    BINJSON2_REQUIRE(strings.beginArray().has_value());
    for (int index = 0; index < 3; ++index)
    {
        const auto text = strings.readStringView();
        BINJSON2_REQUIRE(text.has_value() && *text == "abc");
    }
    BINJSON2_CHECK(strings.endArray().has_value());
    BINJSON2_CHECK(strings.finish().has_value());

    // The empty key is valid.
    const std::vector<std::uint8_t> emptyKey{0xB1, 0x01, 0x41};
    Reader empty{asBytes(emptyKey)};
    BINJSON2_REQUIRE(empty.beginObject().has_value());
    const auto key = empty.readKey();
    BINJSON2_REQUIRE(key.has_value() && key->empty());
    BINJSON2_CHECK(empty.readInt64().has_value());
    BINJSON2_CHECK(empty.endObject().has_value());
    BINJSON2_CHECK(empty.finish().has_value());

    // Errors.
    const std::vector<std::uint8_t> duplicateKey{0xB2, 0x03, 'x', 0x40, 0x00, 0x41};
    Reader duplicate{asBytes(duplicateKey)};
    BINJSON2_REQUIRE(duplicate.beginObject().has_value());
    BINJSON2_CHECK(duplicate.readKey().has_value());
    BINJSON2_CHECK(duplicate.readInt64().has_value());
    expectFailure(duplicate.readKey(), ErrorCode::DuplicateKey, LimitKind::None, 4,
                  "same key twice in one object");

    const std::vector<std::uint8_t> duplicateDefinition{0xA2, 0xB1, 0x03, 'x', 0x40,
                                                        0xB1, 0x03, 'x', 0x41};
    Reader definition{asBytes(duplicateDefinition)};
    BINJSON2_REQUIRE(definition.beginArray().has_value());
    BINJSON2_REQUIRE(definition.beginObject().has_value());
    BINJSON2_CHECK(definition.readKey().has_value());
    BINJSON2_CHECK(definition.readInt64().has_value());
    BINJSON2_CHECK(definition.endObject().has_value());
    BINJSON2_REQUIRE(definition.beginObject().has_value());
    expectFailure(definition.readKey(), ErrorCode::DuplicateKeyDefinition, LimitKind::None, 6,
                  "key defined twice in one root");

    const std::vector<std::uint8_t> keyIndex{0xB1, 0x02, 0x40};
    Reader keyRange{asBytes(keyIndex)};
    BINJSON2_REQUIRE(keyRange.beginObject().has_value());
    expectFailure(keyRange.readKey(), ErrorCode::KeyIndexOutOfRange, LimitKind::None, 1,
                  "key index into an empty table");

    const std::vector<std::uint8_t> stringIndex{0x09, 0x00};
    Reader stringRange{asBytes(stringIndex)};
    expectFailure(stringRange.readStringView(), ErrorCode::StringIndexOutOfRange,
                  LimitKind::None, 0, "string index into an empty table");
}

// ---------------------------------------------------------------------------- typed arrays

BINJSON2_TEST(reader_typed_array_validation)
{
    // Valid bool bits, 10 elements.
    const std::vector<std::uint8_t> boolArray{0x0E, 0x01, 0x0A, 0x02, 0x0D, 0x03};
    Reader boolReader{asBytes(boolArray)};
    const auto boolView = boolReader.readTypedArray();
    BINJSON2_REQUIRE(boolView.has_value());
    BINJSON2_CHECK(boolView->elementType == ElementType::Bool);
    BINJSON2_CHECK(boolView->count == 10);
    BINJSON2_CHECK(boolView->data.size() == 2);
    BINJSON2_CHECK(boolReader.finish().has_value());

    // Unused high bits set is TypedArrayLengthMismatch at the last data byte.
    const std::vector<std::uint8_t> boolPadding{0x0E, 0x01, 0x01, 0x01, 0x02};
    Reader padding{asBytes(boolPadding)};
    expectFailure(padding.readTypedArray(), ErrorCode::TypedArrayLengthMismatch, LimitKind::None,
                  4, "bool padding bits");

    // Fixed element sizes.
    const std::vector<std::uint8_t> f32Length{0x0E, 0x03, 0x02, 0x07, 0, 0, 0, 0, 0, 0, 0};
    Reader f32{asBytes(f32Length)};
    expectFailure(f32.readTypedArray(), ErrorCode::TypedArrayLengthMismatch, LimitKind::None, 3,
                  "two f32 elements with 7 bytes");

    const std::vector<std::uint8_t> f64Length{0x0E, 0x04, 0x01, 0x07, 0, 0, 0, 0, 0, 0, 0};
    Reader f64{asBytes(f64Length)};
    expectFailure(f64.readTypedArray(), ErrorCode::TypedArrayLengthMismatch, LimitKind::None, 3,
                  "one f64 element with 7 bytes");

    std::vector<std::uint8_t> guidLength{0x0E, 0x06, 0x01, 0x0F};
    guidLength.resize(4 + 15, 0);
    Reader guidReader{asBytes(guidLength)};
    expectFailure(guidReader.readTypedArray(), ErrorCode::TypedArrayLengthMismatch,
                  LimitKind::None, 3, "one guid element with 15 bytes");

    // Int data that does not consume the declared length.
    const std::vector<std::uint8_t> intLeftover{0x0E, 0x02, 0x01, 0x02, 0x40, 0x00};
    Reader intReader{asBytes(intLeftover)};
    expectFailure(intReader.readTypedArray(), ErrorCode::TypedArrayLengthMismatch,
                  LimitKind::None, 3, "one int element with a leftover byte");

    // A varint longer than 64 bits inside the data is VarintOverflow at the element start.
    std::vector<std::uint8_t> intOverflow{0x0E, 0x02, 0x01, 0x0B};
    intOverflow.resize(4 + 11, 0x80);
    Reader overflow{asBytes(intOverflow)};
    expectFailure(overflow.readTypedArray(), ErrorCode::VarintOverflow, LimitKind::None, 4,
                  "11-byte varint in typed int data");

    // String data: exact consumption, lengths and UTF-8.
    const std::vector<std::uint8_t> stringLeftover{0x0E, 0x05, 0x01, 0x03, 0x01, 'a', 'b'};
    Reader stringReader{asBytes(stringLeftover)};
    expectFailure(stringReader.readTypedArray(), ErrorCode::TypedArrayLengthMismatch,
                  LimitKind::None, 3, "one string element with a leftover byte");

    const std::vector<std::uint8_t> stringUtf8{0x0E, 0x05, 0x01, 0x02, 0x01, 0xFF};
    Reader stringUtf8Reader{asBytes(stringUtf8)};
    expectFailure(stringUtf8Reader.readTypedArray(), ErrorCode::InvalidUtf8, LimitKind::None, 5,
                  "invalid UTF-8 in typed string data");

    const std::vector<std::uint8_t> stringLength{0x0E, 0x05, 0x01, 0x03, 0x04, 'a', 'b', 'c'};
    Reader stringLengthReader{asBytes(stringLength)};
    expectFailure(stringLengthReader.readTypedArray(), ErrorCode::TypedArrayLengthMismatch,
                  LimitKind::None, 3, "typed string longer than its declared data");

    // Element type byte and header checks.
    const std::vector<std::uint8_t> unknownElement{0x0E, 0x07, 0x00, 0x00};
    Reader unknown{asBytes(unknownElement)};
    expectFailure(unknown.readTypedArray(), ErrorCode::BadElementType, LimitKind::None, 1,
                  "element type 7");

    const std::vector<std::uint8_t> missingElement{0x0E};
    Reader missing{asBytes(missingElement)};
    expectFailure(missing.readTypedArray(), ErrorCode::Truncated, LimitKind::None, 1,
                  "typed array without an element type");

    const std::vector<std::uint8_t> countLimit{0x0E, 0x02, 0x03, 0x00};
    Reader countReader{asBytes(countLimit), ReadLimits{}.withMaxContainerCount(2)};
    expectFailure(countReader.readTypedArray(), ErrorCode::LimitExceeded,
                  LimitKind::ContainerCount, 2, "typed array count limit");

    const std::vector<std::uint8_t> lengthLimit{0x0E, 0x03, 0x00, 0x05};
    Reader lengthReader{asBytes(lengthLimit), ReadLimits{}.withMaxBinaryBytes(4)};
    expectFailure(lengthReader.readTypedArray(), ErrorCode::LimitExceeded,
                  LimitKind::BinaryBytes, 3, "typed array byte length limit");

    // A valid f32 pair: the view exposes the exact bytes.
    const std::vector<std::uint8_t> f32Valid{0x0E, 0x03, 0x02, 0x08, 0x00, 0x00, 0x80, 0x3F,
                                             0x00, 0x00, 0x00, 0xC0};
    Reader f32Reader{asBytes(f32Valid)};
    const auto f32View = f32Reader.readTypedArray();
    BINJSON2_REQUIRE(f32View.has_value());
    BINJSON2_CHECK(f32View->elementType == ElementType::Float32);
    BINJSON2_CHECK(f32View->count == 2);
    BINJSON2_CHECK(f32View->data.size() == 8);
    BINJSON2_CHECK(f32Reader.finish().has_value());

    // A valid string pair, decoded through the typed model.
    const std::vector<std::uint8_t> stringValid{0x0E, 0x05, 0x02, 0x05, 0x02, 'a', 'b',
                                                0x01, 'c'};
    Reader stringValidReader{asBytes(stringValid)};
    const VectorSet emptySet{};
    const TypedValue decoded = test_support::readTypedValue(stringValidReader, emptySet);
    BINJSON2_CHECK(decoded == TypedValue::typedArray("string", {TypedValue::string("ab"),
                                                                TypedValue::string("c")}));
    BINJSON2_CHECK(stringValidReader.finish().has_value());
}

// ---------------------------------------------------------------------------- registered types (raw)

BINJSON2_TEST(reader_raw_registered_types)
{
    const std::vector<std::uint8_t> structBytes{0x10, 0x01, 0x04, 0xDE, 0xAD, 0xBE, 0xEF};
    Reader structReader{asBytes(structBytes)};
    const auto structView = structReader.readStruct();
    BINJSON2_REQUIRE(structView.has_value());
    BINJSON2_CHECK(structView->typeId == 1);
    BINJSON2_CHECK(structView->record.size() == 4);
    BINJSON2_CHECK(structView->record[0] == 0xDE);
    BINJSON2_CHECK(structReader.finish().has_value());

    const std::vector<std::uint8_t> emptyStruct{0x10, 0x01, 0x00};
    Reader emptyStructReader{asBytes(emptyStruct)};
    const auto emptyView = emptyStructReader.readStruct();
    BINJSON2_REQUIRE(emptyView.has_value() && emptyView->record.empty());
    BINJSON2_CHECK(emptyStructReader.finish().has_value());

    std::vector<std::uint8_t> blockBytes{0x0F, 0x02, 0x04, 0x02};
    for (std::uint8_t value = 0; value < 8; ++value)
    {
        blockBytes.push_back(value);
    }
    Reader blockReader{asBytes(blockBytes)};
    const auto blockView = blockReader.readBlock();
    BINJSON2_REQUIRE(blockView.has_value());
    BINJSON2_CHECK(blockView->typeId == 2);
    BINJSON2_CHECK(blockView->recordSize == 4);
    BINJSON2_CHECK(blockView->count == 2);
    BINJSON2_CHECK(blockView->data.size() == 8);
    BINJSON2_CHECK(blockView->data[7] == 7);
    BINJSON2_CHECK(blockReader.finish().has_value());

    const std::vector<std::uint8_t> emptyBlock{0x0F, 0x02, 0x04, 0x00};
    Reader emptyBlockReader{asBytes(emptyBlock)};
    const auto emptyBlockView = emptyBlockReader.readBlock();
    BINJSON2_REQUIRE(emptyBlockView.has_value() && emptyBlockView->count == 0 &&
                     emptyBlockView->data.empty());
    BINJSON2_CHECK(emptyBlockReader.finish().has_value());

    const std::vector<std::uint8_t> extension{0x11, 0x28, 0x03, 0xAA, 0xBB, 0xCC};
    Reader extensionReader{asBytes(extension)};
    const auto extensionView = extensionReader.readExtension();
    BINJSON2_REQUIRE(extensionView.has_value());
    BINJSON2_CHECK(extensionView->typeId == 40);
    BINJSON2_CHECK(extensionView->payload.size() == 3);
    BINJSON2_CHECK(extensionView->payload[2] == 0xCC);
    BINJSON2_CHECK(extensionReader.finish().has_value());

    // Type id 0 is BadTag for every registered kind.
    const std::vector<std::uint8_t> zeroStruct{0x10, 0x00, 0x00};
    Reader zeroStructReader{asBytes(zeroStruct)};
    expectFailure(zeroStructReader.readStruct(), ErrorCode::BadTag, LimitKind::None, 1,
                  "struct type id 0");

    const std::vector<std::uint8_t> zeroBlock{0x0F, 0x00, 0x01, 0x00};
    Reader zeroBlockReader{asBytes(zeroBlock)};
    expectFailure(zeroBlockReader.readBlock(), ErrorCode::BadTag, LimitKind::None, 1,
                  "block type id 0");

    const std::vector<std::uint8_t> zeroExtension{0x11, 0x00, 0x00};
    Reader zeroExtensionReader{asBytes(zeroExtension)};
    expectFailure(zeroExtensionReader.readExtension(), ErrorCode::BadTag, LimitKind::None, 1,
                  "extension type id 0");

    // Above 2^31-1: the C# id space is a positive int.
    const std::vector<std::uint8_t> bigId{0x10, 0x80, 0x80, 0x80, 0x80, 0x08, 0x00};
    Reader bigIdReader{asBytes(bigId)};
    expectFailure(bigIdReader.readStruct(), ErrorCode::BadTag, LimitKind::None, 1,
                  "struct type id 2^31");

    // Block limits and truncation.
    std::vector<std::uint8_t> blockLimit{0x0F, 0x02, 0x04, 0x02, 0, 0, 0, 0, 0, 0, 0, 0};
    Reader blockBinary{asBytes(blockLimit), ReadLimits{}.withMaxBinaryBytes(4)};
    expectFailure(blockBinary.readBlock(), ErrorCode::LimitExceeded, LimitKind::BinaryBytes, 2,
                  "block bytes over maxBinaryBytes");

    Reader blockCount{asBytes(blockLimit), ReadLimits{}.withMaxContainerCount(1)};
    expectFailure(blockCount.readBlock(), ErrorCode::LimitExceeded, LimitKind::ContainerCount,
                  3, "block records over maxContainerCount");

    std::vector<std::uint8_t> blockShort{0x0F, 0x02, 0x04, 0x02, 0, 0, 0, 0};
    Reader blockTruncated{asBytes(blockShort)};
    expectFailure(blockTruncated.readBlock(), ErrorCode::Truncated, LimitKind::None, 2,
                  "block shorter than its records");

    // Wrong tag for a typed read is TypeMismatch; a reserved tag is ReservedTag.
    const std::vector<std::uint8_t> fixInt{0x40};
    Reader wrongTag{asBytes(fixInt)};
    expectFailure(wrongTag.readStruct(), ErrorCode::TypeMismatch, LimitKind::None, 0,
                  "struct read on an int");

    const std::vector<std::uint8_t> reserved{0x14};
    Reader reservedReader{asBytes(reserved)};
    expectFailure(reservedReader.readBlock(), ErrorCode::ReservedTag, LimitKind::None, 0,
                  "block read on a reserved tag");
}

BINJSON2_TEST(reader_guid_timestamp_and_scalars)
{
    std::vector<std::uint8_t> guidBytes{0x12};
    for (std::uint8_t value = 0; value < 16; ++value)
    {
        guidBytes.push_back(value);
    }
    Reader guidReader{asBytes(guidBytes)};
    const auto guid = guidReader.readGuid();
    BINJSON2_REQUIRE(guid.has_value());
    for (Size index = 0; index < 16; ++index)
    {
        BINJSON2_CHECK((*guid)[index] == index);
    }
    BINJSON2_CHECK(guidReader.finish().has_value());

    std::vector<std::uint8_t> shortGuid{0x12};
    shortGuid.resize(15, 0);
    Reader shortGuidReader{asBytes(shortGuid)};
    expectFailure(shortGuidReader.readGuid(), ErrorCode::Truncated, LimitKind::None, 0,
                  "guid with 15 bytes");

    const std::vector<std::uint8_t> timestamp{0x13, 0x06};
    Reader timestampReader{asBytes(timestamp)};
    const auto milliseconds = timestampReader.readTimestamp();
    BINJSON2_REQUIRE(milliseconds.has_value() && *milliseconds == 3);
    BINJSON2_CHECK(timestampReader.finish().has_value());

    const std::vector<std::uint8_t> negativeTimestamp{0x13, 0x01};
    Reader negativeReader{asBytes(negativeTimestamp)};
    const auto negative = negativeReader.readTimestamp();
    BINJSON2_REQUIRE(negative.has_value() && *negative == -1);

    const std::vector<std::uint8_t> integerTag{0x40};
    Reader wrongTimestamp{asBytes(integerTag)};
    expectFailure(wrongTimestamp.readTimestamp(), ErrorCode::TypeMismatch, LimitKind::None, 0,
                  "timestamp read on an int");

    // Integer range and wrong-tag errors.
    const std::vector<std::uint8_t> twoTo63{0x04, 0x80, 0x80, 0x80, 0x80,
                                            0x80, 0x80, 0x80, 0x80, 0x80, 0x01};
    Reader bigReader{asBytes(twoTo63)};
    expectFailure(bigReader.readInt64(), ErrorCode::NumberOutOfRange, LimitKind::None, 0,
                  "2^63 read as Int64");

    Reader bigUnsignedReader{asBytes(twoTo63)};
    const auto bigUnsigned = bigUnsignedReader.readUInt64();
    BINJSON2_REQUIRE(bigUnsigned.has_value() && *bigUnsigned == (UInt64{1} << 63));

    const std::vector<std::uint8_t> negativeFix{0xFF};
    Reader negativeFixReader{asBytes(negativeFix)};
    expectFailure(negativeFixReader.readUInt64(), ErrorCode::NumberOutOfRange, LimitKind::None, 0,
                  "-1 read as UInt64");

    const std::vector<std::uint8_t> smallUIntBig{0x04, 0x01};
    Reader smallBigReader{asBytes(smallUIntBig)};
    expectFailure(smallBigReader.readInt64(), ErrorCode::BadTag, LimitKind::None, 0,
                  "UIntBig below 2^63");

    const std::vector<std::uint8_t> falseValue{0x01};
    Reader nullReader{asBytes(falseValue)};
    expectFailure(nullReader.readNull(), ErrorCode::TypeMismatch, LimitKind::None, 0,
                  "null read on false");

    const std::vector<std::uint8_t> nullValue{0x00};
    Reader boolReader{asBytes(nullValue)};
    expectFailure(boolReader.readBool(), ErrorCode::TypeMismatch, LimitKind::None, 0,
                  "bool read on null");
}

BINJSON2_TEST(reader_peek_tag_does_not_consume)
{
    const std::vector<std::uint8_t> data{0x03, 0xD8, 0x04}; // int 300
    Reader reader{asBytes(data)};

    const auto first = reader.peekTag();
    BINJSON2_REQUIRE(first.has_value());
    BINJSON2_CHECK(*first == 0x03);
    BINJSON2_CHECK(reader.position() == 0);
    BINJSON2_CHECK(!reader.isComplete());

    const auto second = reader.peekTag();
    BINJSON2_REQUIRE(second.has_value());
    BINJSON2_CHECK(*second == 0x03);
    BINJSON2_CHECK(reader.position() == 0);

    const auto value = reader.readInt64();
    BINJSON2_REQUIRE(value.has_value() && *value == 300);
    BINJSON2_CHECK(reader.position() == 3);
    BINJSON2_CHECK(reader.isComplete());
    BINJSON2_CHECK(reader.finish().has_value());
}

// ---------------------------------------------------------------------------- skipping

// The first error skipValue (plus finish) reports for one value, or None when it accepts it.
[[nodiscard]] Error firstSkipFailure(Reader& reader)
{
    if (const Status skipped = reader.skipValue(); !skipped)
    {
        return skipped.error();
    }
    const Status finished = reader.finish();
    return finished ? Error{ErrorCode::None} : finished.error();
}

BINJSON2_TEST(reader_skip_all_values)
{
    const VectorSet set = test_support::loadVectorSet("values.json");
    const std::vector<ValueCase> cases = test_support::loadValueCases(set);

    Size passed = 0;
    for (const ValueCase& testCase : cases)
    {
        Reader reader{asBytes(testCase.expected)};
        const Status skipped = reader.skipValue();
        if (!skipped)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": skipValue failed: " +
                                          std::string{skipped.error().to_string()});
            continue;
        }
        if (!reader.isComplete() ||
            reader.position() != static_cast<Int64>(testCase.expected.size()))
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": skipValue did not consume the value");
            continue;
        }
        const Status finished = reader.finish();
        if (!finished)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": finish() failed: " +
                                          std::string{finished.error().to_string()});
            continue;
        }
        ++passed;
    }

    std::printf("values.json skip: %zu/%zu cases matched\n", passed, cases.size());
    BINJSON2_CHECK_MSG(cases.size() == 55, "values.json should have 55 cases");
    BINJSON2_CHECK_MSG(passed == cases.size(),
                       "skipValue did not consume every values.json case");
}

BINJSON2_TEST(reader_skip_invalid_conformance)
{
    const VectorSet set = test_support::loadVectorSet("invalid.json");
    const std::vector<InvalidCase> cases = test_support::loadInvalidCases(set);

    Size valueCases = 0;
    Size checked = 0;
    Size passed = 0;

    for (const InvalidCase& testCase : cases)
    {
        if (testCase.root != RootKind::Value)
        {
            continue;
        }
        ++valueCases;

        if (testCase.registry)
        {
            // struct_size_mismatch/block_size_mismatch need PORT-012; skipValue has no registry.
            continue;
        }
        ++checked;

        Reader reader{asBytes(testCase.input), test_support::limitsFor(testCase)};
        const Error actual = firstSkipFailure(reader);
        const bool matches = actual.code() == testCase.error &&
                             (testCase.limit == LimitKind::None ||
                              actual.limit() == testCase.limit);
        if (matches)
        {
            ++passed;
            continue;
        }

        BINJSON2_CHECK_MSG(false, testCase.name + ": expected " +
                                     expectedText(testCase.error, testCase.limit, -1) +
                                     ", got " + std::string{actual.to_string()});
    }

    std::printf("invalid.json value roots through skipValue: %zu/%zu matched\n", passed,
                checked);
    BINJSON2_CHECK_MSG(valueCases == 27, "invalid.json should have 27 value-root cases");
    BINJSON2_CHECK_MSG(checked == 25, "25 of the 27 value-root cases must be covered");
    BINJSON2_CHECK_MSG(passed == checked,
                       "skipValue did not report the expected error for every covered case");
}

BINJSON2_TEST(reader_skip_nested_containers)
{
    Writer writer;
    writer.beginArray(3);
    writer.beginObject(2);
    writer.key("a");
    writer.beginArray(2);
    writer.writeInt64(1);
    writer.writeInt64(2);
    writer.endArray();
    writer.key("b");
    writer.beginObject(1);
    writer.key("c");
    writer.writeString("x");
    writer.endObject();
    writer.endObject();
    writer.writeNull();
    writer.beginArray(0);
    writer.endArray();
    writer.endArray();
    const ByteVector document = writer.takeBytes();

    Reader whole{Bytes{document.data(), document.size()}};
    const Status skipped = whole.skipValue();
    BINJSON2_REQUIRE_MSG(skipped.has_value(),
                         "skipValue failed: " + std::string{skipped.error().to_string()});
    BINJSON2_CHECK(whole.isComplete());
    BINJSON2_CHECK(whole.position() == static_cast<Int64>(document.size()));
    BINJSON2_CHECK(whole.finish().has_value());

    // Skipping one element inside a container leaves the enclosing frame advanced.
    Reader partial{Bytes{document.data(), document.size()}};
    const auto count = partial.beginArray();
    BINJSON2_REQUIRE(count.has_value() && *count == 3);
    BINJSON2_CHECK(partial.skipValue().has_value());
    BINJSON2_CHECK(partial.readNull().has_value());
    BINJSON2_CHECK(partial.skipValue().has_value());
    BINJSON2_CHECK(partial.endArray().has_value());
    BINJSON2_CHECK(partial.finish().has_value());

    // Skipping a field value after its key, then reading the next field normally.
    Writer objectWriter;
    objectWriter.beginObject(2);
    objectWriter.key("a");
    objectWriter.beginArray(2);
    objectWriter.writeInt64(1);
    objectWriter.writeInt64(2);
    objectWriter.endArray();
    objectWriter.key("b");
    objectWriter.writeString("x");
    objectWriter.endObject();
    const ByteVector object = objectWriter.takeBytes();

    Reader objectReader{Bytes{object.data(), object.size()}};
    const auto fields = objectReader.beginObject();
    BINJSON2_REQUIRE(fields.has_value() && *fields == 2);
    const auto firstKey = objectReader.readKey();
    BINJSON2_REQUIRE(firstKey.has_value() && *firstKey == "a");
    BINJSON2_CHECK(objectReader.skipValue().has_value());
    const auto secondKey = objectReader.readKey();
    BINJSON2_REQUIRE(secondKey.has_value() && *secondKey == "b");
    const auto text = objectReader.readStringView();
    BINJSON2_REQUIRE(text.has_value() && *text == "x");
    BINJSON2_CHECK(objectReader.endObject().has_value());
    BINJSON2_CHECK(objectReader.finish().has_value());
}

BINJSON2_TEST(reader_base_offset_reports_absolute_positions)
{
    const std::vector<std::uint8_t> data{0x08, 0x01, 'a', 0x40, 0x40};
    Reader reader{asBytes(data), ReadLimits{}, 1000};
    const auto text = reader.readStringView();
    BINJSON2_REQUIRE(text.has_value() && *text == "a");
    BINJSON2_CHECK(reader.position() == 1003);

    expectFailure(reader.finish(), ErrorCode::TrailingBytes, LimitKind::None, 1003,
                  "finish with a base offset");

    Reader section{asBytes(data), ReadLimits{}, 64};
    expectFailure(section.readNull(), ErrorCode::TypeMismatch, LimitKind::None, 64,
                  "first error with a base offset");
}

} // namespace

int main()
{
    return test_support::runAll();
}

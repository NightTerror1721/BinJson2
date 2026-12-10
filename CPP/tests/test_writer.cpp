#include <binjson2/io/writer.hpp>

#include <binjson2/detail/key_set_stack.hpp>

#include <internal/hex.hpp>
#include <internal/varint.hpp>

#include "support/conformance_cases.hpp"
#include "support/test_support.hpp"
#include "support/typed_value.hpp"
#include "support/writer_typed.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace {

using binjson2::Byte;
using binjson2::ByteVector;
using binjson2::Bytes;
using binjson2::ElementType;
using binjson2::Int64;
using binjson2::Size;
using binjson2::UInt64;
using binjson2::Writer;
using binjson2::WriterOptions;
using test_support::TypedValue;
using test_support::ValueCase;
using test_support::VectorSet;

[[nodiscard]] std::string hexOf(Bytes data)
{
    return binjson2::detail::encodeHex(data);
}

[[nodiscard]] bool sameBytes(Bytes actual, const ByteVector& expected)
{
    return actual.size() == expected.size() &&
           std::equal(actual.begin(), actual.end(), expected.begin());
}

void expectBytes(const ByteVector& actual, const ByteVector& expected, std::string_view what)
{
    BINJSON2_CHECK_MSG(actual == expected, std::string{what} + ": expected " + hexOf(expected) +
                                                ", got " + hexOf(actual));
}

// Builds an expected byte sequence and reserves room for what the caller appends. The extra
// capacity also keeps GCC 15's release optimiser away from a false -Warray-bounds report on
// push_back after an initializer-list construction.
[[nodiscard]] ByteVector bytes(std::initializer_list<Byte> values, Size extraReserve = 0)
{
    ByteVector out{values};
    out.reserve(out.size() + extraReserve);
    return out;
}

void appendText(ByteVector& out, std::string_view text)
{
    for (const char raw : text)
    {
        out.push_back(static_cast<Byte>(raw));
    }
}

// Tag 07 carries a zigzag varint of the integral value; decode it with the reader-side
// primitive so the test does not restate the writer's varint rule.
[[nodiscard]] bool isCompactFloat32(Bytes data, Int64 expected)
{
    if (data.size() < 2 || data[0] != 0x07)
    {
        return false;
    }

    Size position = 1;
    UInt64 raw = 0;
    const auto status = binjson2::detail::tryReadVarint(data, position, raw);
    return status == binjson2::detail::VarintStatus::Ok && position == data.size() &&
           binjson2::detail::unZigzag(raw) == expected;
}

// ---------------------------------------------------------------------------- conformance

BINJSON2_TEST(writer_value_conformance)
{
    const VectorSet set = test_support::loadVectorSet("values.json");
    const std::vector<ValueCase> cases = test_support::loadValueCases(set);

    Size passed = 0;
    for (const ValueCase& testCase : cases)
    {
        Writer writer{WriterOptions{testCase.options.intern}};
        test_support::writeTypedValue(writer, testCase.value, set);
        if (writer.takeBytes() == testCase.expected)
        {
            ++passed;
            continue;
        }

        // Re-encode to report the produced bytes; the first takeBytes() consumed them.
        Writer retry{WriterOptions{testCase.options.intern}};
        test_support::writeTypedValue(retry, testCase.value, set);
        const ByteVector produced = retry.takeBytes();
        BINJSON2_CHECK_MSG(false, "values.json " + testCase.name + ": expected " +
                                     hexOf(testCase.expected) + ", got " + hexOf(produced));
    }

    std::printf("values.json: %zu/%zu cases produced the expected bytes\n", passed,
                cases.size());
    BINJSON2_CHECK_MSG(cases.size() == 55, "values.json should have 55 cases");
    BINJSON2_CHECK_MSG(passed == cases.size(), "not every values.json case encoded canonically");
}

// ---------------------------------------------------------------------------- integers

BINJSON2_TEST(writer_integer_boundaries)
{
    Writer writer;

    writer.writeInt64(63);
    expectBytes(writer.takeBytes(), bytes({0x7F}), "63");

    writer.writeInt64(64);
    expectBytes(writer.takeBytes(), bytes({0x03, 0x80, 0x01}), "64");

    writer.writeInt64(-32);
    expectBytes(writer.takeBytes(), bytes({0xE0}), "-32");

    writer.writeInt64(-33);
    expectBytes(writer.takeBytes(), bytes({0x03, 0x41}), "-33");

    writer.writeInt64(std::numeric_limits<Int64>::min());
    expectBytes(writer.takeBytes(),
                bytes({0x03, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x01}),
                "INT64_MIN");

    writer.writeInt64(std::numeric_limits<Int64>::max());
    expectBytes(writer.takeBytes(),
                bytes({0x03, 0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x01}),
                "INT64_MAX");

    writer.writeUInt64(UInt64{1} << 63);
    expectBytes(writer.takeBytes(),
                bytes({0x04, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x01}),
                "2^63");

    writer.writeUInt64(std::numeric_limits<UInt64>::max());
    expectBytes(writer.takeBytes(),
                bytes({0x04, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x01}),
                "UINT64_MAX");

    // A small unsigned value normalizes to the integer encoding.
    writer.writeUInt64(300);
    expectBytes(writer.takeBytes(), bytes({0x03, 0xD8, 0x04}), "uint 300");
}

// ---------------------------------------------------------------------------- floats

BINJSON2_TEST(writer_float32_canonical)
{
    Writer writer;

    writer.writeFloat32(0.0F);
    expectBytes(writer.takeBytes(), bytes({0x07, 0x00}), "0.0f");

    writer.writeFloat32(3.0F);
    expectBytes(writer.takeBytes(), bytes({0x07, 0x06}), "3.0f");

    writer.writeFloat32(-1000.0F);
    expectBytes(writer.takeBytes(), bytes({0x07, 0xCF, 0x0F}), "-1000.0f");

    // 2^24 is the first float that is not compacted.
    writer.writeFloat32(16777216.0F);
    expectBytes(writer.takeBytes(), bytes({0x05, 0x00, 0x00, 0x80, 0x4B}), "2^24");

    // 2^24 - 1 is still compacted; the payload is the zigzag varint of the value.
    writer.writeFloat32(16777215.0F);
    {
        const ByteVector produced = writer.takeBytes();
        BINJSON2_CHECK_MSG(isCompactFloat32(produced, 16777215), "16777215.0f: " +
                                                                   hexOf(produced));
    }

    writer.writeFloat32(-16777216.0F);
    expectBytes(writer.takeBytes(), bytes({0x05, 0x00, 0x00, 0x80, 0xCB}), "-2^24");

    writer.writeFloat32(-16777215.0F);
    {
        const ByteVector produced = writer.takeBytes();
        BINJSON2_CHECK_MSG(isCompactFloat32(produced, -16777215), "-16777215.0f: " +
                                                                      hexOf(produced));
    }

    writer.writeFloat32(-0.0F);
    expectBytes(writer.takeBytes(), bytes({0x05, 0x00, 0x00, 0x00, 0x80}), "-0.0f");

    writer.writeFloat32(1.5F);
    expectBytes(writer.takeBytes(), bytes({0x05, 0x00, 0x00, 0xC0, 0x3F}), "1.5f");

    writer.writeFloat32(0.1F);
    expectBytes(writer.takeBytes(), bytes({0x05, 0xCD, 0xCC, 0xCC, 0x3D}), "0.1f");

    const auto nanBits = static_cast<binjson2::UInt32>(0x7FC00000u);
    writer.writeFloat32(std::bit_cast<binjson2::Float32>(nanBits));
    {
        const ByteVector produced = writer.takeBytes();
        BINJSON2_REQUIRE(produced.size() == 5);
        BINJSON2_CHECK(produced[0] == 0x05);
        const auto payload = static_cast<binjson2::UInt32>(produced[1]) |
                             (static_cast<binjson2::UInt32>(produced[2]) << 8) |
                             (static_cast<binjson2::UInt32>(produced[3]) << 16) |
                             (static_cast<binjson2::UInt32>(produced[4]) << 24);
        BINJSON2_CHECK(payload == nanBits);
    }

    // Disabling compaction writes every float32 as tag 05.
    Writer plain{WriterOptions{false, 4, 64, false}};
    plain.writeFloat32(3.0F);
    expectBytes(plain.takeBytes(), bytes({0x05, 0x00, 0x00, 0x40, 0x40}), "3.0f uncompacted");
}

BINJSON2_TEST(writer_float64_always_full)
{
    Writer writer;

    writer.writeFloat64(2.0);
    expectBytes(writer.takeBytes(), bytes({0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40}),
                "2.0");

    writer.writeFloat64(0.1);
    expectBytes(writer.takeBytes(), bytes({0x06, 0x9A, 0x99, 0x99, 0x99, 0x99, 0x99, 0xB9, 0x3F}),
                "0.1");

    const auto bits = static_cast<UInt64>(0x7FF8000000000001ull);
    writer.writeFloat64(std::bit_cast<binjson2::Float64>(bits));
    {
        const ByteVector produced = writer.takeBytes();
        BINJSON2_REQUIRE(produced.size() == 9);
        BINJSON2_CHECK(produced[0] == 0x06);
        UInt64 payload = 0;
        for (Size index = 0; index < 8; ++index)
        {
            payload |= static_cast<UInt64>(produced[1 + index]) << (8 * index);
        }
        BINJSON2_CHECK(payload == bits);
    }
}

// ---------------------------------------------------------------------------- strings

BINJSON2_TEST(writer_string_boundaries)
{
    Writer writer;

    writer.writeString("");
    expectBytes(writer.takeBytes(), bytes({0x80}), "empty string");

    const std::string text31(31, 'a');
    ByteVector expected31 = bytes({0x9F}, text31.size());
    appendText(expected31, text31);
    writer.writeString(text31);
    expectBytes(writer.takeBytes(), expected31, "31-byte string");

    const std::string text32(32, 'b');
    ByteVector expected32 = bytes({0x08, 0x20}, text32.size());
    appendText(expected32, text32);
    writer.writeString(text32);
    expectBytes(writer.takeBytes(), expected32, "32-byte string");

    writer.writeBinary(bytes({0xAA}));
    expectBytes(writer.takeBytes(), bytes({0x0B, 0x01, 0xAA}), "binary");

    writer.writeBinary(Bytes{});
    expectBytes(writer.takeBytes(), bytes({0x0B, 0x00}), "empty binary");
}

BINJSON2_TEST(writer_string_interning)
{
    const std::string string64(64, 'x');
    const std::string string65(65, 'y');

    Writer writer{WriterOptions{true}};
    writer.beginArray(6);
    writer.writeString("abc");   // 3 bytes: below internMinBytes, stays a FixStr
    writer.writeString("abcd");  // 4 bytes: first occurrence
    writer.writeString("abcd");  // second occurrence
    writer.writeString(string64); // 64 bytes: last internable length
    writer.writeString(string64); // reference
    writer.writeString(string65); // 65 bytes: above internMaxBytes, tag 08
    writer.endArray();

    ByteVector expected = bytes({0xA6}, 200);
    expected.push_back(0x83);
    appendText(expected, "abc");
    expected.push_back(0x0A);
    expected.push_back(0x04);
    appendText(expected, "abcd");
    expected.push_back(0x09);
    expected.push_back(0x00);
    expected.push_back(0x0A);
    expected.push_back(0x40);
    appendText(expected, string64);
    expected.push_back(0x09);
    expected.push_back(0x01);
    expected.push_back(0x08);
    expected.push_back(0x41);
    appendText(expected, string65);

    expectBytes(writer.takeBytes(), expected, "interning");

    // A custom range interns a three-byte string; the table is per root.
    Writer custom{WriterOptions{true, 3, 4}};
    custom.beginArray(2);
    custom.writeString("abc");
    custom.writeString("abc");
    custom.endArray();
    expectBytes(custom.takeBytes(), bytes({0xA2, 0x0A, 0x03, 0x61, 0x62, 0x63, 0x09, 0x00}),
                "interning custom range");
}

// ---------------------------------------------------------------------------- keys

BINJSON2_TEST(writer_keys)
{
    Writer writer;

    writer.beginObject(1);
    writer.key("");
    writer.writeInt64(1);
    writer.endObject();
    expectBytes(writer.takeBytes(), bytes({0xB1, 0x01, 0x41}), "empty key");

    // Sibling objects share the root key table: definitions first, references afterwards.
    writer.beginArray(2);
    writer.beginObject(2);
    writer.key("x");
    writer.writeInt64(1);
    writer.key("y");
    writer.writeInt64(2);
    writer.endObject();
    writer.beginObject(2);
    writer.key("x");
    writer.writeInt64(3);
    writer.key("y");
    writer.writeInt64(4);
    writer.endObject();
    writer.endArray();
    expectBytes(writer.takeBytes(),
                bytes({0xA2, 0xB2, 0x03, 0x78, 0x41, 0x03, 0x79, 0x42, 0xB2, 0x00, 0x43, 0x02,
                       0x44}),
                "sibling keys");

    // A duplicate key inside one object is a programmer error (asserted). It is deliberately
    // not exercised here: a debug build would abort the test binary.
}

// ---------------------------------------------------------------------------- containers

BINJSON2_TEST(writer_container_boundaries)
{
    Writer writer;

    writer.beginArray(15);
    for (int index = 0; index < 15; ++index)
    {
        writer.writeNull();
    }
    writer.endArray();
    expectBytes(writer.takeBytes(), [&] {
        ByteVector expected = bytes({0xAF}, 15);
        expected.insert(expected.end(), 15, 0x00);
        return expected;
    }(), "15-element array");

    writer.beginArray(16);
    for (int index = 0; index < 16; ++index)
    {
        writer.writeNull();
    }
    writer.endArray();
    expectBytes(writer.takeBytes(), [&] {
        ByteVector expected = bytes({0x0C, 0x10}, 16);
        expected.insert(expected.end(), 16, 0x00);
        return expected;
    }(), "16-element array");
}

BINJSON2_TEST(writer_unknown_counts_are_canonical)
{
    // The reserved header is patched and the content moved back, so an unknown count must
    // produce exactly the known-count bytes (spec/FORMAT.md, section 12.1).
    const auto writeArray = [](bool known) {
        Writer writer;
        if (known)
        {
            writer.beginArray(5);
        }
        else
        {
            writer.beginArray();
        }
        for (int index = 0; index < 5; ++index)
        {
            writer.writeNull();
        }
        writer.endArray();
        return writer.takeBytes();
    };
    expectBytes(writeArray(false), writeArray(true), "unknown-count array of 5");

    const auto writeArray16 = [](bool known) {
        Writer writer;
        if (known)
        {
            writer.beginArray(16);
        }
        else
        {
            writer.beginArray();
        }
        for (int index = 0; index < 16; ++index)
        {
            writer.writeInt64(index);
        }
        writer.endArray();
        return writer.takeBytes();
    };
    expectBytes(writeArray16(false), writeArray16(true), "unknown-count array of 16");

    const auto writeObject = [](bool known) {
        Writer writer;
        if (known)
        {
            writer.beginObject(2);
        }
        else
        {
            writer.beginObject();
        }
        writer.key("a");
        writer.writeNull();
        writer.key("b");
        writer.writeInt64(300);
        writer.endObject();
        return writer.takeBytes();
    };
    expectBytes(writeObject(false), writeObject(true), "unknown-count object");

    // Nested unknown containers move their content independently.
    Writer nested;
    nested.beginArray();
    nested.beginArray();
    nested.writeNull();
    nested.writeNull();
    nested.endArray();
    nested.beginObject();
    nested.key("k");
    nested.writeNull();
    nested.endObject();
    nested.endArray();
    expectBytes(nested.takeBytes(),
                bytes({0xA2, 0xA2, 0x00, 0x00, 0xB1, 0x03, 0x6B, 0x00}), "nested unknown counts");
}

// ---------------------------------------------------------------------------- typed arrays

BINJSON2_TEST(writer_typed_arrays)
{
    Writer writer;

    // bool: three bits, element i in bit i of byte 0.
    const ByteVector boolData = bytes({0x05});
    writer.writeTypedArrayRaw(ElementType::Bool, 3, boolData);
    expectBytes(writer.takeBytes(), bytes({0x0E, 0x01, 0x03, 0x01, 0x05}), "bool typed array");

    writer.writeBoolArray(boolData, 3);
    expectBytes(writer.takeBytes(), bytes({0x0E, 0x01, 0x03, 0x01, 0x05}),
                "writeBoolArray shortcut");

    // int: one zigzag varint per element (0 and -1).
    const ByteVector intData = bytes({0x00, 0x01});
    writer.writeTypedArrayRaw(ElementType::Int, 2, intData);
    expectBytes(writer.takeBytes(), bytes({0x0E, 0x02, 0x02, 0x02, 0x00, 0x01}),
                "int typed array");

    // float32: 4 little-endian bytes per element.
    const ByteVector floatData =
        bytes({0x00, 0x00, 0x80, 0x3F, 0x00, 0x00, 0x00, 0x00});
    writer.writeTypedArrayRaw(ElementType::Float32, 2, floatData);
    ByteVector expectedFloat = bytes({0x0E, 0x03, 0x02, 0x08}, floatData.size());
    expectedFloat.insert(expectedFloat.end(), floatData.begin(), floatData.end());
    expectBytes(writer.takeBytes(), expectedFloat, "float32 typed array");

    // float64: 8 bytes per element.
    const ByteVector float64Data =
        bytes({0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0x3F});
    writer.writeTypedArrayRaw(ElementType::Float64, 1, float64Data);
    ByteVector expectedFloat64 = bytes({0x0E, 0x04, 0x01, 0x08}, float64Data.size());
    expectedFloat64.insert(expectedFloat64.end(), float64Data.begin(), float64Data.end());
    expectBytes(writer.takeBytes(), expectedFloat64, "float64 typed array");

    // string: varint length plus UTF-8 per element ("" and "ab").
    const ByteVector stringData = bytes({0x00, 0x02, 0x61, 0x62});
    writer.writeTypedArrayRaw(ElementType::String, 2, stringData);
    expectBytes(writer.takeBytes(),
                bytes({0x0E, 0x05, 0x02, 0x04, 0x00, 0x02, 0x61, 0x62}), "string typed array");

    // guid: 16 bytes per element.
    ByteVector guidData;
    for (int index = 0; index < 16; ++index)
    {
        guidData.push_back(static_cast<Byte>(index));
    }
    writer.writeTypedArrayRaw(ElementType::Guid, 1, guidData);
    ByteVector expectedGuid = bytes({0x0E, 0x06, 0x01, 0x10}, guidData.size());
    expectedGuid.insert(expectedGuid.end(), guidData.begin(), guidData.end());
    expectBytes(writer.takeBytes(), expectedGuid, "guid typed array");

    // Empty typed array: count and byte length are both zero.
    writer.writeTypedArrayRaw(ElementType::Int, 0, Bytes{});
    expectBytes(writer.takeBytes(), bytes({0x0E, 0x02, 0x00, 0x00}), "empty typed array");

    // Typed-array strings are never interned: after the typed array writes "abcd", a plain
    // string with the same text must still be its first table occurrence (tag 0A).
    const ByteVector internedData = bytes({0x04, 0x61, 0x62, 0x63, 0x64});
    Writer interning{WriterOptions{true}};
    interning.beginArray(2);
    interning.writeTypedArrayRaw(ElementType::String, 1, internedData);
    interning.writeString("abcd");
    interning.endArray();

    ByteVector expectedInterned =
        bytes({0xA2, 0x0E, 0x05, 0x01, 0x05, 0x04, 0x61, 0x62, 0x63, 0x64}, 6);
    expectedInterned.push_back(0x0A);
    expectedInterned.push_back(0x04);
    appendText(expectedInterned, "abcd");
    expectBytes(interning.takeBytes(), expectedInterned,
                "typed-array strings are not interned");
}

// ---------------------------------------------------------------------------- raw registered types

BINJSON2_TEST(writer_raw_registered_types)
{
    Writer writer;

    ByteVector record;
    for (int index = 0; index < 12; ++index)
    {
        record.push_back(static_cast<Byte>(index));
    }
    writer.writeStructRaw(1, record);
    ByteVector expectedStruct = bytes({0x10, 0x01, 0x0C}, record.size());
    expectedStruct.insert(expectedStruct.end(), record.begin(), record.end());
    expectBytes(writer.takeBytes(), expectedStruct, "raw struct");

    ByteVector blockData = record;
    blockData.insert(blockData.end(), record.begin(), record.end());
    writer.writeBlockRaw(2, 12, 2, blockData);
    ByteVector expectedBlock = bytes({0x0F, 0x02, 0x0C, 0x02}, blockData.size());
    expectedBlock.insert(expectedBlock.end(), blockData.begin(), blockData.end());
    expectBytes(writer.takeBytes(), expectedBlock, "raw block");

    writer.writeExtensionRaw(40, bytes({0xDE, 0xAD, 0xBE, 0xEF}));
    expectBytes(writer.takeBytes(), bytes({0x11, 0x28, 0x04, 0xDE, 0xAD, 0xBE, 0xEF}),
                "raw extension");

    // Empty block: recordSize is still written, count is zero.
    writer.writeBlockRaw(1, 12, 0, Bytes{});
    expectBytes(writer.takeBytes(), bytes({0x0F, 0x01, 0x0C, 0x00}), "empty block");
}

// ---------------------------------------------------------------------------- guid and time

BINJSON2_TEST(writer_guid_and_timestamp)
{
    Writer writer;

    ByteVector guid;
    for (int index = 0; index < 16; ++index)
    {
        guid.push_back(static_cast<Byte>(index));
    }
    writer.writeGuid(guid);
    ByteVector expectedGuid = bytes({0x12}, guid.size());
    expectedGuid.insert(expectedGuid.end(), guid.begin(), guid.end());
    expectBytes(writer.takeBytes(), expectedGuid, "guid");

    writer.writeTimestamp(0);
    expectBytes(writer.takeBytes(), bytes({0x13, 0x00}), "timestamp 0");

    writer.writeTimestamp(1);
    expectBytes(writer.takeBytes(), bytes({0x13, 0x02}), "timestamp 1");

    writer.writeTimestamp(-2);
    expectBytes(writer.takeBytes(), bytes({0x13, 0x03}), "timestamp -2");
}

// ---------------------------------------------------------------------------- key set stack

// The writer's duplicate-key guard is a debug assertion, so a normal test binary cannot drive
// the failing path. The shared stack is tested directly with the regression case: a nested
// object using a key first must not hide the outer object's duplicate.
BINJSON2_TEST(writer_key_set_nested_regression)
{
    binjson2::detail::KeySetStack stack;

    stack.push();                 // outer object
    BINJSON2_CHECK(stack.add(0)); // outer key "x"
    stack.push();                 // nested object
    BINJSON2_CHECK(stack.add(0)); // the nested object may reuse "x"
    stack.pop();

    // Before the fix a single per-key stamp was overwritten by the nested object, so this
    // wrongly returned true and let the duplicate through.
    BINJSON2_CHECK(!stack.add(0));
    BINJSON2_CHECK(stack.depth() == 1);
    BINJSON2_CHECK(stack.size() == 1);

    stack.pop();
    BINJSON2_CHECK(stack.depth() == 0);
}

BINJSON2_TEST(writer_key_set_siblings)
{
    binjson2::detail::KeySetStack stack;

    stack.push();
    BINJSON2_CHECK(stack.add(0));
    stack.pop();

    stack.push();
    BINJSON2_CHECK(stack.add(0));
    stack.pop();

    BINJSON2_CHECK(stack.depth() == 0);
    BINJSON2_CHECK(stack.size() == 0);
}

BINJSON2_TEST(writer_key_set_hash_path)
{
    binjson2::detail::KeySetStack stack;
    stack.push();

    for (binjson2::UInt32 index = 0; index < 16; ++index)
    {
        BINJSON2_CHECK(stack.add(index));
    }
    BINJSON2_CHECK(!stack.add(5));  // first lookup through the populated set
    BINJSON2_CHECK(stack.add(16));  // a new key after the set exists
    BINJSON2_CHECK(!stack.add(16));
    stack.pop();

    // The set is cleared and reused by the next object at the same depth.
    stack.push();
    BINJSON2_CHECK(stack.add(0));
    stack.pop();
    BINJSON2_CHECK(stack.depth() == 0);
    BINJSON2_CHECK(stack.size() == 0);
}

BINJSON2_TEST(writer_key_set_reset)
{
    binjson2::detail::KeySetStack stack;
    stack.push();
    BINJSON2_CHECK(stack.add(3));
    stack.push();
    BINJSON2_CHECK(stack.add(7));
    BINJSON2_CHECK(stack.depth() == 2);
    BINJSON2_CHECK(stack.size() == 2);

    stack.reset();
    BINJSON2_CHECK(stack.depth() == 0);
    BINJSON2_CHECK(stack.size() == 0);

    stack.push();
    BINJSON2_CHECK(stack.add(3));
    stack.pop();
}

// ---------------------------------------------------------------------------- options and state

BINJSON2_TEST(writer_options_and_state)
{
    const WriterOptions defaults;
    BINJSON2_CHECK(defaults.isValid());
    BINJSON2_CHECK(!defaults.internStrings());
    BINJSON2_CHECK(defaults.internMinBytes() == 4);
    BINJSON2_CHECK(defaults.internMaxBytes() == 64);
    BINJSON2_CHECK(defaults.compactIntegralFloats());
    BINJSON2_CHECK(defaults.initialCapacity() == 4096);
    BINJSON2_CHECK(defaults.maxDepth() == 128);

    // Zero-length interning and a depth of one are valid. Invalid combinations (a negative
    // minimum, max < min, a zero depth) are a programmer error and are not constructed here.
    const WriterOptions custom(true, 0, 0, false, 0, 1);
    BINJSON2_CHECK(custom.isValid());

    Writer writer;
    BINJSON2_CHECK(!writer.isComplete());
    BINJSON2_CHECK(writer.size() == 0);
    BINJSON2_CHECK(writer.depth() == 0);

    writer.writeInt64(1);
    BINJSON2_CHECK(writer.isComplete());
    BINJSON2_CHECK(writer.size() == 1);
    BINJSON2_CHECK(sameBytes(writer.writtenBytes(), bytes({0x41})));

    const ByteVector taken = writer.takeBytes();
    expectBytes(taken, bytes({0x41}), "takeBytes");
    BINJSON2_CHECK(!writer.isComplete());
    BINJSON2_CHECK(writer.size() == 0);
    BINJSON2_CHECK(writer.depth() == 0);

    // The writer is reusable after takeBytes().
    writer.writeInt64(5);
    expectBytes(writer.takeBytes(), bytes({0x45}), "write after takeBytes");

    // reset() drops a partial value and keeps the writer usable.
    writer.beginArray(2);
    writer.writeNull();
    BINJSON2_CHECK(writer.depth() == 1);
    writer.reset();
    BINJSON2_CHECK(writer.depth() == 0);
    BINJSON2_CHECK(writer.size() == 0);
    BINJSON2_CHECK(!writer.isComplete());
    writer.writeNull();
    expectBytes(writer.takeBytes(), bytes({0x00}), "write after reset");

    // Depth transitions for nested containers.
    writer.beginArray();
    BINJSON2_CHECK(writer.depth() == 1);
    writer.beginObject(1);
    BINJSON2_CHECK(writer.depth() == 2);
    writer.key("a");
    writer.writeNull();
    writer.endObject();
    BINJSON2_CHECK(writer.depth() == 1);
    writer.endArray();
    BINJSON2_CHECK(writer.isComplete());
    expectBytes(writer.takeBytes(), bytes({0xA1, 0xB1, 0x03, 0x61, 0x00}), "nested depth");
}

} // namespace

int main()
{
    return test_support::runAll();
}

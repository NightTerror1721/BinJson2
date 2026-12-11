// Typed-array convenience overloads for Writer and Reader (spec/FORMAT.md section 6,
// PORT-012d, ADR 0013). The cases follow the C# TypedArrayTests for the writer/reader
// conveniences and add the C++ boundary checks: the writer's bytes against the shared vectors
// (never pasted hex), every element type, the numeric conversions, the int32 range and wrong
// element-type errors, and the Into position/None-outcome guarantee.

#include <binjson2/core/errors.hpp>
#include <binjson2/dom/dom_writer.hpp>
#include <binjson2/dom/guid.hpp>
#include <binjson2/dom/typed_array.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/io/element_type.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/io/writer.hpp>
#include <binjson2/io/writer_options.hpp>

#include <internal/hex.hpp>

#include "support/test_support.hpp"
#include "support/vectors.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using binjson2::Byte;
using binjson2::Bytes;
using binjson2::ByteVector;
using binjson2::ElementType;
using binjson2::encodeValue;
using binjson2::ErrorCode;
using binjson2::Float32;
using binjson2::Float64;
using binjson2::Guid;
using binjson2::Int32;
using binjson2::Int64;
using binjson2::Reader;
using binjson2::Result;
using binjson2::Size;
using binjson2::String;
using binjson2::StringView;
using binjson2::TypedArray;
using binjson2::UInt32;
using binjson2::UInt64;
using binjson2::Value;
using binjson2::Writer;

// ---------------------------------------------------------------------------- helpers

template <class Write>
[[nodiscard]] ByteVector encode(Write&& write)
{
    Writer writer;
    write(writer);
    return writer.takeBytes();
}

[[nodiscard]] Bytes bytesOf(const ByteVector& data) noexcept
{
    return Bytes{data.data(), data.size()};
}

[[nodiscard]] ByteVector vectorHex(const test_support::VectorSet& set, StringView name)
{
    for (const test_support::JsonValue& vector : set.vectors)
    {
        const test_support::JsonValue* field = vector.find("name");
        if (field != nullptr && field->isString() && field->asString() == name)
        {
            const auto bytes = binjson2::detail::decodeHex(vector.at("hex").asString());
            if (!bytes)
            {
                throw std::runtime_error("values.json has malformed hex for " + String{name});
            }
            return *bytes;
        }
    }
    throw std::runtime_error("values.json has no " + String{name} + " case");
}

void expectBytes(const ByteVector& actual, const ByteVector& expected, StringView what)
{
    BINJSON2_CHECK_MSG(actual == expected,
                       String{what} + ": expected " + binjson2::detail::encodeHex(bytesOf(expected)) +
                           ", got " + binjson2::detail::encodeHex(bytesOf(actual)));
}

template <class T>
void expectValue(const Result<T>& result, StringView what)
{
    if (!result)
    {
        BINJSON2_CHECK_MSG(false,
                           String{what} + ": unexpected " + String{result.error().to_string()});
    }
}

template <class T>
void expectCode(const Result<T>& result, ErrorCode code, StringView what)
{
    if (result.has_value())
    {
        BINJSON2_CHECK_MSG(false, String{what} + ": expected an error, but the call succeeded");
        return;
    }
    BINJSON2_CHECK_MSG(result.error().code() == code,
                       String{what} + ": expected " + String{binjson2::codeName(code)} + ", got " +
                           String{result.error().to_string()});
}

[[nodiscard]] Guid sampleGuid()
{
    // 00112233-4455-6677-8899-aabbccddeeff in .NET Guid.TryWriteBytes order.
    return Guid{std::array<Byte, Guid::ByteCount>{0x33, 0x22, 0x11, 0x00, 0x55, 0x44, 0x77, 0x66,
                                                  0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE,
                                                  0xFF}};
}

[[nodiscard]] bool sameFloatBits(Float32 left, Float32 right) noexcept
{
    return std::bit_cast<UInt32>(left) == std::bit_cast<UInt32>(right);
}

[[nodiscard]] bool sameDoubleBits(Float64 left, Float64 right) noexcept
{
    return std::bit_cast<UInt64>(left) == std::bit_cast<UInt64>(right);
}

// The shared logical inputs of the writer/reader cases.
const std::array<bool, 10> BoolValues{
    true, false, true, true, false, false, false, false, true, true};
const std::array<Int64, 5> Int64Values{0, -1, 1, 300, std::numeric_limits<Int64>::min()};
const std::array<Float32, 3> Float32Values{1.0F, -0.5F, 3.25F};
const std::array<Float64, 1> Float64Values{0.1};
const std::array<StringView, 3> StringValues{StringView{}, StringView{"ab"},
                                             StringView{"\xC3\xB1"}};
const std::array<Guid, 1> GuidValues{sampleGuid()};

// ---------------------------------------------------------------------------- writer vectors

BINJSON2_TEST(typed_arrays_writer_matches_vectors)
{
    const test_support::VectorSet set = test_support::loadVectorSet("values.json");

    expectBytes(encode([](Writer& writer) {
                    writer.writeArray(std::span<const bool>{BoolValues});
                }),
                vectorHex(set, "tarr_bool"), "bool array");

    expectBytes(encode([](Writer& writer) {
                    writer.writeArray(std::span<const Int64>{Int64Values});
                }),
                vectorHex(set, "tarr_int"), "int64 array");

    expectBytes(encode([](Writer& writer) {
                    writer.writeArray(std::span<const Float32>{Float32Values});
                }),
                vectorHex(set, "tarr_f32"), "float32 array");

    expectBytes(encode([](Writer& writer) {
                    writer.writeArray(std::span<const Float64>{Float64Values});
                }),
                vectorHex(set, "tarr_f64"), "float64 array");

    expectBytes(encode([](Writer& writer) {
                    writer.writeArray(std::span<const StringView>{StringValues});
                }),
                vectorHex(set, "tarr_str"), "string array");

    expectBytes(encode([](Writer& writer) {
                    writer.writeArray(std::span<const Guid>{GuidValues});
                }),
                vectorHex(set, "tarr_guid"), "guid array");

    expectBytes(encode([](Writer& writer) {
                    writer.writeArray(std::span<const Int64>{});
                }),
                vectorHex(set, "tarr_empty"), "empty array");
}

BINJSON2_TEST(typed_arrays_writer_int32_matches_raw_reference)
{
    const std::array<Int32, 6> values{0, -1, 1, 300, std::numeric_limits<Int32>::min(),
                                      std::numeric_limits<Int32>::max()};
    const ByteVector actual = encode([&](Writer& writer) {
        writer.writeArray(std::span<const Int32>{values});
    });

    // A raw reference built independently of the span writer: one zigzag varint per element.
    ByteVector data;
    const auto appendVarint = [&data](UInt64 value) {
        while (value >= 0x80)
        {
            data.push_back(static_cast<Byte>((value & 0x7F) | 0x80));
            value >>= 7;
        }
        data.push_back(static_cast<Byte>(value));
    };
    for (const Int32 value : values)
    {
        const auto bits = static_cast<UInt64>(static_cast<Int64>(value));
        appendVarint((bits << 1) ^ (0 - (bits >> 63)));
    }

    Writer raw;
    raw.writeTypedArrayRaw(ElementType::Int, values.size(), Bytes{data.data(), data.size()});
    expectBytes(actual, raw.takeBytes(), "int32 vs raw reference");

    // The int64 overload encodes the same in-range values identically.
    const std::array<Int64, 6> asInt64Values{0, -1, 1, 300,
                                             std::numeric_limits<Int32>::min(),
                                             std::numeric_limits<Int32>::max()};
    const ByteVector asInt64 = encode([&asInt64Values](Writer& writer) {
        writer.writeArray(std::span<const Int64>{asInt64Values});
    });
    expectBytes(actual, asInt64, "int32 vs int64 span");
}

BINJSON2_TEST(typed_arrays_write_typed_array_dom)
{
    const test_support::VectorSet set = test_support::loadVectorSet("values.json");

    const auto check = [&set](const TypedArray& array, StringView vectorName) {
        const ByteVector viaTyped = encode([&array](Writer& writer) {
            writer.writeTypedArray(array);
        });
        expectBytes(viaTyped, vectorHex(set, vectorName), vectorName);

        // The DOM value path reaches the same encoder.
        const Value value = Value::typedArray(std::make_shared<TypedArray>(array));
        expectBytes(encodeValue(value), viaTyped, String{vectorName} + " through the DOM");
    };

    check(TypedArray::fromBools(std::span<const bool>{BoolValues}), "tarr_bool");
    check(TypedArray::fromInt64(std::span<const Int64>{Int64Values}), "tarr_int");
    check(TypedArray::fromFloat32(std::span<const Float32>{Float32Values}), "tarr_f32");
    check(TypedArray::fromFloat64(std::span<const Float64>{Float64Values}), "tarr_f64");
    check(TypedArray::fromStrings(std::span<const StringView>{StringValues}), "tarr_str");
    check(TypedArray::fromGuids(std::span<const Guid>{GuidValues}), "tarr_guid");

    const TypedArray emptyArray = TypedArray::fromInt64(std::span<const Int64>{});
    expectBytes(encode([&emptyArray](Writer& writer) { writer.writeTypedArray(emptyArray); }),
                vectorHex(set, "tarr_empty"), "empty through writeTypedArray");

    // An Int32-built typed array writes the Int encoding, like the C# FromInt32 / AsInt64Span.
    const std::array<Int32, 4> ints{0, -1, 1, 300};
    const ByteVector viaInt32 = encode([&ints](Writer& writer) {
        writer.writeArray(std::span<const Int32>{ints});
    });
    const ByteVector viaTypedInt32 = encode([&ints](Writer& writer) {
        writer.writeTypedArray(TypedArray::fromInt32(std::span<const Int32>{ints}));
    });
    expectBytes(viaTypedInt32, viaInt32, "fromInt32 through writeTypedArray");
}

BINJSON2_TEST(typed_arrays_writer_empty_and_large)
{
    // Empty, every element type: 0E elementType 00 00.
    const auto emptyHeader = [](ElementType type) {
        return ByteVector{0x0E, static_cast<Byte>(type), 0x00, 0x00};
    };
    expectBytes(encode([](Writer& writer) { writer.writeArray(std::span<const bool>{}); }),
                emptyHeader(ElementType::Bool), "empty bool");
    expectBytes(encode([](Writer& writer) { writer.writeArray(std::span<const Int32>{}); }),
                emptyHeader(ElementType::Int), "empty int32");
    expectBytes(encode([](Writer& writer) { writer.writeArray(std::span<const Int64>{}); }),
                emptyHeader(ElementType::Int), "empty int64");
    expectBytes(encode([](Writer& writer) { writer.writeArray(std::span<const Float32>{}); }),
                emptyHeader(ElementType::Float32), "empty float32");
    expectBytes(encode([](Writer& writer) { writer.writeArray(std::span<const Float64>{}); }),
                emptyHeader(ElementType::Float64), "empty float64");
    expectBytes(encode([](Writer& writer) { writer.writeArray(std::span<const StringView>{}); }),
                emptyHeader(ElementType::String), "empty string");
    expectBytes(encode([](Writer& writer) { writer.writeArray(std::span<const Guid>{}); }),
                emptyHeader(ElementType::Guid), "empty guid");

    // A large int64 array round-trips.
    std::vector<Int64> values(100000);
    for (Size index = 0; index < values.size(); ++index)
    {
        values[index] = static_cast<Int64>(index) - 50000;
    }
    const ByteVector bytes = encode([&values](Writer& writer) {
        writer.writeArray(std::span<const Int64>{values});
    });
    Reader reader{bytesOf(bytes)};
    const Result<std::vector<Int64>> read = reader.readInt64Array();
    expectValue(read, "large int64 array");
    BINJSON2_REQUIRE(read.has_value());
    BINJSON2_CHECK(*read == values);
    BINJSON2_CHECK(reader.finish().has_value());

    // The C# CheckedLength 2 GB bound is a predicate, so it is checked without allocating a
    // huge buffer.
    BINJSON2_CHECK(binjson2::MaxTypedArrayByteLength ==
                   static_cast<Size>(std::numeric_limits<Int32>::max()) - 64);
    BINJSON2_CHECK(binjson2::typedArrayLengthFits(0));
    BINJSON2_CHECK(binjson2::typedArrayLengthFits(binjson2::MaxTypedArrayByteLength));
    BINJSON2_CHECK(!binjson2::typedArrayLengthFits(
        static_cast<UInt64>(binjson2::MaxTypedArrayByteLength) + 1));
}

// ---------------------------------------------------------------------------- reader: typed

BINJSON2_TEST(typed_arrays_reader_typed_arrays)
{
    const std::array<Int32, 5> ints{0, -1, 1, 300, std::numeric_limits<Int32>::max()};
    {
        const ByteVector bytes = encode([&ints](Writer& writer) {
            writer.writeArray(std::span<const Int32>{ints});
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<Int32>> read = reader.readInt32Array();
        expectValue(read, "readInt32Array typed");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_CHECK(std::vector<Int32>(ints.begin(), ints.end()) == *read);
        BINJSON2_CHECK(reader.finish().has_value());
    }
    {
        const ByteVector bytes = encode([](Writer& writer) {
            writer.writeArray(std::span<const Int64>{Int64Values});
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<Int64>> read = reader.readInt64Array();
        expectValue(read, "readInt64Array typed");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_CHECK(std::vector<Int64>(Int64Values.begin(), Int64Values.end()) == *read);
        BINJSON2_CHECK(reader.finish().has_value());
    }
    {
        const ByteVector bytes = encode([](Writer& writer) {
            writer.writeArray(std::span<const Float32>{Float32Values});
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<Float32>> read = reader.readSingleArray();
        expectValue(read, "readSingleArray typed float32");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_REQUIRE(read->size() == Float32Values.size());
        for (Size index = 0; index < Float32Values.size(); ++index)
        {
            BINJSON2_CHECK(sameFloatBits((*read)[index], Float32Values[index]));
        }
        BINJSON2_CHECK(reader.finish().has_value());
    }
    {
        const ByteVector bytes = encode([](Writer& writer) {
            writer.writeArray(std::span<const Float64>{Float64Values});
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<Float64>> read = reader.readDoubleArray();
        expectValue(read, "readDoubleArray typed float64");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_REQUIRE(read->size() == Float64Values.size());
        BINJSON2_CHECK(sameDoubleBits((*read)[0], Float64Values[0]));
        BINJSON2_CHECK(reader.finish().has_value());
    }
    {
        const ByteVector bytes = encode([](Writer& writer) {
            writer.writeArray(std::span<const bool>{BoolValues});
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<bool>> read = reader.readBoolArray();
        expectValue(read, "readBoolArray typed");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_CHECK(std::vector<bool>(BoolValues.begin(), BoolValues.end()) == *read);
        BINJSON2_CHECK(reader.finish().has_value());
    }
    {
        const ByteVector bytes = encode([](Writer& writer) {
            writer.writeArray(std::span<const StringView>{StringValues});
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<String>> read = reader.readStringArray();
        expectValue(read, "readStringArray typed");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_REQUIRE(read->size() == StringValues.size());
        for (Size index = 0; index < StringValues.size(); ++index)
        {
            BINJSON2_CHECK((*read)[index] == String{StringValues[index]});
        }
        BINJSON2_CHECK(reader.finish().has_value());
    }
    {
        const ByteVector bytes = encode([](Writer& writer) {
            writer.writeArray(std::span<const Guid>{GuidValues});
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<Guid>> read = reader.readGuidArray();
        expectValue(read, "readGuidArray typed");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_CHECK(*read == std::vector<Guid>(GuidValues.begin(), GuidValues.end()));
        BINJSON2_CHECK(reader.finish().has_value());
    }
}

// ---------------------------------------------------------------------------- reader: normal

BINJSON2_TEST(typed_arrays_reader_normal_arrays)
{
    // Int32 from a normal array.
    {
        const ByteVector bytes = encode([](Writer& writer) {
            writer.beginArray(3);
            writer.writeInt64(1);
            writer.writeInt64(-2);
            writer.writeInt64(3);
            writer.endArray();
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<Int32>> read = reader.readInt32Array();
        expectValue(read, "readInt32Array normal");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_CHECK(*read == (std::vector<Int32>{1, -2, 3}));
        BINJSON2_CHECK(reader.finish().has_value());
    }
    // Int64 from a normal array.
    {
        const ByteVector bytes = encode([](Writer& writer) {
            writer.beginArray(2);
            writer.writeInt64(std::numeric_limits<Int64>::min());
            writer.writeInt64(std::numeric_limits<Int64>::max());
            writer.endArray();
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<Int64>> read = reader.readInt64Array();
        expectValue(read, "readInt64Array normal");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_CHECK(*read == (std::vector<Int64>{std::numeric_limits<Int64>::min(),
                                                   std::numeric_limits<Int64>::max()}));
        BINJSON2_CHECK(reader.finish().has_value());
    }
    // Single/double from a normal array of numbers.
    {
        const ByteVector bytes = encode([](Writer& writer) {
            writer.beginArray(3);
            writer.writeInt64(1);
            writer.writeFloat32(-2.5F);
            writer.writeFloat64(3.25);
            writer.endArray();
        });
        {
            Reader reader{bytesOf(bytes)};
            const Result<std::vector<Float32>> read = reader.readSingleArray();
            expectValue(read, "readSingleArray normal");
            BINJSON2_REQUIRE(read.has_value());
            BINJSON2_CHECK((*read)[0] == 1.0F);
            BINJSON2_CHECK((*read)[1] == -2.5F);
            BINJSON2_CHECK((*read)[2] == 3.25F);
            BINJSON2_CHECK(reader.finish().has_value());
        }
        {
            Reader reader{bytesOf(bytes)};
            const Result<std::vector<Float64>> read = reader.readDoubleArray();
            expectValue(read, "readDoubleArray normal");
            BINJSON2_REQUIRE(read.has_value());
            BINJSON2_CHECK((*read)[0] == 1.0);
            BINJSON2_CHECK((*read)[1] == -2.5);
            BINJSON2_CHECK((*read)[2] == 3.25);
            BINJSON2_CHECK(reader.finish().has_value());
        }
    }
    // Bool.
    {
        const ByteVector bytes = encode([](Writer& writer) {
            writer.beginArray(2);
            writer.writeBool(true);
            writer.writeBool(false);
            writer.endArray();
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<bool>> read = reader.readBoolArray();
        expectValue(read, "readBoolArray normal");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_CHECK(*read == (std::vector<bool>{true, false}));
        BINJSON2_CHECK(reader.finish().has_value());
    }
    // String.
    {
        const ByteVector bytes = encode([](Writer& writer) {
            writer.beginArray(2);
            writer.writeString("a");
            writer.writeString("\xC3\xB1");
            writer.endArray();
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<String>> read = reader.readStringArray();
        expectValue(read, "readStringArray normal");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_CHECK(*read == (std::vector<String>{"a", "\xC3\xB1"}));
        BINJSON2_CHECK(reader.finish().has_value());
    }
    // Guid, including an empty guid.
    {
        const Guid first = sampleGuid();
        const Guid empty;
        const ByteVector bytes = encode([&first, &empty](Writer& writer) {
            writer.beginArray(2);
            writer.writeGuid(first.bytes());
            writer.writeGuid(empty.bytes());
            writer.endArray();
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<Guid>> read = reader.readGuidArray();
        expectValue(read, "readGuidArray normal");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_CHECK(*read == (std::vector<Guid>{sampleGuid(), Guid{}}));
        BINJSON2_CHECK(reader.finish().has_value());
    }
}

// ---------------------------------------------------------------------------- reader: conversions

BINJSON2_TEST(typed_arrays_reader_numeric_conversions)
{
    // Typed Float32 read as double.
    {
        const ByteVector bytes = encode([](Writer& writer) {
            writer.writeArray(std::span<const Float32>{Float32Values});
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<Float64>> read = reader.readDoubleArray();
        expectValue(read, "float32 as double");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_CHECK((*read)[0] == 1.0);
        BINJSON2_CHECK((*read)[1] == -0.5);
        BINJSON2_CHECK((*read)[2] == 3.25);
        BINJSON2_CHECK(reader.finish().has_value());
    }
    // Typed Int read as single.
    {
        const std::array<Int64, 2> values{3, -4};
        const ByteVector bytes = encode([&values](Writer& writer) {
            writer.writeArray(std::span<const Int64>{values});
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<Float32>> read = reader.readSingleArray();
        expectValue(read, "int as single");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_CHECK(*read == (std::vector<Float32>{3.0F, -4.0F}));
        BINJSON2_CHECK(reader.finish().has_value());
    }
    // Typed Float64 read as single (rounded); typed Int read as double.
    {
        const ByteVector bytes = encode([](Writer& writer) {
            writer.writeArray(std::span<const Float64>{Float64Values});
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<Float32>> read = reader.readSingleArray();
        expectValue(read, "float64 as single");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_CHECK((*read)[0] == static_cast<Float32>(Float64Values[0]));
        BINJSON2_CHECK(reader.finish().has_value());
    }
    {
        const std::array<Int64, 2> values{Int64{1} << 40, -1};
        const ByteVector bytes = encode([&values](Writer& writer) {
            writer.writeArray(std::span<const Int64>{values});
        });
        Reader reader{bytesOf(bytes)};
        const Result<std::vector<Float64>> read = reader.readDoubleArray();
        expectValue(read, "int as double");
        BINJSON2_REQUIRE(read.has_value());
        BINJSON2_CHECK((*read)[0] == static_cast<Float64>(values[0]));
        BINJSON2_CHECK((*read)[1] == -1.0);
        BINJSON2_CHECK(reader.finish().has_value());
    }
}

// ---------------------------------------------------------------------------- reader: errors

BINJSON2_TEST(typed_arrays_reader_errors)
{
    // A typed int element outside the int32 range.
    {
        const std::array<Int64, 2> values{1, Int64{1} << 40};
        const ByteVector bytes = encode([&values](Writer& writer) {
            writer.writeArray(std::span<const Int64>{values});
        });
        Reader reader{bytesOf(bytes)};
        expectCode(reader.readInt32Array(), ErrorCode::NumberOutOfRange,
                   "typed int32 out of range");
        BINJSON2_CHECK(reader.position() == 0); // reset to the value start
    }
    // A normal array's out-of-range element reports at that element and consumes nothing there.
    {
        const ByteVector bytes = encode([](Writer& writer) {
            writer.beginArray(2);
            writer.writeInt64(1);
            writer.writeInt64(Int64{1} << 40);
            writer.endArray();
        });
        Reader reader{bytesOf(bytes)};
        expectCode(reader.readInt32Array(), ErrorCode::NumberOutOfRange,
                   "normal int32 out of range");
        BINJSON2_CHECK(reader.position() == 2); // array tag, fix-int 1; the value starts at 2
    }
    // A typed string array is not an int/double array.
    {
        const std::array<StringView, 1> one{StringView{"x"}};
        const ByteVector bytes = encode([&one](Writer& writer) {
            writer.writeArray(std::span<const StringView>{one});
        });
        {
            Reader reader{bytesOf(bytes)};
            expectCode(reader.readInt64Array(), ErrorCode::TypeMismatch,
                       "string typed array as int64");
        }
        {
            Reader reader{bytesOf(bytes)};
            expectCode(reader.readDoubleArray(), ErrorCode::TypeMismatch,
                       "string typed array as double");
        }
    }
    // A typed bool array is not numeric.
    {
        const ByteVector bytes = encode([](Writer& writer) {
            writer.writeArray(std::span<const bool>{BoolValues});
        });
        Reader reader{bytesOf(bytes)};
        expectCode(reader.readSingleArray(), ErrorCode::TypeMismatch,
                   "bool typed array as single");
    }
    // A normal array element of the wrong kind.
    {
        // A string in an array read as guids.
        const ByteVector strings = encode([](Writer& writer) {
            writer.beginArray(1);
            writer.writeString("x");
            writer.endArray();
        });
        Reader reader{bytesOf(strings)};
        expectCode(reader.readGuidArray(), ErrorCode::TypeMismatch, "string as guid array");
    }
    {
        // An integer in an array read as strings.
        const ByteVector numbers = encode([](Writer& writer) {
            writer.beginArray(1);
            writer.writeInt64(1);
            writer.endArray();
        });
        Reader reader{bytesOf(numbers)};
        expectCode(reader.readStringArray(), ErrorCode::TypeMismatch, "int as string array");
    }
    // A malformed typed-array header: the error/offset are the validated ones and the position
    // is restored to the value start, matching the C# ReadSingleArray PeekTypedCount finally.
    struct Malformed final {
        StringView hex;
        ErrorCode code;
        Int64 offset;
    };
    const std::array<Malformed, 3> malformed{
        Malformed{"0e0301030000", ErrorCode::Truncated, 3},
        Malformed{"0e070100", ErrorCode::BadElementType, 1},
        Malformed{"0e0501", ErrorCode::Truncated, 3},
    };
    for (const Malformed& sample : malformed)
    {
        const auto bytes = binjson2::detail::decodeHex(sample.hex);
        BINJSON2_REQUIRE(bytes.has_value());
        Reader reader{bytesOf(*bytes)};
        const Result<std::vector<Float32>> result = reader.readSingleArray();
        BINJSON2_REQUIRE(!result.has_value());
        BINJSON2_CHECK_MSG(result.error().code() == sample.code,
                           String{sample.hex} + ": code");
        BINJSON2_CHECK_MSG(result.error().offset() == sample.offset,
                           String{sample.hex} + ": offset");
        BINJSON2_CHECK_MSG(reader.position() == 0, String{sample.hex} + ": position");
    }
}

// ---------------------------------------------------------------------------- reader: Into

BINJSON2_TEST(typed_arrays_into_variants)
{
    // The C# IntoVariantsDoNotAllocateAndCheckRoom pipeline.
    const std::array<Int32, 3> firstInts{1, 2, 3};
    const std::array<Float32, 2> firstFloats{1.0F, 2.0F};
    const std::array<Int32, 2> lastInts{7, 8};
    Writer writer;
    writer.beginArray(4);
    writer.writeArray(std::span<const Int32>{firstInts});
    writer.writeArray(std::span<const Float32>{firstFloats});
    writer.beginArray(2);
    writer.writeInt64(5);
    writer.writeInt64(6);
    writer.endArray();
    writer.writeArray(std::span<const Int32>{lastInts});
    writer.endArray();
    const ByteVector bytes = writer.takeBytes();

    Reader reader{bytesOf(bytes)};
    const Result<Size> outer = reader.beginArray();
    BINJSON2_REQUIRE(outer.has_value());
    BINJSON2_CHECK(*outer == 4);

    std::array<Int32, 3> ints{};
    Result<Size> count = reader.readInt32ArrayInto(ints);
    expectValue(count, "int32 into");
    BINJSON2_REQUIRE(count.has_value());
    BINJSON2_CHECK(*count == 3);
    BINJSON2_CHECK(ints[2] == 3);

    std::array<Float32, 4> floats{};
    count = reader.readSingleArrayInto(floats);
    expectValue(count, "single into");
    BINJSON2_REQUIRE(count.has_value());
    BINJSON2_CHECK(*count == 2);
    BINJSON2_CHECK(floats[1] == 2.0F);

    count = reader.readInt32ArrayInto(ints);
    expectValue(count, "normal int32 into");
    BINJSON2_REQUIRE(count.has_value());
    BINJSON2_CHECK(*count == 2);
    BINJSON2_CHECK(ints[1] == 6);

    // Too small: no consumption, the position is unchanged, ErrorCode::None, reader usable.
    const Int64 before = reader.position();
    const Result<Size> tooSmall = reader.readInt32ArrayInto(std::span<Int32>{ints.data(), 1});
    BINJSON2_REQUIRE(!tooSmall.has_value());
    BINJSON2_CHECK(tooSmall.error().code() == ErrorCode::None);
    BINJSON2_CHECK(reader.position() == before);

    count = reader.readInt32ArrayInto(ints);
    expectValue(count, "int32 after too-small");
    BINJSON2_REQUIRE(count.has_value());
    BINJSON2_CHECK(*count == 2);
    BINJSON2_CHECK(ints[0] == 7);

    BINJSON2_CHECK(reader.endArray().has_value());
    BINJSON2_CHECK(reader.finish().has_value());

    // Empty typed array into an empty destination.
    {
        const ByteVector empty = encode([](Writer& writer) {
            writer.writeArray(std::span<const Int32>{});
        });
        Reader emptyReader{bytesOf(empty)};
        std::array<Int32, 1> destination{};
        const Result<Size> emptyCount = emptyReader.readInt32ArrayInto(destination);
        expectValue(emptyCount, "empty typed into");
        BINJSON2_REQUIRE(emptyCount.has_value());
        BINJSON2_CHECK(*emptyCount == 0);
        BINJSON2_CHECK(emptyReader.finish().has_value());
    }
    // Empty normal array into an empty destination.
    {
        const ByteVector empty = encode([](Writer& writer) {
            writer.beginArray(0);
            writer.endArray();
        });
        Reader emptyReader{bytesOf(empty)};
        std::array<Int32, 1> destination{};
        const Result<Size> emptyCount = emptyReader.readInt32ArrayInto(destination);
        expectValue(emptyCount, "empty normal into");
        BINJSON2_REQUIRE(emptyCount.has_value());
        BINJSON2_CHECK(*emptyCount == 0);
        BINJSON2_CHECK(emptyReader.finish().has_value());
    }
    // Too small for a typed single array and for a normal array: nothing consumed, None.
    {
        const ByteVector floatsBytes = encode([](Writer& writer) {
            writer.writeArray(std::span<const Float32>{Float32Values});
        });
        Reader floatReader{bytesOf(floatsBytes)};
        std::array<Float32, 1> destination{};
        const Result<Size> tooSmallFloat =
            floatReader.readSingleArrayInto(destination);
        BINJSON2_REQUIRE(!tooSmallFloat.has_value());
        BINJSON2_CHECK(tooSmallFloat.error().code() == ErrorCode::None);
        BINJSON2_CHECK(floatReader.position() == 0);
    }
    {
        const ByteVector normal = encode([](Writer& writer) {
            writer.beginArray(3);
            writer.writeInt64(1);
            writer.writeInt64(2);
            writer.writeInt64(3);
            writer.endArray();
        });
        Reader normalReader{bytesOf(normal)};
        std::array<Int32, 1> destination{};
        const Result<Size> tooSmallNormal =
            normalReader.readInt32ArrayInto(destination);
        BINJSON2_REQUIRE(!tooSmallNormal.has_value());
        BINJSON2_CHECK(tooSmallNormal.error().code() == ErrorCode::None);
        BINJSON2_CHECK(normalReader.position() == 0);
    }
    // A too-big destination works for both the typed and the normal path.
    {
        const std::array<Int32, 2> values{1, 2};
        const ByteVector typed = encode([&values](Writer& writer) {
            writer.writeArray(std::span<const Int32>{values});
        });
        Reader typedReader{bytesOf(typed)};
        std::array<Int32, 5> destination{};
        const Result<Size> typedCount = typedReader.readInt32ArrayInto(destination);
        expectValue(typedCount, "too-big typed into");
        BINJSON2_REQUIRE(typedCount.has_value());
        BINJSON2_CHECK(*typedCount == 2);
        BINJSON2_CHECK(typedReader.finish().has_value());
    }
    {
        const ByteVector normal = encode([](Writer& writer) {
            writer.beginArray(2);
            writer.writeInt64(1);
            writer.writeInt64(2);
            writer.endArray();
        });
        Reader normalReader{bytesOf(normal)};
        std::array<Int32, 5> destination{};
        const Result<Size> normalCount = normalReader.readInt32ArrayInto(destination);
        expectValue(normalCount, "too-big normal into");
        BINJSON2_REQUIRE(normalCount.has_value());
        BINJSON2_CHECK(*normalCount == 2);
        BINJSON2_CHECK(destination[1] == 2);
        BINJSON2_CHECK(normalReader.finish().has_value());
    }
}

} // namespace

int main()
{
    return test_support::runAll();
}

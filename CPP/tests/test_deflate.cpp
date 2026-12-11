#include <internal/deflate.hpp>
#include <internal/hex.hpp>
#include <internal/varint.hpp>

#include <binjson2/io/reader.hpp>

#include "support/conformance_cases.hpp"
#include "support/reader_typed.hpp"
#include "support/test_support.hpp"
#include "support/vectors.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using binjson2::Byte;
using binjson2::ByteVector;
using binjson2::Bytes;
using binjson2::ErrorCode;
using binjson2::Int64;
using binjson2::LimitKind;
using binjson2::Size;
using binjson2::UInt64;
using binjson2::detail::CompressionLevel;
using binjson2::detail::deflateRaw;
using binjson2::detail::inflateRaw;
using binjson2::detail::tryReadVarint;
using binjson2::detail::VarintStatus;

constexpr std::array<CompressionLevel, 4> Levels{
    CompressionLevel::None,
    CompressionLevel::Fastest,
    CompressionLevel::Optimal,
    CompressionLevel::SmallestSize,
};

// The container vectors use a signed header when the Hmac flag is set (spec 9.1/9.2).
constexpr Size HeaderBytes = 32;
constexpr Size MacBytes = 32;
constexpr Byte DeflateFlag = 0x01;
constexpr Byte HmacFlag = 0x02;
constexpr Byte SectionsFlag = 0x04;

[[nodiscard]] ByteVector bytesOf(std::string_view text)
{
    return ByteVector{text.begin(), text.end()};
}

[[nodiscard]] ByteVector bytesOfHex(std::string_view text)
{
    const auto decoded = binjson2::detail::decodeHex(text);
    if (!decoded)
    {
        throw std::runtime_error{"a known-answer stream is not hexadecimal"};
    }
    return *decoded;
}

// Deterministic pseudo-random bytes (xorshift64), so a failure is reproducible.
[[nodiscard]] ByteVector noise(Size length, UInt64 seed)
{
    ByteVector data(length);
    UInt64 state = seed == 0 ? 0x9E3779B97F4A7C15ULL : seed;
    for (Size index = 0; index < length; ++index)
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        data[index] = static_cast<Byte>(state >> 24);
    }
    return data;
}

[[nodiscard]] ByteVector repeatedText(Size times)
{
    const ByteVector unit = bytesOf("binjson2 ");
    ByteVector text;
    text.reserve(unit.size() * times);
    for (Size index = 0; index < times; ++index)
    {
        text.insert(text.end(), unit.begin(), unit.end());
    }
    return text;
}

// 445 bytes of English text: zlib emits a dynamic-Huffman block for it, the third block type.
[[nodiscard]] ByteVector loremText()
{
    return bytesOf(
        "Lorem ipsum dolor sit amet, consectetur adipiscing elit. Sed do eiusmod tempor "
        "incididunt ut labore et dolore magna aliqua. Ut enim ad minim veniam, quis nostrud "
        "exercitation ullamco laboris nisi ut aliquip ex ea commodo consequat. Duis aute "
        "irure dolor in reprehenderit in voluptate velit esse cillum dolore eu fugiat nulla "
        "pariatur. Excepteur sint occaecat cupidatat non proident, sunt in culpa qui officia "
        "deserunt mollit anim id est laborum.");
}

[[nodiscard]] Size loadLe32(Bytes data, Size offset)
{
    return static_cast<Size>(data[offset]) |
           (static_cast<Size>(data[offset + 1]) << 8) |
           (static_cast<Size>(data[offset + 2]) << 16) |
           (static_cast<Size>(data[offset + 3]) << 24);
}

[[nodiscard]] bool isZlibHeader(const ByteVector& compressed)
{
    // A zlib stream always starts with CMF 0x78 (deflate, 32 KiB window) in the profiles
    // .NET, zlib and miniz emit; raw Deflate starts with the block header instead.
    return !compressed.empty() && compressed[0] == 0x78;
}

} // namespace

// Every level round-trips every size, and the result is raw Deflate: if the wrapper let miniz
// emit a zlib header, inflateRaw (raw only) would fail and the bytes would start with 0x78.
BINJSON2_TEST(round_trip_all_levels_and_sizes)
{
    constexpr std::array<Size, 4> Sizes{0, 1, 4096, 1024 * 1024};

    for (const CompressionLevel level : Levels)
    {
        for (const Size size : Sizes)
        {
            const ByteVector input = noise(size, size + 1);
            const ByteVector compressed = deflateRaw(input, level);

            BINJSON2_REQUIRE_MSG(!compressed.empty(), "empty compressed stream at size " +
                                                          std::to_string(size));
            BINJSON2_CHECK_MSG(!isZlibHeader(compressed),
                               "zlib header at size " + std::to_string(size) + ", level " +
                                   std::to_string(static_cast<int>(level)));

            const auto inflated =
                inflateRaw(Bytes{compressed}, input.size(), static_cast<Int64>(HeaderBytes));
            BINJSON2_REQUIRE_MSG(inflated.has_value(),
                                 "inflate failed at size " + std::to_string(size) + ": " +
                                     std::string{inflated.error().to_string()});
            BINJSON2_CHECK_MSG(*inflated == input, "round trip differs at size " +
                                                       std::to_string(size) + ", level " +
                                                       std::to_string(static_cast<int>(level)));
        }
    }

    // Compressible text at the largest size, where the encoder actually emits match copies.
    const ByteVector text = repeatedText(96 * 1024); // about 1 MiB of repeated text
    for (const CompressionLevel level : Levels)
    {
        const ByteVector compressed = deflateRaw(text, level);
        BINJSON2_CHECK(!isZlibHeader(compressed));
        const auto inflated = inflateRaw(Bytes{compressed}, text.size(), 64);
        BINJSON2_REQUIRE(inflated.has_value());
        BINJSON2_CHECK(*inflated == text);
    }
}

// Streams produced by Python's zlib.compressobj(level, zlib.DEFLATED, -15): an independent
// encoder, so this is a real known answer and not a round trip against miniz itself.
BINJSON2_TEST(known_answer_raw_streams)
{
    struct RawStream final {
        std::string_view name;
        ByteVector plain;
        std::string_view compressedHex;
    };

    const std::vector<RawStream> streams{
        // Empty document: a fixed-Huffman final block with only end-of-block (level 9).
        {"empty level 9", ByteVector{}, "0300"},
        // "abc" as a stored block (level 0) and as a fixed-Huffman block (level 9).
        {"abc stored", bytesOf("abc"), "010300fcff616263"},
        {"abc fixed", bytesOf("abc"), "4b4c4a0600"},
        {"hello fixed", bytesOf("Hello, Deflate!"),
         "f348cdc9c9d75170494dcb492c49550400"},
        // 270 bytes of repeated text: fixed-Huffman block with match copies.
        {"repeat fixed", repeatedText(30), "4bcacccb2acecf3352481a6518290000"},
        // English text: a dynamic-Huffman block, the third block type (level 9).
        {"lorem dynamic", loremText(),
         "35904b4e43310c45b7721750bd55c08c196201c6718ba5244e13bbeaf271fa60968f7d3fe7c3"
         "a634e858d150acdac4520735f10bd8fa1276f198a0a243176bbf41aafa814f29b900d158cd0a5"
         "cdac865edac454b7447382a7da73cc44f6941a35b2750d57bd0812f87746da98da6fbf0c82bb50b"
         "eea10bdd96cf2890a74c562757eb885aa9b19dca7b48976ea797a48e1c8650066f99c9ce0269957"
         "1dfb624850b74462639bb6ac79431e5477a9199c5f3e1613546da49c6c9a690b504acb5fe13ca428"
         "16bdc941c7d07c2a099979807de9f2cc32536c66460cc249c731c430bf9dec816639a16e989786d5"
         "269ca5107eddeb0eb5559094596ccfddbacee18b40169e2587f5ca31dbf"},
    };

    for (const RawStream& stream : streams)
    {
        const ByteVector compressed = bytesOfHex(stream.compressedHex);
        const auto inflated =
            inflateRaw(Bytes{compressed}, stream.plain.size(), static_cast<Int64>(HeaderBytes));
        BINJSON2_REQUIRE_MSG(inflated.has_value(),
                             std::string{stream.name} + ": " +
                                 std::string{inflated.error().to_string()});
        BINJSON2_CHECK_MSG(*inflated == stream.plain,
                           std::string{stream.name} + ": the inflated bytes differ");
    }

    // Trailing compressed bytes after the final block are ignored, as DeflateStream does.
    ByteVector withTrailing = bytesOfHex("4b4c4a0600");
    withTrailing.push_back(0xFF);
    withTrailing.push_back(0xFF);
    const auto inflated = inflateRaw(Bytes{withTrailing}, 3, 32);
    BINJSON2_REQUIRE(inflated.has_value());
    BINJSON2_CHECK(*inflated == bytesOf("abc"));
}

// Every rejection the container decoder can see: corrupt, truncated, too few and too many
// output bytes, all DecompressionFailed at the body offset the caller supplied.
BINJSON2_TEST(invalid_truncated_and_mismatched_streams)
{
    const auto expectFailure = [](Bytes compressed, Size decodedLength, Int64 bodyOffset) {
        const auto inflated = inflateRaw(compressed, decodedLength, bodyOffset);
        BINJSON2_REQUIRE_MSG(!inflated.has_value(), "invalid input decoded successfully");
        BINJSON2_CHECK_MSG(inflated.error().code() == ErrorCode::DecompressionFailed,
                           "wrong code: " + std::string{inflated.error().to_string()});
        BINJSON2_CHECK_MSG(inflated.error().offset() == bodyOffset,
                           "wrong offset " + std::to_string(inflated.error().offset()));
        BINJSON2_CHECK(inflated.error().limit() == LimitKind::None);
        BINJSON2_CHECK(inflated.error().path() == "$");
    };

    // Not a Deflate stream at all.
    expectFailure(bytesOfHex("ffffffff"), 0, 64);
    // A stored block whose NLEN is no longer the ones' complement of LEN.
    expectFailure(bytesOfHex("01030000ff616263"), 3, 32);
    // Truncated in the middle of the fixed-Huffman block of "Hello, Deflate!".
    expectFailure(bytesOfHex("f348cd"), 15, 32);
    // A zlib-wrapped stream is not raw Deflate: Python zlib.compress(b"abc").
    expectFailure(bytesOfHex("789c4b4c4a0600024d0127"), 3, 32);
    // The stream inflates to more than the header declares (the extra-output probe).
    expectFailure(bytesOfHex("f348cdc9c9d75170494dcb492c49550400"), 14, 32);
    // The stream inflates to fewer bytes than the header declares.
    expectFailure(bytesOfHex("f348cdc9c9d75170494dcb492c49550400"), 16, 32);
    // A complete stream of 3 bytes declared as 2: more output than allowed.
    expectFailure(bytesOfHex("4b4c4a0600"), 2, 64);
    // Empty input cannot satisfy a non-zero decoded length.
    expectFailure(Bytes{}, 5, 32);
    // A stored block with BFINAL=0 and no following final block produces exactly the declared
    // byte, but the stream never ends. §9.4 step 7 rejects it; both implementations now reject
    // it (SPEC-001 fixed the C# reference), so this test locks the shared behavior.
    expectFailure(bytesOfHex("000100feff40"), 1, 32);
    // The same missing-final-block shape with a zero-length document.
    expectFailure(bytesOfHex("00"), 0, 32);
}

BINJSON2_TEST(empty_document_edges)
{
    // The C# DeflateStream returns an empty document for empty input without reading; the
    // wrapper has to reproduce that because miniz reports a data error on zero bytes.
    const auto empty = inflateRaw(Bytes{}, 0, 32);
    BINJSON2_REQUIRE(empty.has_value());
    BINJSON2_CHECK(empty->empty());

    for (const CompressionLevel level : Levels)
    {
        const ByteVector compressed = deflateRaw(Bytes{}, level);
        BINJSON2_CHECK(!isZlibHeader(compressed));
        const auto inflated = inflateRaw(Bytes{compressed}, 0, 64);
        BINJSON2_REQUIRE_MSG(inflated.has_value(),
                             "level " + std::to_string(static_cast<int>(level)) + ": " +
                                 std::string{inflated.error().to_string()});
        BINJSON2_CHECK(inflated->empty());
    }

    // A valid empty stream with trailing bytes, and a non-empty stream that must be empty.
    ByteVector emptyWithTrailing = bytesOfHex("0300");
    emptyWithTrailing.push_back(0x42);
    const auto trailing = inflateRaw(Bytes{emptyWithTrailing}, 0, 32);
    BINJSON2_REQUIRE(trailing.has_value());
    BINJSON2_CHECK(trailing->empty());

    const auto tooMuch = inflateRaw(bytesOfHex("4b4c4a0600"), 0, 32);
    BINJSON2_REQUIRE(!tooMuch.has_value());
    BINJSON2_CHECK(tooMuch.error().code() == ErrorCode::DecompressionFailed);
}

// The decode-only container vectors: their compressed bytes depend on the compressor, so the
// conformance property is that the stored body inflates to exactly the declared length and
// that the decoded document matches the vector. The container parser (PORT-010) owns the
// header/HMAC/section checks; this test covers the Deflate step it will call.
BINJSON2_TEST(container_vectors_inflate_to_the_documented_body)
{
    const test_support::VectorSet set = test_support::loadVectorSet("containers.json");
    const std::vector<test_support::ContainerCase> cases =
        test_support::loadContainerCases(set);

    bool sawDeflate = false;
    bool sawAllFlags = false;

    for (const test_support::ContainerCase& testCase : cases)
    {
        if (testCase.name != "deflate" && testCase.name != "all_flags")
        {
            continue;
        }

        const ByteVector& file = testCase.input;
        BINJSON2_REQUIRE_MSG(file.size() >= HeaderBytes,
                             testCase.name + ": shorter than the header");
        const Byte flags = file[5];
        BINJSON2_REQUIRE_MSG((flags & DeflateFlag) != 0, testCase.name + ": no Deflate flag");

        // containers.json ships "deflate" unsigned (offset 32) and "all_flags" signed (64).
        const Size bodyOffset = (flags & HmacFlag) != 0 ? HeaderBytes + MacBytes : HeaderBytes;
        const Size storedLength = loadLe32(Bytes{file}, 16);
        const Size decodedLength = loadLe32(Bytes{file}, 20);
        BINJSON2_REQUIRE_MSG(file.size() == bodyOffset + storedLength,
                             testCase.name + ": file is not bodyOffset + storedLength bytes");

        const auto inflated =
            inflateRaw(Bytes{file}.subspan(bodyOffset, storedLength), decodedLength,
                       static_cast<Int64>(bodyOffset));
        BINJSON2_REQUIRE_MSG(inflated.has_value(),
                             testCase.name + ": " + std::string{inflated.error().to_string()});
        BINJSON2_REQUIRE_MSG(inflated->size() == decodedLength,
                             testCase.name + ": inflated size differs from the header");

        if (testCase.name == "deflate")
        {
            // A bare root value: the reader bridge compares the whole decoded document.
            BINJSON2_REQUIRE(testCase.value.has_value());
            binjson2::Reader reader{Bytes{*inflated}};
            const test_support::TypedValue actual = test_support::readTypedValue(reader, set);
            BINJSON2_REQUIRE(reader.finish().has_value());
            BINJSON2_CHECK_MSG(actual == *testCase.value,
                               testCase.name + ": decoded value " +
                                   test_support::formatTypedValue(actual) + " differs from " +
                                   test_support::formatTypedValue(*testCase.value));
            sawDeflate = true;
            continue;
        }

        // all_flags: Deflate + HMAC + sections. Walk the section list, decode every section
        // value with its own root reader and require the body to be consumed exactly. PORT-010
        // replaces this walk with the container parser's own; until then it is the oracle for
        // the decoded document.
        BINJSON2_CHECK_MSG((flags & HmacFlag) != 0, testCase.name + ": no Hmac flag");
        BINJSON2_CHECK_MSG((flags & SectionsFlag) != 0, testCase.name + ": no Sections flag");
        BINJSON2_REQUIRE(testCase.sections.has_value());

        const Bytes body{*inflated};
        Size position = 0;
        UInt64 sectionCount = 0;
        BINJSON2_REQUIRE_MSG(tryReadVarint(body, position, sectionCount) == VarintStatus::Ok,
                             testCase.name + ": bad section count");
        BINJSON2_REQUIRE_MSG(sectionCount == testCase.sections->size(),
                             testCase.name + ": section count " + std::to_string(sectionCount) +
                                 " differs from the vector");

        for (const test_support::ContainerSection& expected : *testCase.sections)
        {
            UInt64 nameLength = 0;
            BINJSON2_REQUIRE_MSG(tryReadVarint(body, position, nameLength) == VarintStatus::Ok,
                                 testCase.name + ": bad section name length");
            BINJSON2_REQUIRE_MSG(nameLength >= 1 && nameLength <= 32 &&
                                     position + nameLength <= body.size(),
                                 testCase.name + ": impossible section name length");
            const std::string name{reinterpret_cast<const char*>(body.data() + position),
                                   static_cast<Size>(nameLength)};
            position += static_cast<Size>(nameLength);
            BINJSON2_CHECK_MSG(name == expected.name,
                               testCase.name + ": section name " + name + " differs");

            UInt64 version = 0;
            BINJSON2_REQUIRE_MSG(tryReadVarint(body, position, version) == VarintStatus::Ok,
                                 testCase.name + ": bad version for " + name);
            BINJSON2_CHECK_MSG(version == expected.version,
                               testCase.name + ": version of " + name + " differs");

            UInt64 byteLength = 0;
            BINJSON2_REQUIRE_MSG(tryReadVarint(body, position, byteLength) == VarintStatus::Ok,
                                 testCase.name + ": bad byte length for " + name);
            BINJSON2_REQUIRE_MSG(byteLength >= 1 && position + byteLength <= body.size(),
                                 testCase.name + ": section " + name + " overruns the body");

            binjson2::Reader reader{body.subspan(position, static_cast<Size>(byteLength))};
            const test_support::TypedValue actual = test_support::readTypedValue(reader, set);
            BINJSON2_REQUIRE_MSG(reader.finish().has_value(),
                                 testCase.name + ": section " + name + " has trailing bytes");
            BINJSON2_CHECK_MSG(actual == expected.value,
                               testCase.name + ": section " + name + " value " +
                                   test_support::formatTypedValue(actual) + " differs");
            position += static_cast<Size>(byteLength);
        }

        BINJSON2_CHECK_MSG(position == body.size(),
                           testCase.name + ": the sections do not consume the inflated body");
        sawAllFlags = true;
    }

    BINJSON2_CHECK(sawDeflate);
    BINJSON2_CHECK(sawAllFlags);
}

// The Deflate cases of invalid.json are backend failures before any value is read: the stored
// body is a broken stream, a missing final block, or inflates to more than the declared decoded
// length.
BINJSON2_TEST(invalid_vectors_are_decompression_failures)
{
    const test_support::VectorSet set = test_support::loadVectorSet("invalid.json");
    const std::vector<test_support::InvalidCase> cases =
        test_support::loadInvalidCases(set);

    bool sawGarbage = false;
    bool sawLonger = false;
    bool sawNoFinalBlock = false;

    for (const test_support::InvalidCase& testCase : cases)
    {
        if (testCase.name != "deflate_garbage" && testCase.name != "deflate_longer" &&
            testCase.name != "deflate_no_final_block")
        {
            continue;
        }

        BINJSON2_REQUIRE_MSG(testCase.error == ErrorCode::DecompressionFailed,
                             testCase.name + ": the vector expects another error");
        const std::vector<std::uint8_t>& file = testCase.input;
        BINJSON2_REQUIRE_MSG(file.size() >= HeaderBytes, testCase.name + ": short file");
        const std::uint8_t flags = file[5];
        BINJSON2_REQUIRE_MSG((flags & DeflateFlag) != 0, testCase.name + ": no Deflate flag");

        const Size bodyOffset = (flags & HmacFlag) != 0 ? HeaderBytes + MacBytes : HeaderBytes;
        const Size storedLength = loadLe32(Bytes{file}, 16);
        const Size decodedLength = loadLe32(Bytes{file}, 20);
        BINJSON2_REQUIRE_MSG(file.size() == bodyOffset + storedLength,
                             testCase.name + ": file is not bodyOffset + storedLength bytes");

        const auto inflated = inflateRaw(Bytes{file}.subspan(bodyOffset, storedLength),
                                         decodedLength, static_cast<Int64>(bodyOffset));
        BINJSON2_REQUIRE_MSG(!inflated.has_value(),
                             testCase.name + ": a broken stream decoded successfully");
        BINJSON2_CHECK_MSG(inflated.error().code() == ErrorCode::DecompressionFailed,
                           testCase.name + ": " + std::string{inflated.error().to_string()});
        BINJSON2_CHECK_MSG(inflated.error().offset() == static_cast<Int64>(bodyOffset),
                           testCase.name + ": wrong offset " +
                               std::to_string(inflated.error().offset()));

        sawGarbage = sawGarbage || testCase.name == "deflate_garbage";
        sawLonger = sawLonger || testCase.name == "deflate_longer";
        sawNoFinalBlock = sawNoFinalBlock || testCase.name == "deflate_no_final_block";
    }

    BINJSON2_CHECK(sawGarbage);
    BINJSON2_CHECK(sawLonger);
    BINJSON2_CHECK(sawNoFinalBlock);
}

int main()
{
    return test_support::runAll();
}

#include <binjson2/container/container.hpp>
#include <binjson2/container/document.hpp>
#include <binjson2/container/encode_options.hpp>
#include <binjson2/container/header.hpp>
#include <binjson2/container/integrity_key.hpp>
#include <binjson2/core/fourcc.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/io/writer.hpp>
#include <binjson2/version.hpp>

#include <internal/hmac.hpp>
#include <internal/xxhash64.hpp>

#include "support/conformance_cases.hpp"
#include "support/reader_typed.hpp"
#include "support/test_support.hpp"
#include "support/typed_value.hpp"
#include "support/vectors.hpp"
#include "support/writer_typed.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using binjson2::Byte;
using binjson2::Bytes;
using binjson2::ByteVector;
using binjson2::Compression;
using binjson2::Document;
using binjson2::EncodeOptions;
using binjson2::Error;
using binjson2::ErrorCode;
using binjson2::FourCC;
using binjson2::Header;
using binjson2::HeaderFlags;
using binjson2::IntegrityKey;
using binjson2::Int64;
using binjson2::LimitKind;
using binjson2::MutableBytes;
using binjson2::ReadLimits;
using binjson2::Reader;
using binjson2::Result;
using binjson2::Section;
using binjson2::SectionInfo;
using binjson2::Size;
using binjson2::Status;
using binjson2::UInt32;
using binjson2::UInt8;
using binjson2::UInt64;
using binjson2::Writer;
using binjson2::WriterOptions;
using binjson2::detail::CompressionLevel;
using test_support::ContainerCase;
using test_support::ContainerSection;
using test_support::InvalidCase;
using test_support::RootKind;
using test_support::TypedValue;
using test_support::VectorSet;

[[nodiscard]] Bytes asBytes(const std::vector<std::uint8_t>& data) noexcept
{
    return Bytes{data.data(), data.size()};
}

[[nodiscard]] Bytes asBytes(const std::string& text) noexcept
{
    return Bytes{reinterpret_cast<const Byte*>(text.data()), text.size()};
}

[[nodiscard]] std::string expectedText(ErrorCode code, LimitKind limit, Int64 offset)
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
void expectFailure(const Result<T>& result, ErrorCode code, LimitKind limit, Int64 offset,
                   std::string_view what)
{
    if (result.has_value())
    {
        BINJSON2_CHECK_MSG(false, std::string{what} + ": expected " +
                                      expectedText(code, limit, offset) +
                                      ", but the call succeeded");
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
                           std::string{what} + ": expected offset " +
                               std::to_string(offset) + ", got " +
                               std::to_string(error.offset()) + " (" +
                               std::string{error.to_string()} + ")");
    }
}

[[nodiscard]] ByteVector encodeValueBody(const TypedValue& value, const VectorSet& set)
{
    Writer writer;
    test_support::writeTypedValue(writer, value, set);
    return writer.takeBytes();
}

[[nodiscard]] FourCC kindOf(const ContainerCase& testCase)
{
    return FourCC::fromBytes(asBytes(testCase.kind));
}

// Test-only container writer for malformed inputs: the public encodeRaw always clears the
// section flag, so the contract tests build a well-formed envelope around an arbitrary body.
[[nodiscard]] ByteVector wrapBody(Bytes body, HeaderFlags flags, FourCC kind = FourCC::none(),
                                  UInt32 contentVersion = 0, const IntegrityKey* key = nullptr)
{
    if (key != nullptr)
    {
        flags |= HeaderFlags::Hmac;
    }

    const Header bare{binjson2::FormatVersion, flags, kind, contentVersion,
                      static_cast<UInt32>(body.size()), static_cast<UInt32>(body.size()), 0};
    const Size bodyOffset = bare.bodyOffset();
    ByteVector file(bodyOffset + body.size());
    const MutableBytes fileBytes{file.data(), file.size()};
    bare.writeWithoutHash(fileBytes);
    for (Size index = 0; index < body.size(); ++index)
    {
        fileBytes[bodyOffset + index] = body[index];
    }

    binjson2::detail::XxHash64 hasher;
    hasher.append(Bytes{file.data(), 24});
    hasher.append(body);
    const Header header{binjson2::FormatVersion, flags, kind, contentVersion,
                        static_cast<UInt32>(body.size()), static_cast<UInt32>(body.size()),
                        hasher.digest()};
    header.write(fileBytes);

    if (key != nullptr)
    {
        binjson2::detail::HmacSha256 mac{key->bytes()};
        mac.append(Bytes{file.data(), Header::Size});
        mac.append(body);
        const binjson2::detail::Mac digest = mac.digest();
        for (Size index = 0; index < digest.size(); ++index)
        {
            fileBytes[Header::Size + index] = digest[index];
        }
    }
    return file;
}

// The body bytes of a typed value as section storage; the caller reserves `storage` so spans
// stay valid.
[[nodiscard]] std::vector<Section> buildSections(const ContainerCase& testCase,
                                                 const VectorSet& set,
                                                 std::vector<ByteVector>& storage)
{
    const std::vector<ContainerSection>& expected = *testCase.sections;
    storage.reserve(expected.size());
    for (const ContainerSection& section : expected)
    {
        storage.push_back(encodeValueBody(section.value, set));
    }

    std::vector<Section> sections;
    sections.reserve(expected.size());
    for (Size index = 0; index < expected.size(); ++index)
    {
        sections.push_back(Section{expected[index].name, static_cast<UInt32>(expected[index].version),
                                   Bytes{storage[index].data(), storage[index].size()}});
    }
    return sections;
}

void compareValueOrSections(const Document& document, const ContainerCase& testCase,
                            const VectorSet& set, const std::string& what)
{
    if (testCase.value.has_value())
    {
        BINJSON2_REQUIRE_MSG(!document.hasSections(), what + ": unexpected sections");
        Reader reader = document.reader();
        const TypedValue actual = test_support::readTypedValue(reader, set);
        BINJSON2_REQUIRE_MSG(reader.finish().has_value(), what + ": root has trailing bytes");
        BINJSON2_CHECK_MSG(actual == *testCase.value,
                           what + ": decoded value " + test_support::formatTypedValue(actual) +
                               " differs from " + test_support::formatTypedValue(*testCase.value));
        return;
    }

    BINJSON2_REQUIRE_MSG(document.hasSections(), what + ": expected sections");
    const std::vector<ContainerSection>& expected = *testCase.sections;
    const auto actual = document.sections();
    BINJSON2_REQUIRE_MSG(actual.size() == expected.size(),
                         what + ": section count differs from the vector");
    for (Size index = 0; index < expected.size(); ++index)
    {
        BINJSON2_CHECK_MSG(actual[index].name == expected[index].name,
                           what + ": section " + std::to_string(index) + " name differs");
        BINJSON2_CHECK_MSG(actual[index].version == expected[index].version,
                           what + ": section " + actual[index].name + " version differs");

        Reader reader = document.sectionReader(expected[index].name);
        const TypedValue value = test_support::readTypedValue(reader, set);
        BINJSON2_CHECK_MSG(reader.finish().has_value(),
                           what + ": section " + expected[index].name + " has trailing bytes");
        BINJSON2_CHECK_MSG(value == expected[index].value,
                           what + ": section " + expected[index].name + " value " +
                               test_support::formatTypedValue(value) + " differs");
    }
}

[[nodiscard]] bool isEnvelopeCase(const std::string& name)
{
    return name != "deflate_garbage" && name != "deflate_longer" &&
           name != "deflate_no_final_block" && name != "section_duplicate" &&
           name != "section_bad_name" && name != "section_length" &&
           name != "body_trailing";
}

// The offset each container-root invalid vector must report, derived from the C# check order
// (BJContainer.CheckHeader/CheckIntegrity, BJDocument.IndexSections). The shared vectors carry
// the code and limit; these offsets are the reference's own positions.
[[nodiscard]] std::optional<Int64> expectedContainerOffset(const InvalidCase& testCase)
{
    const std::string& name = testCase.name;
    if (name == "too_short")
    {
        return static_cast<Int64>(testCase.input.size()); // Truncated at the file length
    }
    if (name == "bad_magic")
    {
        return 0;
    }
    if (name == "container_version")
    {
        return 4;
    }
    if (name == "unknown_flags")
    {
        return 5;
    }
    if (name == "reserved_not_zero")
    {
        return 6;
    }
    if (name == "kind_mismatch")
    {
        return 8;
    }
    if (name == "length_short" || name == "length_long" || name == "length_huge")
    {
        return 16;
    }
    if (name == "hash_mismatch")
    {
        return 24;
    }
    if (name == "hmac_mismatch" || name == "hmac_wrong_key" || name == "hmac_key_required")
    {
        return 32;
    }
    if (name == "hmac_missing")
    {
        return 5;
    }
    if (name == "plain_lengths_differ" || name == "decoded_limit")
    {
        return 20;
    }
    if (name == "deflate_garbage" || name == "deflate_longer" ||
        name == "deflate_no_final_block")
    {
        return 32;
    }
    if (name == "section_duplicate")
    {
        return 6; // section start of the second "a"
    }
    if (name == "section_bad_name")
    {
        return 2; // first name byte
    }
    if (name == "section_length")
    {
        return 4; // the length varint
    }
    if (name == "body_trailing")
    {
        return 1; // the second value
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------- vectors

BINJSON2_TEST(container_vectors_decode)
{
    const VectorSet set = test_support::loadVectorSet("containers.json");
    const std::vector<ContainerCase> cases = test_support::loadContainerCases(set);

    Size passed = 0;
    for (const ContainerCase& testCase : cases)
    {
        IntegrityKey key;
        const IntegrityKey* keyPointer = nullptr;
        if (testCase.hmacKey.has_value())
        {
            key = IntegrityKey::fromBytes(asBytes(*testCase.hmacKey));
            keyPointer = &key;
        }

        auto document = binjson2::decodeContainer(asBytes(testCase.input), ReadLimits{},
                                                  keyPointer);
        if (!document)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": decode failed: " +
                                          std::string{document.error().to_string()});
            continue;
        }

        bool ok = true;
        BINJSON2_CHECK_MSG(document->header().kind() == kindOf(testCase),
                           testCase.name + ": kind differs");
        BINJSON2_CHECK_MSG(document->header().contentVersion() == testCase.contentVersion,
                           testCase.name + ": content version differs");
        BINJSON2_CHECK_MSG(static_cast<UInt8>(document->header().flags()) == testCase.flags,
                           testCase.name + ": flags differ");
        if (!(document->header().kind() == kindOf(testCase) &&
              document->header().contentVersion() == testCase.contentVersion &&
              static_cast<UInt8>(document->header().flags()) == testCase.flags))
        {
            ok = false;
        }

        try
        {
            compareValueOrSections(*document, testCase, set, testCase.name);
        }
        catch (const std::exception& error)
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": " + error.what());
            ok = false;
        }
        if (ok)
        {
            ++passed;
        }
    }

    std::printf("containers.json decode: %zu/%zu cases matched\n", passed, cases.size());
    BINJSON2_CHECK_MSG(cases.size() == 6, "containers.json should have 6 cases");
    BINJSON2_CHECK_MSG(passed == cases.size(),
                       "not every containers.json case decoded to the expected document");
}

BINJSON2_TEST(container_vectors_encode_canonical)
{
    const VectorSet set = test_support::loadVectorSet("containers.json");
    const std::vector<ContainerCase> cases = test_support::loadContainerCases(set);

    Size checked = 0;
    Size passed = 0;
    for (const ContainerCase& testCase : cases)
    {
        if (testCase.name != "plain" && testCase.name != "no_kind" &&
            testCase.name != "hmac" && testCase.name != "sections")
        {
            continue;
        }
        ++checked;

        IntegrityKey key;
        const IntegrityKey* keyPointer = nullptr;
        if (testCase.hmacKey.has_value())
        {
            key = IntegrityKey::fromBytes(asBytes(*testCase.hmacKey));
            keyPointer = &key;
        }

        EncodeOptions options;
        options.kind = kindOf(testCase);
        options.contentVersion = testCase.contentVersion;
        options.compression = Compression::None;
        options.key = keyPointer;

        ByteVector file;
        if (testCase.sections.has_value())
        {
            std::vector<ByteVector> storage;
            const std::vector<Section> sections = buildSections(testCase, set, storage);
            file = binjson2::encodeSections(sections, options);
        }
        else
        {
            BINJSON2_REQUIRE(testCase.value.has_value());
            const ByteVector body = encodeValueBody(*testCase.value, set);
            file = binjson2::encodeRaw(Bytes{body.data(), body.size()}, options);
        }

        if (file == testCase.input)
        {
            ++passed;
            continue;
        }

        BINJSON2_CHECK_MSG(false, testCase.name + ": encoded " + std::to_string(file.size()) +
                                      " bytes, the vector has " +
                                      std::to_string(testCase.input.size()));
    }

    std::printf("containers.json encode: %zu/%zu canonical cases byte-exact\n", passed, checked);
    BINJSON2_CHECK_MSG(checked == 4, "four containers.json cases must be canonical");
    BINJSON2_CHECK_MSG(passed == checked,
                       "not every canonical container case encoded to the vector bytes");
}

BINJSON2_TEST(container_vectors_encode_compressed)
{
    const VectorSet set = test_support::loadVectorSet("containers.json");
    const std::vector<ContainerCase> cases = test_support::loadContainerCases(set);

    Size checked = 0;
    for (const ContainerCase& testCase : cases)
    {
        if (testCase.name != "deflate" && testCase.name != "all_flags")
        {
            continue;
        }
        ++checked;

        IntegrityKey key;
        const IntegrityKey* keyPointer = nullptr;
        if (testCase.hmacKey.has_value())
        {
            key = IntegrityKey::fromBytes(asBytes(*testCase.hmacKey));
            keyPointer = &key;
        }

        EncodeOptions options;
        options.kind = kindOf(testCase);
        options.contentVersion = testCase.contentVersion;
        options.compression = Compression::Deflate;
        options.level = CompressionLevel::SmallestSize;
        options.key = keyPointer;

        ByteVector file;
        if (testCase.sections.has_value())
        {
            std::vector<ByteVector> storage;
            const std::vector<Section> sections = buildSections(testCase, set, storage);
            file = binjson2::encodeSections(sections, options);
        }
        else
        {
            BINJSON2_REQUIRE(testCase.value.has_value());
            const ByteVector body = encodeValueBody(*testCase.value, set);
            file = binjson2::encodeRaw(Bytes{body.data(), body.size()}, options);
        }

        auto document = binjson2::decodeContainer(Bytes{file.data(), file.size()}, ReadLimits{},
                                                  keyPointer);
        BINJSON2_REQUIRE_MSG(document.has_value(),
                             testCase.name + ": the encoded file did not decode: " +
                                 std::string{document.error().to_string()});
        BINJSON2_CHECK_MSG(document->header().isCompressed(),
                           testCase.name + ": the Deflate flag is not set");
        compareValueOrSections(*document, testCase, set, testCase.name + " (encoded)");
    }

    BINJSON2_CHECK(checked == 2);
}

BINJSON2_TEST(container_invalid_vectors)
{
    const VectorSet set = test_support::loadVectorSet("invalid.json");
    const std::vector<InvalidCase> cases = test_support::loadInvalidCases(set);

    Size containerCases = 0;
    Size passed = 0;

    for (const InvalidCase& testCase : cases)
    {
        if (testCase.root != RootKind::Container)
        {
            continue;
        }
        ++containerCases;

        const ReadLimits limits = test_support::limitsFor(testCase);

        IntegrityKey key;
        const IntegrityKey* keyPointer = nullptr;
        if (testCase.hmacKey.has_value())
        {
            key = IntegrityKey::fromBytes(asBytes(*testCase.hmacKey));
            keyPointer = &key;
        }

        FourCC expectedKind;
        const FourCC* kindPointer = nullptr;
        if (!testCase.expectKind.empty())
        {
            expectedKind = FourCC::fromString(testCase.expectKind);
            kindPointer = &expectedKind;
        }

        const std::optional<Int64> offset = expectedContainerOffset(testCase);
        BINJSON2_REQUIRE_MSG(offset.has_value(),
                             testCase.name + ": the test has no expected offset");
        const Int64 expected = *offset;

        const auto decoded = binjson2::decodeContainer(asBytes(testCase.input), limits,
                                                       keyPointer, kindPointer);
        bool ok = !decoded.has_value();
        if (decoded.has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name + ": decodeContainer accepted the file");
        }
        else
        {
            BINJSON2_CHECK_MSG(decoded.error().code() == testCase.error,
                               testCase.name + ": expected " +
                                   expectedText(testCase.error, testCase.limit, expected) +
                                   ", got " + std::string{decoded.error().to_string()});
            if (testCase.limit != LimitKind::None)
            {
                BINJSON2_CHECK_MSG(decoded.error().limit() == testCase.limit,
                                   testCase.name + ": expected limit " +
                                       std::string{binjson2::limitName(testCase.limit)} +
                                       ", got " +
                                       std::string{binjson2::limitName(decoded.error().limit())});
            }
            BINJSON2_CHECK_MSG(decoded.error().offset() == expected,
                               testCase.name + ": expected offset " + std::to_string(expected) +
                                   ", got " + std::to_string(decoded.error().offset()));
            ok = decoded.error().code() == testCase.error &&
                 (testCase.limit == LimitKind::None ||
                  decoded.error().limit() == testCase.limit) &&
                 decoded.error().offset() == expected;
        }

        // Steps 1 to 6 pass only for the later cases, so verifyContainer splits the group.
        const auto verified = binjson2::verifyContainer(asBytes(testCase.input), limits,
                                                        keyPointer, kindPointer);
        if (isEnvelopeCase(testCase.name))
        {
            if (verified.has_value())
            {
                BINJSON2_CHECK_MSG(false, testCase.name + ": verifyContainer accepted the file");
            }
            else
            {
                BINJSON2_CHECK_MSG(verified.error().code() == testCase.error,
                                   testCase.name + ": verifyContainer code " +
                                       std::string{verified.error().to_string()});
                BINJSON2_CHECK_MSG(verified.error().offset() == expected,
                                   testCase.name + ": verifyContainer offset " +
                                       std::to_string(verified.error().offset()));
            }
        }
        else if (!verified.has_value())
        {
            BINJSON2_CHECK_MSG(false, testCase.name +
                                          ": verifyContainer rejected a valid envelope: " +
                                          std::string{verified.error().to_string()});
        }

        if (ok)
        {
            ++passed;
        }
    }

    std::printf("invalid.json container roots: %zu/%zu matched (code, limit, offset)\n", passed,
                containerCases);
    BINJSON2_CHECK_MSG(containerCases == 23, "invalid.json should have 23 container-root cases");
    BINJSON2_CHECK_MSG(passed == containerCases,
                       "not every container-root invalid case reported the expected error");
}

// ---------------------------------------------------------------------------- contracts

BINJSON2_TEST(container_verify_steps_and_offsets)
{
    Writer writer;
    writer.writeString("x");
    const ByteVector valueBody = writer.takeBytes();

    EncodeOptions options;
    options.kind = FourCC::fromString("RQLV");
    options.contentVersion = 7;
    options.compression = Compression::None;
    const ByteVector file =
        binjson2::encodeRaw(Bytes{valueBody.data(), valueBody.size()}, options);

    const auto verified = binjson2::verifyContainer(Bytes{file.data(), file.size()});
    BINJSON2_REQUIRE(verified.has_value());
    BINJSON2_CHECK(verified->kind() == FourCC::fromString("RQLV"));
    BINJSON2_CHECK(verified->contentVersion() == 7);
    BINJSON2_CHECK(verified->bodyOffset() == 32);
    BINJSON2_CHECK(verified->fileLength() == file.size());

    // Header steps.
    expectFailure(binjson2::verifyContainer(Bytes{file.data(), 31}), ErrorCode::Truncated,
                  LimitKind::None, 31, "31-byte prefix");
    {
        ByteVector damaged = file;
        damaged[0] = 0x43;
        expectFailure(binjson2::verifyContainer(Bytes{damaged.data(), damaged.size()}),
                      ErrorCode::BadMagic, LimitKind::None, 0, "bad magic");
    }
    {
        const std::array<std::uint8_t, 3> threeBytes{0x42, 0x4A, 0x32};
        expectFailure(binjson2::verifyContainer(Bytes{threeBytes.data(), threeBytes.size()}),
                      ErrorCode::Truncated, LimitKind::None, 3, "three-byte prefix");
        const std::array<std::uint8_t, 4> otherMagic{0x00, 0x01, 0x02, 0x03};
        expectFailure(binjson2::verifyContainer(Bytes{otherMagic.data(), otherMagic.size()}),
                      ErrorCode::BadMagic, LimitKind::None, 0, "four non-magic bytes");
    }
    {
        ByteVector damaged = file;
        damaged[4] = 2;
        expectFailure(binjson2::verifyContainer(Bytes{damaged.data(), damaged.size()}),
                      ErrorCode::UnsupportedContainerVersion, LimitKind::None, 4,
                      "container version");
    }
    {
        ByteVector damaged = file;
        damaged[5] = 8;
        expectFailure(binjson2::verifyContainer(Bytes{damaged.data(), damaged.size()}),
                      ErrorCode::UnknownFlags, LimitKind::None, 5, "unknown flags");
    }
    {
        ByteVector damaged = file;
        damaged[6] = 1;
        expectFailure(binjson2::verifyContainer(Bytes{damaged.data(), damaged.size()}),
                      ErrorCode::ReservedNotZero, LimitKind::None, 6, "reserved byte");
    }

    // Kind, lengths, limits.
    {
        const FourCC expected = FourCC::fromString("RQSV");
        expectFailure(binjson2::verifyContainer(Bytes{file.data(), file.size()}, ReadLimits{},
                                                nullptr, &expected),
                      ErrorCode::KindMismatch, LimitKind::None, 8, "expected kind");
    }
    {
        ByteVector longer = file;
        longer.push_back(0);
        expectFailure(binjson2::verifyContainer(Bytes{longer.data(), longer.size()}),
                      ErrorCode::LengthMismatch, LimitKind::None, 16, "extra byte");
        ByteVector shorter{file.begin(), file.end() - 1};
        expectFailure(binjson2::verifyContainer(Bytes{shorter.data(), shorter.size()}),
                      ErrorCode::LengthMismatch, LimitKind::None, 16, "missing byte");
    }
    {
        ByteVector damaged = file;
        const UInt32 decoded = static_cast<UInt32>(damaged[20]) |
                               (static_cast<UInt32>(damaged[21]) << 8) |
                               (static_cast<UInt32>(damaged[22]) << 16) |
                               (static_cast<UInt32>(damaged[23]) << 24);
        const UInt32 changed = decoded + 1;
        for (Size index = 0; index < 4; ++index)
        {
            damaged[20 + index] = static_cast<Byte>(changed >> (8 * index));
        }
        expectFailure(binjson2::verifyContainer(Bytes{damaged.data(), damaged.size()}),
                      ErrorCode::LengthMismatch, LimitKind::None, 20,
                      "uncompressed lengths differ");
    }
    {
        const ReadLimits small = ReadLimits{}.withMaxDecodedBytes(1);
        expectFailure(binjson2::verifyContainer(Bytes{file.data(), file.size()}, small),
                      ErrorCode::LimitExceeded, LimitKind::DecodedBytes, 20,
                      "decoded bytes limit");
    }

    // Hash.
    {
        ByteVector damaged = file;
        damaged.back() = static_cast<Byte>(damaged.back() ^ 0x01);
        expectFailure(binjson2::verifyContainer(Bytes{damaged.data(), damaged.size()}),
                      ErrorCode::HashMismatch, LimitKind::None, 24, "body bit flip");
    }
}

BINJSON2_TEST(container_mac_contract)
{
    std::array<Byte, IntegrityKey::Size> keyBytes{};
    for (Size index = 0; index < keyBytes.size(); ++index)
    {
        keyBytes[index] = static_cast<Byte>(index);
    }
    const IntegrityKey key = IntegrityKey::fromBytes(Bytes{keyBytes.data(), keyBytes.size()});

    std::array<Byte, IntegrityKey::Size> zeroBytes{};
    const IntegrityKey wrongKey = IntegrityKey::fromBytes(Bytes{zeroBytes.data(), zeroBytes.size()});

    Writer writer;
    writer.writeString("x");
    const ByteVector body = writer.takeBytes();

    EncodeOptions options;
    options.kind = FourCC::fromString("RQSV");
    options.contentVersion = 1;
    options.compression = Compression::None;

    const ByteVector unsignedFile =
        binjson2::encodeRaw(Bytes{body.data(), body.size()}, options);

    options.key = &key;
    const ByteVector signedFile =
        binjson2::encodeRaw(Bytes{body.data(), body.size()}, options);

    // A key requires a MAC; a MAC requires a key.
    expectFailure(binjson2::verifyContainer(Bytes{unsignedFile.data(), unsignedFile.size()},
                                            ReadLimits{}, &key),
                  ErrorCode::HmacKeyRequired, LimitKind::None, 5, "unsigned with a key");
    expectFailure(binjson2::verifyContainer(Bytes{signedFile.data(), signedFile.size()}),
                  ErrorCode::HmacKeyRequired, LimitKind::None, 32, "signed without a key");
    expectFailure(binjson2::verifyContainer(Bytes{signedFile.data(), signedFile.size()},
                                            ReadLimits{}, &wrongKey),
                  ErrorCode::HmacMismatch, LimitKind::None, 32, "signed with the wrong key");

    // A changed MAC byte leaves the xxHash64 valid, so the MAC check is the one that fires.
    {
        ByteVector damaged = signedFile;
        damaged[32] = static_cast<Byte>(damaged[32] ^ 0x01);
        expectFailure(binjson2::verifyContainer(Bytes{damaged.data(), damaged.size()},
                                                ReadLimits{}, &key),
                      ErrorCode::HmacMismatch, LimitKind::None, 32, "changed MAC");
    }

    // A changed body fails the hash first, before the MAC.
    {
        ByteVector damaged = signedFile;
        damaged.back() = static_cast<Byte>(damaged.back() ^ 0x01);
        expectFailure(binjson2::verifyContainer(Bytes{damaged.data(), damaged.size()},
                                                ReadLimits{}, &key),
                      ErrorCode::HashMismatch, LimitKind::None, 24, "changed signed body");
    }

    // Unverified reads a signed and an unsigned file, checking only the hash.
    const IntegrityKey unverified = IntegrityKey::unverified();
    BINJSON2_CHECK(unverified.skipsVerification());
    BINJSON2_CHECK(!key.skipsVerification());
    BINJSON2_CHECK(!wrongKey.skipsVerification());
    BINJSON2_CHECK(unverified.bytes().size() == IntegrityKey::Size);

    const auto signedRead = binjson2::decodeContainer(Bytes{signedFile.data(), signedFile.size()},
                                                      ReadLimits{}, &unverified);
    BINJSON2_CHECK(signedRead.has_value());
    const auto unsignedRead = binjson2::decodeContainer(
        Bytes{unsignedFile.data(), unsignedFile.size()}, ReadLimits{}, &unverified);
    BINJSON2_CHECK(unsignedRead.has_value());

    // The encode precondition is exactly !skipsVerification(): Unverified is read-only.
    BINJSON2_CHECK(unverified.skipsVerification());
}

BINJSON2_TEST(container_auto_compression)
{
    const auto compressedFlag = [](Bytes file) -> bool {
        const auto header = binjson2::verifyContainer(file);
        BINJSON2_CHECK(header.has_value());
        return header.has_value() && header->isCompressed();
    };

    const ByteVector small(100, static_cast<Byte>('a'));
    const ByteVector large(5000, static_cast<Byte>('a'));

    ByteVector noise(8192);
    UInt64 state = 0x9E3779B97F4A7C15ULL;
    for (Size index = 0; index < noise.size(); ++index)
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        noise[index] = static_cast<Byte>(state >> 24);
    }

    EncodeOptions options;
    options.compression = Compression::Auto;

    const ByteVector smallFile = binjson2::encodeRaw(Bytes{small.data(), small.size()}, options);
    BINJSON2_CHECK(!compressedFlag(Bytes{smallFile.data(), smallFile.size()}));

    const ByteVector largeFile = binjson2::encodeRaw(Bytes{large.data(), large.size()}, options);
    BINJSON2_CHECK(compressedFlag(Bytes{largeFile.data(), largeFile.size()}));

    const ByteVector noiseFile = binjson2::encodeRaw(Bytes{noise.data(), noise.size()}, options);
    BINJSON2_CHECK(!compressedFlag(Bytes{noiseFile.data(), noiseFile.size()}));

    // Deflate always compresses; None never does.
    options.compression = Compression::Deflate;
    const ByteVector forced = binjson2::encodeRaw(Bytes{small.data(), small.size()}, options);
    BINJSON2_CHECK(compressedFlag(Bytes{forced.data(), forced.size()}));

    options.compression = Compression::None;
    const ByteVector stored = binjson2::encodeRaw(Bytes{large.data(), large.size()}, options);
    BINJSON2_CHECK(!compressedFlag(Bytes{stored.data(), stored.size()}));
}

BINJSON2_TEST(container_deflate_levels_and_round_trip)
{
    constexpr std::array<CompressionLevel, 4> levels{
        CompressionLevel::None,
        CompressionLevel::Fastest,
        CompressionLevel::Optimal,
        CompressionLevel::SmallestSize,
    };

    ByteVector body;
    for (int index = 0; index < 200; ++index)
    {
        const std::string unit = "binjson2 container ";
        body.insert(body.end(), unit.begin(), unit.end());
    }

    for (const CompressionLevel level : levels)
    {
        EncodeOptions options;
        options.compression = Compression::Deflate;
        options.level = level;
        const ByteVector file = binjson2::encodeRaw(Bytes{body.data(), body.size()}, options);

        const auto document = binjson2::decodeContainer(Bytes{file.data(), file.size()},
                                                        ReadLimits{}, nullptr, nullptr, false);
        BINJSON2_REQUIRE_MSG(document.has_value(),
                             "level " + std::to_string(static_cast<int>(level)) + ": " +
                                 std::string{document.error().to_string()});
        BINJSON2_CHECK(document->header().isCompressed());
        BINJSON2_CHECK(document->body().size() == body.size());
        BINJSON2_CHECK(std::equal(document->body().begin(), document->body().end(),
                                  body.begin(), body.end()));
    }
}

BINJSON2_TEST(container_sections_contract)
{
    Writer writer;
    writer.writeInt64(1);
    const ByteVector value = writer.takeBytes();

    const std::array<Section, 2> sections{
        Section{"a", 1, Bytes{value.data(), value.size()}},
        Section{"b", 3, Bytes{value.data(), value.size()}},
    };

    EncodeOptions options;
    options.kind = FourCC::fromString("RQPF");
    options.contentVersion = 2;
    options.compression = Compression::None;

    const ByteVector file = binjson2::encodeSections(sections, options);
    const auto document = binjson2::decodeContainer(Bytes{file.data(), file.size()});
    BINJSON2_REQUIRE(document.has_value());
    BINJSON2_CHECK(document->hasSections());
    BINJSON2_CHECK(document->sections().size() == 2);
    BINJSON2_CHECK(document->section("a") != nullptr);
    BINJSON2_CHECK(document->section("a")->version == 1);
    BINJSON2_CHECK(document->section("missing") == nullptr);
    BINJSON2_CHECK(document->sectionValue("a").size() == value.size());

    // The section reader reports absolute body offsets.
    Reader reader = document->sectionReader("b");
    const auto first = reader.readInt64();
    BINJSON2_REQUIRE(first.has_value() && *first == 1);
    BINJSON2_CHECK(reader.position() ==
                   static_cast<Int64>(document->section("b")->offset) + 1);
    BINJSON2_CHECK(reader.finish().has_value());

    // Malformed section lists, wrapped in a valid envelope.
    const std::array<Byte, 11> duplicate{0x02, 0x01, 'a', 0x01, 0x01, 0x41,
                                         0x01, 'a', 0x01, 0x01, 0x42};
    expectFailure(binjson2::decodeContainer(Bytes{wrapBody(
                      Bytes{duplicate.data(), duplicate.size()}, HeaderFlags::Sections)}),
                  ErrorCode::BadSection, LimitKind::None, 6, "duplicate section");

    const std::array<Byte, 7> badName{0x01, 0x02, 'A', '!', 0x01, 0x01, 0x41};
    expectFailure(binjson2::decodeContainer(Bytes{wrapBody(
                      Bytes{badName.data(), badName.size()}, HeaderFlags::Sections)}),
                  ErrorCode::BadSection, LimitKind::None, 2, "bad section name");

    const std::array<Byte, 5> empty{0x01, 0x01, 'a', 0x01, 0x00};
    expectFailure(binjson2::decodeContainer(Bytes{wrapBody(
                      Bytes{empty.data(), empty.size()}, HeaderFlags::Sections)}),
                  ErrorCode::Truncated, LimitKind::None, 4, "empty section");

    const std::array<Byte, 6> overrun{0x01, 0x01, 'a', 0x01, 0x05, 0x41};
    expectFailure(binjson2::decodeContainer(Bytes{wrapBody(
                      Bytes{overrun.data(), overrun.size()}, HeaderFlags::Sections)}),
                  ErrorCode::Truncated, LimitKind::None, 4, "section overrun");

    const std::array<Byte, 7> trailing{0x01, 0x01, 'a', 0x01, 0x01, 0x41, 0x00};
    expectFailure(binjson2::decodeContainer(Bytes{wrapBody(
                      Bytes{trailing.data(), trailing.size()}, HeaderFlags::Sections)}),
                  ErrorCode::TrailingBytes, LimitKind::None, 6, "section trailing bytes");

    const std::array<Byte, 1> oneSection{0x02};
    expectFailure(binjson2::decodeContainer(Bytes{wrapBody(
                      Bytes{oneSection.data(), oneSection.size()}, HeaderFlags::Sections)},
                      ReadLimits{}.withMaxSections(1)),
                  ErrorCode::LimitExceeded, LimitKind::Sections, 0, "section count limit");

    expectFailure(binjson2::decodeContainer(Bytes{wrapBody(
                      Bytes{oneSection.data(), oneSection.size()}, HeaderFlags::Sections)}),
                  ErrorCode::Truncated, LimitKind::None, 1, "section count does not fit");

    std::array<Byte, 11> endless{};
    endless.fill(0x80);
    expectFailure(binjson2::decodeContainer(Bytes{wrapBody(
                      Bytes{endless.data(), endless.size()}, HeaderFlags::Sections)}),
                  ErrorCode::VarintOverflow, LimitKind::None, 0, "section count varint");

    // A value error inside a section reports the absolute body offset and the reader's path.
    const std::array<Byte, 6> brokenValue{0x01, 0x01, 'a', 0x01, 0x01, 0x08};
    {
        const ByteVector wrapped =
            wrapBody(Bytes{brokenValue.data(), brokenValue.size()}, HeaderFlags::Sections);
        const auto rejected =
            binjson2::decodeContainer(Bytes{wrapped.data(), wrapped.size()});
        BINJSON2_REQUIRE(!rejected.has_value());
        BINJSON2_CHECK(rejected.error().code() == ErrorCode::Truncated);
        BINJSON2_CHECK(rejected.error().offset() == 6); // section offset 5 + the missing length byte
        BINJSON2_CHECK(rejected.error().path() == "$");
    }

    // Without value validation the same file opens and its section is still readable.
    {
        const ByteVector wrapped =
            wrapBody(Bytes{brokenValue.data(), brokenValue.size()}, HeaderFlags::Sections);
        const auto opened = binjson2::decodeContainer(Bytes{wrapped.data(), wrapped.size()},
                                                      ReadLimits{}, nullptr, nullptr, false);
        BINJSON2_REQUIRE(opened.has_value());
        BINJSON2_CHECK(opened->section("a") != nullptr);
        BINJSON2_CHECK(opened->sectionValue("a").size() == 1);
    }
}

BINJSON2_TEST(container_body_trailing_and_value_errors)
{
    const std::array<Byte, 2> twoValues{0x40, 0x40};
    const ByteVector wrapped =
        wrapBody(Bytes{twoValues.data(), twoValues.size()}, HeaderFlags::None);

    const auto rejected = binjson2::decodeContainer(Bytes{wrapped.data(), wrapped.size()});
    BINJSON2_REQUIRE(!rejected.has_value());
    BINJSON2_CHECK(rejected.error().code() == ErrorCode::TrailingBytes);
    BINJSON2_CHECK(rejected.error().offset() == 1);
    BINJSON2_CHECK(rejected.error().path() == "$");

    const auto opened = binjson2::decodeContainer(Bytes{wrapped.data(), wrapped.size()},
                                                  ReadLimits{}, nullptr, nullptr, false);
    BINJSON2_CHECK(opened.has_value());
}

BINJSON2_TEST(container_document_move_and_views)
{
    Writer writer;
    writer.writeInt64(1);
    const ByteVector value = writer.takeBytes();
    const std::array<Section, 1> sections{
        Section{"a", 1, Bytes{value.data(), value.size()}},
    };

    EncodeOptions options;
    options.kind = FourCC::fromString("RQPF");
    options.compression = Compression::None;
    const ByteVector file = binjson2::encodeSections(sections, options);

    auto decoded = binjson2::decodeContainer(Bytes{file.data(), file.size()});
    BINJSON2_REQUIRE(decoded.has_value());
    const Size bodyOffset = static_cast<Size>(decoded->header().bodyOffset());
    BINJSON2_CHECK(decoded->body().data() == file.data() + bodyOffset);

    // Move construction keeps the body view and the section index valid.
    Document moved{std::move(*decoded)};
    BINJSON2_CHECK(moved.body().data() == file.data() + bodyOffset);
    BINJSON2_CHECK(moved.sections().size() == 1);
    BINJSON2_CHECK(moved.sectionValue("a").size() == value.size());

    // Move assignment releases the old body and rebinds the new one.
    auto target = binjson2::decodeContainer(Bytes{file.data(), file.size()});
    BINJSON2_REQUIRE(target.has_value());
    *target = std::move(moved);
    BINJSON2_CHECK(target->body().data() == file.data() + bodyOffset);
    BINJSON2_CHECK(target->sections().size() == 1);

    // A compressed body is owned by the document, not a view into the file.
    options.compression = Compression::Deflate;
    const ByteVector compressedFile = binjson2::encodeSections(sections, options);
    auto compressedDocument =
        binjson2::decodeContainer(Bytes{compressedFile.data(), compressedFile.size()});
    BINJSON2_REQUIRE(compressedDocument.has_value());
    BINJSON2_CHECK(compressedDocument->body().data() != compressedFile.data());
    Document compressedMoved{std::move(*compressedDocument)};
    BINJSON2_CHECK(compressedMoved.sectionValue("a").size() == value.size());
}

BINJSON2_TEST(container_fourcc_and_header_types)
{
    const FourCC none = FourCC::none();
    BINJSON2_CHECK(none.isNone());
    BINJSON2_CHECK(none.toString() == "none");
    BINJSON2_CHECK(none == FourCC{});

    const FourCC kind = FourCC::fromString("RQLV");
    BINJSON2_CHECK(!kind.isNone());
    BINJSON2_CHECK(kind.toString() == "RQLV");
    BINJSON2_CHECK(kind == FourCC::fromBytes(asBytes(std::string{"RQLV"})));
    BINJSON2_CHECK(kind.bytes()[0] == 'R');
    BINJSON2_CHECK(kind.bytes()[3] == 'V');

    const std::array<Byte, 4> odd{0x00, 0x01, 0x7F, 0x80};
    const FourCC oddKind = FourCC::fromBytes(Bytes{odd.data(), odd.size()});
    BINJSON2_CHECK(oddKind.toString() == "\\x00\\x01\\x7F\\x80");

    BINJSON2_CHECK(Header::Size == 32);
    BINJSON2_CHECK(Header::MacSize == 32);
    BINJSON2_CHECK(binjson2::KnownHeaderFlags ==
                   (HeaderFlags::Deflate | HeaderFlags::Hmac | HeaderFlags::Sections));
}

BINJSON2_TEST(container_registry_value_checks)
{
    const VectorSet set = test_support::loadVectorSet("values.json");
    binjson2::TypeRegistry registry;
    test_support::registerVectorRegistry(registry, set);

    // A known struct (pt3, 12 bytes) with 8 declared bytes fails during value validation, at
    // the size varint inside the decoded body.
    ByteVector mismatched{0x10, 0x01, 0x08};
    for (Size index = 0; index < 8; ++index)
    {
        mismatched.push_back(0);
    }
    const ByteVector mismatchedFile =
        wrapBody(Bytes{mismatched.data(), mismatched.size()}, HeaderFlags::None);
    {
        const auto rejected = binjson2::decodeContainer(
            Bytes{mismatchedFile.data(), mismatchedFile.size()}, ReadLimits{}, nullptr,
            nullptr, true, &registry);
        BINJSON2_REQUIRE(!rejected.has_value());
        BINJSON2_CHECK(rejected.error().code() == ErrorCode::StructSizeMismatch);
        BINJSON2_CHECK(rejected.error().offset() == 2);
    }

    // Without the registry the same file opens and the struct stays opaque.
    {
        const auto opened = binjson2::decodeContainer(Bytes{mismatchedFile.data(),
                                                           mismatchedFile.size()});
        BINJSON2_REQUIRE(opened.has_value());
        Reader reader = opened->reader();
        const auto view = reader.readStruct();
        BINJSON2_REQUIRE(view.has_value());
        BINJSON2_CHECK(view->record.size() == 8);
        BINJSON2_CHECK(reader.finish().has_value());
    }

    // An unknown type is preserved: it decodes with the registry, its id and bytes are
    // unchanged, and writing it back produces the original body.
    ByteVector unknown{0x10, 0x63, 0x08};
    for (Size index = 0; index < 8; ++index)
    {
        unknown.push_back(static_cast<Byte>(index + 1));
    }
    const ByteVector unknownFile =
        wrapBody(Bytes{unknown.data(), unknown.size()}, HeaderFlags::None);
    const auto document = binjson2::decodeContainer(Bytes{unknownFile.data(), unknownFile.size()},
                                                    ReadLimits{}, nullptr, nullptr, true,
                                                    &registry);
    BINJSON2_REQUIRE(document.has_value());

    Reader reader = document->reader();
    const auto view = reader.readStruct();
    BINJSON2_REQUIRE(view.has_value());
    BINJSON2_CHECK(view->typeId == 99);
    BINJSON2_CHECK(view->record.size() == 8);
    BINJSON2_CHECK(view->record[0] == 1);
    BINJSON2_CHECK(reader.finish().has_value());

    Writer writer{WriterOptions{}.withTypes(&registry)};
    writer.writeStructRaw(view->typeId, view->record);
    BINJSON2_CHECK(writer.takeBytes() == unknown);
}

} // namespace

int main()
{
    return test_support::runAll();
}

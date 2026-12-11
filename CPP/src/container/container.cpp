#include <binjson2/container/container.hpp>

#include <binjson2/version.hpp>

#include <container/header_check.hpp>
#include <container/sections.hpp>
#include <internal/deflate.hpp>
#include <internal/hmac.hpp>
#include <internal/section_name.hpp>
#include <internal/varint.hpp>
#include <internal/xxhash64.hpp>

#include <algorithm>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace binjson2 {

namespace {

void storeLittleEndian64(MutableBytes data, Size offset, UInt64 value) noexcept
{
    for (Size index = 0; index < 8; ++index)
    {
        data[offset + index] = static_cast<Byte>(value >> (8 * index));
    }
}

void copyInto(MutableBytes destination, Size offset, Bytes source) noexcept
{
    for (Size index = 0; index < source.size(); ++index)
    {
        destination[offset + index] = source[index];
    }
}

// `prefix` is the section list and `body` a bare value; exactly one of them is non-empty.
ByteVector encodeCore(Bytes prefix, Bytes body, HeaderFlags flags, const EncodeOptions& options)
{
    const Size decoded = prefix.size() + body.size();
    // BJContainer.EncodeCore: bodies over 2 GB are not supported (a caller precondition here).
    BINJSON2_ASSERT(decoded <=
                    static_cast<Size>(std::numeric_limits<Int32>::max() - 64));

    const IntegrityKey* key = options.key;
    BINJSON2_ASSERT(key == nullptr || !key->skipsVerification());
    if (key != nullptr)
    {
        flags |= HeaderFlags::Hmac;
    }

    ByteVector compressed;
    bool compressedBody = false;
    const bool tryDeflate =
        options.compression == Compression::Deflate ||
        (options.compression == Compression::Auto && decoded > AutoMinBytes);
    if (tryDeflate)
    {
        // Raw Deflate covers prefix and body as one stream. The parts are joined once here;
        // Deflate is not the zero-copy path, and the compressor owns its output anyway.
        ByteVector plain;
        plain.reserve(decoded);
        plain.insert(plain.end(), prefix.begin(), prefix.end());
        plain.insert(plain.end(), body.begin(), body.end());
        compressed = detail::deflateRaw(Bytes{plain.data(), plain.size()}, options.level);

        const bool keep = options.compression == Compression::Deflate ||
                          compressed.size() <= decoded - decoded / 10;
        if (keep)
        {
            flags |= HeaderFlags::Deflate;
            compressedBody = true;
        }
        else
        {
            compressed.clear();
        }
    }

    const Size stored = compressedBody ? compressed.size() : decoded;
    const Header header{FormatVersion, flags, options.kind, options.contentVersion,
                        static_cast<UInt32>(stored), static_cast<UInt32>(decoded), 0};
    const Size bodyOffset = header.bodyOffset();

    ByteVector file(bodyOffset + stored);
    const MutableBytes fileBytes{file.data(), file.size()};
    header.writeWithoutHash(fileBytes);

    if (compressedBody)
    {
        copyInto(fileBytes, bodyOffset, Bytes{compressed.data(), compressed.size()});
    }
    else
    {
        copyInto(fileBytes, bodyOffset, prefix);
        copyInto(fileBytes, bodyOffset + prefix.size(), body);
    }

    const Bytes storedBytes{file.data() + bodyOffset, stored};
    detail::XxHash64 hasher;
    hasher.append(Bytes{file.data(), 24});
    hasher.append(storedBytes);
    storeLittleEndian64(fileBytes, 24, hasher.digest());

    if (key != nullptr)
    {
        detail::HmacSha256 mac{key->bytes()};
        mac.append(Bytes{file.data(), Header::Size});
        mac.append(storedBytes);
        const detail::Mac digest = mac.digest();
        copyInto(fileBytes, Header::Size, Bytes{digest.data(), digest.size()});
    }

    return file;
}

[[nodiscard]] Error pathError(ErrorCode code, String detail, Int64 offset,
                              LimitKind limit = LimitKind::None)
{
    return Error{code, std::move(detail), offset, "$", limit};
}

// Steps 1 to 4 of spec/FORMAT.md, section 9.4, for a complete buffer. `checkFileHeader` is the
// shared implementation; see src/container/header_check.hpp.
[[nodiscard]] Result<Header> checkHeader(Bytes file, const ReadLimits& limits,
                                         const FourCC* expectedKind)
{
    return detail::checkFileHeader(file, static_cast<UInt64>(file.size()), limits,
                                   expectedKind);
}

// Steps 5 and 6 of spec/FORMAT.md, section 9.4.
[[nodiscard]] Status checkIntegrity(Bytes file, const Header& header, const IntegrityKey* key)
{
    const Bytes stored = file.subspan(header.bodyOffset(), header.storedLength());

    detail::XxHash64 hasher;
    hasher.append(file.first(24));
    hasher.append(stored);
    if (hasher.digest() != header.hash())
    {
        return std::unexpected(pathError(ErrorCode::HashMismatch,
                                         "The xxHash64 does not match: the file is damaged.",
                                         24));
    }

    // A lost key: the hash above is all that can be checked (IntegrityKey::unverified()).
    if (key != nullptr && key->skipsVerification())
    {
        return {};
    }

    if (header.hasMac())
    {
        if (key == nullptr)
        {
            return std::unexpected(pathError(
                ErrorCode::HmacKeyRequired, "The file is signed; a key is needed to open it.",
                32));
        }

        detail::HmacSha256 mac{key->bytes()};
        mac.append(file.first(Header::Size));
        mac.append(stored);
        const detail::Mac digest = mac.digest();
        if (!detail::fixedTimeEquals(Bytes{digest.data(), digest.size()},
                                     file.subspan(Header::Size, Header::MacSize)))
        {
            return std::unexpected(pathError(
                ErrorCode::HmacMismatch,
                "The HMAC does not match: the file was changed or the key is wrong.", 32));
        }
        return {};
    }

    if (key != nullptr)
    {
        return std::unexpected(pathError(
            ErrorCode::HmacKeyRequired, "The file is not signed, and a signed file was required.",
            5));
    }
    return {};
}

[[nodiscard]] Result<Header> checkEnvelope(Bytes file, const ReadLimits& limits,
                                           const IntegrityKey* key, const FourCC* expectedKind)
{
    auto header = checkHeader(file, limits, expectedKind);
    if (!header)
    {
        return std::unexpected(header.error());
    }
    if (const Status integrity = checkIntegrity(file, *header, key); !integrity)
    {
        return std::unexpected(integrity.error());
    }
    return header;
}

} // namespace

namespace detail {

Result<Header> checkFileHeader(Bytes head, UInt64 fileLength, const ReadLimits& limits,
                               const FourCC* expectedKind)
{
    auto parsed = Header::tryRead(head);
    if (!parsed)
    {
        return std::unexpected(parsed.error());
    }
    const Header header = *parsed;

    if (expectedKind != nullptr && header.kind() != *expectedKind)
    {
        return std::unexpected(pathError(
            ErrorCode::KindMismatch,
            "File of kind " + header.kind().toString() + ", expected " +
                expectedKind->toString() + ".",
            8));
    }

    if (fileLength != header.fileLength())
    {
        return std::unexpected(pathError(
            ErrorCode::LengthMismatch,
            "Header declares " + std::to_string(header.fileLength()) + " bytes, the file has " +
                std::to_string(fileLength) + ".",
            16));
    }

    if (!header.isCompressed() && header.storedLength() != header.decodedLength())
    {
        return std::unexpected(pathError(
            ErrorCode::LengthMismatch,
            "Uncompressed body with stored length " +
                std::to_string(header.storedLength()) + " and decoded length " +
                std::to_string(header.decodedLength()) + ".",
            20));
    }

    const bool overLimit =
        header.decodedLength() > limits.maxDecodedBytes() ||
        header.storedLength() > limits.maxDecodedBytes() ||
        header.decodedLength() >
            static_cast<UInt64>(std::numeric_limits<Int32>::max() - 64);
    if (overLimit)
    {
        const UInt32 largest = std::max(header.decodedLength(), header.storedLength());
        return std::unexpected(pathError(
            ErrorCode::LimitExceeded,
            "Body of " + std::to_string(largest) + " bytes over the limit of " +
                std::to_string(limits.maxDecodedBytes()) + ".",
            20, LimitKind::DecodedBytes));
    }

    return header;
}

} // namespace detail

ByteVector encodeRaw(Bytes body, const EncodeOptions& options)
{
    BINJSON2_ASSERT(!body.empty());
    return encodeCore(Bytes{}, body, HeaderFlags::None, options);
}

ByteVector encodeSections(std::span<const Section> sections, const EncodeOptions& options)
{
    const Size count = sections.size();

    Size size = detail::varintSize(count);
    for (Size index = 0; index < count; ++index)
    {
        const Section& section = sections[index];
        BINJSON2_ASSERT(detail::isValidSectionName(section.name));
        BINJSON2_ASSERT(!section.value.empty());
        for (Size previous = 0; previous < index; ++previous)
        {
            BINJSON2_ASSERT(sections[previous].name != section.name);
        }
        size += detail::varintSize(section.name.size()) + section.name.size() +
                detail::varintSize(section.version) + detail::varintSize(section.value.size()) +
                section.value.size();
    }

    ByteVector prefix(size);
    Size position = 0;
    const auto appendVarint = [&prefix, &position](UInt64 value) {
        position += detail::writeVarint(
            MutableBytes{prefix.data() + position, prefix.size() - position}, value);
    };

    appendVarint(count);
    for (const Section& section : sections)
    {
        appendVarint(section.name.size());
        for (const char character : section.name)
        {
            prefix[position++] = static_cast<Byte>(character);
        }
        appendVarint(section.version);
        appendVarint(section.value.size());
        copyInto(MutableBytes{prefix.data(), prefix.size()}, position, section.value);
        position += section.value.size();
    }
    BINJSON2_ASSERT(position == prefix.size());

    return encodeCore(Bytes{prefix.data(), prefix.size()}, Bytes{}, HeaderFlags::Sections,
                      options);
}

FormatKind detectFormat(Bytes head) noexcept
{
    if (Header::hasMagic(head))
    {
        return FormatKind::Container;
    }
    // The v1 type tags of the legacy format (spec/FORMAT.md, section 14): the highest is 0x10
    // (Binary). PORT-014 owns the v1 table; this single comparison is the detection rule until
    // then, exactly like the C# BJLegacyV1.IsLegacy.
    constexpr Byte LegacyV1LastTag = 0x10;
    if (!head.empty() && head[0] <= LegacyV1LastTag)
    {
        return FormatKind::LegacyV1;
    }
    return FormatKind::Unknown;
}

Result<Header> verifyContainer(Bytes file, ReadLimits limits, const IntegrityKey* key,
                               const FourCC* expectedKind)
{
    return checkEnvelope(file, limits, key, expectedKind);
}

Result<Document> decodeContainer(Bytes file, ReadLimits limits, const IntegrityKey* key,
                                 const FourCC* expectedKind, bool validateValues,
                                 const TypeRegistry* types)
{
    auto envelope = checkEnvelope(file, limits, key, expectedKind);
    if (!envelope)
    {
        return std::unexpected(envelope.error());
    }
    const Header header = *envelope;

    ByteVector decodedBody;
    Bytes body{};
    if (header.isCompressed())
    {
        auto inflated = detail::inflateRaw(
            file.subspan(header.bodyOffset(), header.storedLength()), header.decodedLength(),
            static_cast<Int64>(header.bodyOffset()));
        if (!inflated)
        {
            return std::unexpected(inflated.error());
        }
        decodedBody = std::move(*inflated);
        body = Bytes{decodedBody.data(), decodedBody.size()};
    }
    else
    {
        body = file.subspan(header.bodyOffset(), header.storedLength());
    }

    std::vector<SectionInfo> sections;
    if (header.hasSections())
    {
        auto indexed = detail::indexSections(body, limits);
        if (!indexed)
        {
            return std::unexpected(indexed.error());
        }
        sections = std::move(*indexed);
    }

    if (validateValues)
    {
        if (const Status validated = detail::validateSectionValues(
                body, header.hasSections(), std::span<const SectionInfo>{sections}, limits,
                types);
            !validated)
        {
            return std::unexpected(validated.error());
        }
    }

    return Document{header,
                    header.isCompressed() ? Bytes{}
                                          : file.subspan(header.bodyOffset(),
                                                         header.storedLength()),
                    std::move(decodedBody), limits, std::move(sections), types};
}

} // namespace binjson2

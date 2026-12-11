#include <binjson2/container/document.hpp>

#include <binjson2/dom/dom_reader.hpp>

#include <internal/section_name.hpp>
#include <internal/varint.hpp>

#include <limits>
#include <string>
#include <utility>

namespace binjson2 {

namespace {

[[nodiscard]] bool readSectionVarint(Bytes body, Size& position, UInt64& value, Error& error)
{
    const Size at = position;
    switch (detail::tryReadVarint(body, position, value))
    {
        case detail::VarintStatus::Ok:
            return true;
        case detail::VarintStatus::Overflow:
            error = Error{ErrorCode::VarintOverflow, "Varint longer than 10 bytes.",
                          static_cast<Int64>(at), "$"};
            return false;
        case detail::VarintStatus::Truncated:
        default:
            error = Error{ErrorCode::Truncated, "Section list cut short.",
                          static_cast<Int64>(at), "$"};
            return false;
    }
}

[[nodiscard]] Error sectionError(ErrorCode code, String detail, Size at,
                                 LimitKind limit = LimitKind::None)
{
    return Error{code, std::move(detail), static_cast<Int64>(at), "$", limit};
}

} // namespace

Document::Document(Header header, Bytes fileBody, ByteVector decodedBody, ReadLimits limits,
                   std::vector<SectionInfo> sections, const TypeRegistry* types)
    : _header{header}, _fileBody{fileBody}, _decodedBody{std::move(decodedBody)},
      _limits{limits}, _sections{std::move(sections)}, _types{types}
{
}

const SectionInfo* Document::find(StringView name) const noexcept
{
    for (const SectionInfo& section : _sections)
    {
        if (StringView{section.name} == name)
        {
            return &section;
        }
    }
    return nullptr;
}

const SectionInfo* Document::section(StringView name) const noexcept
{
    return find(name);
}

Bytes Document::sectionValue(StringView name) const noexcept
{
    const SectionInfo* info = find(name);
    BINJSON2_ASSERT(info != nullptr);
    return body().subspan(info->offset, info->length);
}

Reader Document::reader() const
{
    BINJSON2_ASSERT(!hasSections());
    return Reader{body(), _limits, 0, _types};
}

Reader Document::sectionReader(StringView name) const
{
    const SectionInfo* info = find(name);
    BINJSON2_ASSERT(info != nullptr);
    return Reader{body().subspan(info->offset, info->length), _limits,
                  static_cast<Int64>(info->offset), _types};
}

Result<Value> Document::readRoot() const
{
    Reader valueReader = reader();
    auto value = readValue(valueReader);
    if (!value)
    {
        return std::unexpected(value.error());
    }
    if (const Status status = valueReader.finish(); !status)
    {
        return std::unexpected(status.error());
    }
    return std::move(*value);
}

Result<Value> Document::readSection(StringView name) const
{
    Reader valueReader = sectionReader(name);
    auto value = readValue(valueReader);
    if (!value)
    {
        return std::unexpected(value.error());
    }
    if (const Status status = valueReader.finish(); !status)
    {
        return std::unexpected(status.error());
    }
    return std::move(*value);
}

namespace detail {

Result<std::vector<SectionInfo>> indexSections(Bytes body, const ReadLimits& limits)
{
    std::vector<SectionInfo> sections;
    Size position = 0;

    UInt64 count = 0;
    Error error;
    if (!readSectionVarint(body, position, count, error))
    {
        return std::unexpected(std::move(error));
    }

    if (count > limits.maxSections())
    {
        return std::unexpected(sectionError(
            ErrorCode::LimitExceeded,
            std::to_string(count) + " sections over the limit of " +
                std::to_string(limits.maxSections()) + ".",
            0, LimitKind::Sections));
    }

    // Every section takes at least 4 bytes (name length, a name byte, version, length) plus
    // its value.
    if (count > (body.size() - position) / 4)
    {
        return std::unexpected(sectionError(
            ErrorCode::Truncated,
            std::to_string(count) + " sections cannot fit in " + std::to_string(body.size()) +
                " bytes.",
            position));
    }

    sections.reserve(static_cast<Size>(count));
    for (Size index = 0; index < static_cast<Size>(count); ++index)
    {
        const Size start = position;

        UInt64 nameLength = 0;
        if (!readSectionVarint(body, position, nameLength, error))
        {
            return std::unexpected(std::move(error));
        }
        if (nameLength == 0 || nameLength > detail::MaxSectionNameBytes)
        {
            return std::unexpected(sectionError(
                ErrorCode::BadSection,
                "Section name of " + std::to_string(nameLength) + " bytes (1 to 32 allowed).",
                start));
        }
        if (body.size() - position < nameLength)
        {
            return std::unexpected(
                sectionError(ErrorCode::Truncated, "Section name cut short.", position));
        }

        const Size nameBytes = static_cast<Size>(nameLength);
        const Bytes nameView = body.subspan(position, nameBytes);
        for (const Byte value : nameView)
        {
            if (!detail::isSectionNameChar(value))
            {
                constexpr char Digits[] = "0123456789ABCDEF";
                String detailText{"Section name with byte 0x"};
                detailText.push_back(Digits[value >> 4]);
                detailText.push_back(Digits[value & 0x0F]);
                detailText += " (only [a-z0-9._-]).";
                return std::unexpected(
                    sectionError(ErrorCode::BadSection, std::move(detailText), position));
            }
        }
        String name{reinterpret_cast<const char*>(nameView.data()), nameBytes};
        position += nameBytes;

        UInt64 version = 0;
        if (!readSectionVarint(body, position, version, error))
        {
            return std::unexpected(std::move(error));
        }
        if (version > std::numeric_limits<UInt32>::max())
        {
            return std::unexpected(sectionError(
                ErrorCode::BadSection, "Section \"" + name + "\" version over 2^32.", position));
        }

        const Size lengthAt = position;
        UInt64 length = 0;
        if (!readSectionVarint(body, position, length, error))
        {
            return std::unexpected(std::move(error));
        }
        if (length > body.size() - position)
        {
            return std::unexpected(sectionError(
                ErrorCode::Truncated,
                "Section \"" + name + "\" declares " + std::to_string(length) + " bytes, " +
                    std::to_string(body.size() - position) + " left.",
                lengthAt));
        }
        if (length == 0)
        {
            return std::unexpected(sectionError(
                ErrorCode::Truncated,
                "Section \"" + name + "\" is empty; it must hold one value.", lengthAt));
        }

        bool duplicate = false;
        for (const SectionInfo& existing : sections)
        {
            duplicate = duplicate || existing.name == name;
        }
        if (duplicate)
        {
            return std::unexpected(sectionError(
                ErrorCode::BadSection, "Section \"" + name + "\" appears twice.", start));
        }

        sections.push_back(SectionInfo{std::move(name), static_cast<UInt32>(version), position,
                                       static_cast<Size>(length)});
        position += static_cast<Size>(length);
    }

    if (position != body.size())
    {
        return std::unexpected(sectionError(
            ErrorCode::TrailingBytes,
            std::to_string(body.size() - position) + " bytes after the last section.",
            position));
    }

    return sections;
}

Status validateSectionValues(Bytes body, bool hasSections, std::span<const SectionInfo> sections,
                             const ReadLimits& limits, const TypeRegistry* types)
{
    if (!hasSections)
    {
        Reader reader{body, limits, 0, types};
        if (const Status skipped = reader.skipValue(); !skipped)
        {
            return skipped;
        }
        return reader.finish();
    }

    for (const SectionInfo& section : sections)
    {
        Reader reader{body.subspan(section.offset, section.length), limits,
                      static_cast<Int64>(section.offset), types};
        if (const Status skipped = reader.skipValue(); !skipped)
        {
            return skipped;
        }
        if (const Status finished = reader.finish(); !finished)
        {
            return finished;
        }
    }
    return {};
}

} // namespace detail

} // namespace binjson2

#include <binjson2/container/header.hpp>

#include <binjson2/version.hpp>

#include <string>
#include <utility>

namespace binjson2 {

namespace {

[[nodiscard]] UInt32 loadLittleEndian32(Bytes data, Size offset) noexcept
{
    return static_cast<UInt32>(data[offset]) |
           (static_cast<UInt32>(data[offset + 1]) << 8) |
           (static_cast<UInt32>(data[offset + 2]) << 16) |
           (static_cast<UInt32>(data[offset + 3]) << 24);
}

[[nodiscard]] UInt64 loadLittleEndian64(Bytes data, Size offset) noexcept
{
    UInt64 value = 0;
    for (Size index = 0; index < 8; ++index)
    {
        value |= static_cast<UInt64>(data[offset + index]) << (8 * index);
    }
    return value;
}

void storeLittleEndian32(MutableBytes data, Size offset, UInt32 value) noexcept
{
    for (Size index = 0; index < 4; ++index)
    {
        data[offset + index] = static_cast<Byte>(value >> (8 * index));
    }
}

void storeLittleEndian64(MutableBytes data, Size offset, UInt64 value) noexcept
{
    for (Size index = 0; index < 8; ++index)
    {
        data[offset + index] = static_cast<Byte>(value >> (8 * index));
    }
}

[[nodiscard]] Error shortFileError(Bytes data, ErrorCode code)
{
    if (code == ErrorCode::BadMagic)
    {
        return Error{code, "Not a BinJson 2 file (no \"BJ2\\0\" magic).", 0, "$"};
    }
    return Error{code, "File of " + std::to_string(data.size()) +
                           " bytes, shorter than the 32-byte header.",
                 static_cast<Int64>(data.size()), "$"};
}

[[nodiscard]] Error headerFieldError(Bytes data, ErrorCode code)
{
    switch (code)
    {
        case ErrorCode::UnsupportedContainerVersion:
            return Error{code,
                         "Container version " + std::to_string(static_cast<unsigned>(data[4])) +
                             "; this library reads version " +
                             std::to_string(static_cast<unsigned>(FormatVersion)) + ".",
                         4, "$"};
        case ErrorCode::UnknownFlags:
        {
            constexpr char Digits[] = "0123456789ABCDEF";
            const Byte flags = data[5];
            String detail{"Unknown header flags 0x"};
            detail.push_back(Digits[flags >> 4]);
            detail.push_back(Digits[flags & 0x0F]);
            detail.push_back('.');
            return Error{code, std::move(detail), 5, "$"};
        }
        default:
            return Error{code, "Reserved header bytes are not zero.", 6, "$"};
    }
}

} // namespace

bool Header::hasMagic(Bytes data) noexcept
{
    return data.size() >= 4 && data[0] == 0x42 && data[1] == 0x4A && data[2] == 0x32 &&
           data[3] == 0x00;
}

Result<Header> Header::tryRead(Bytes data)
{
    if (data.size() < Size)
    {
        // Magic first, so a 3-byte text file is "not ours" rather than "cut short".
        const bool badMagic = data.size() >= 4 && !hasMagic(data);
        return std::unexpected(
            shortFileError(data, badMagic ? ErrorCode::BadMagic : ErrorCode::Truncated));
    }

    if (!hasMagic(data))
    {
        return std::unexpected(shortFileError(data, ErrorCode::BadMagic));
    }
    if (data[4] != FormatVersion)
    {
        return std::unexpected(headerFieldError(data, ErrorCode::UnsupportedContainerVersion));
    }

    const HeaderFlags flags = static_cast<HeaderFlags>(data[5]);
    if ((static_cast<UInt8>(flags) & static_cast<UInt8>(~KnownHeaderFlags)) != 0)
    {
        return std::unexpected(headerFieldError(data, ErrorCode::UnknownFlags));
    }
    if (data[6] != 0 || data[7] != 0)
    {
        return std::unexpected(headerFieldError(data, ErrorCode::ReservedNotZero));
    }

    return Header{data[4], flags, FourCC::fromBytes(data.subspan(8, FourCC::ByteCount)),
                  loadLittleEndian32(data, 12), loadLittleEndian32(data, 16),
                  loadLittleEndian32(data, 20), loadLittleEndian64(data, 24)};
}

void Header::write(MutableBytes destination) const noexcept
{
    BINJSON2_ASSERT(destination.size() >= Size);
    if (destination.size() < Size)
    {
        return;
    }
    writeWithoutHash(destination);
    storeLittleEndian64(destination, 24, _hash);
}

void Header::writeWithoutHash(MutableBytes destination) const noexcept
{
    BINJSON2_ASSERT(destination.size() >= Size - 8);
    if (destination.size() < Size - 8)
    {
        // A short destination is a caller error (asserted above); never write past it in a
        // release build.
        return;
    }
    destination[0] = 0x42;
    destination[1] = 0x4A;
    destination[2] = 0x32;
    destination[3] = 0x00;
    destination[4] = _containerVersion;
    destination[5] = static_cast<Byte>(_flags);
    destination[6] = 0;
    destination[7] = 0;
    const std::array<Byte, FourCC::ByteCount> kind = _kind.bytes();
    for (binjson2::Size index = 0; index < kind.size(); ++index)
    {
        destination[8 + index] = kind[index];
    }
    storeLittleEndian32(destination, 12, _contentVersion);
    storeLittleEndian32(destination, 16, _storedLength);
    storeLittleEndian32(destination, 20, _decodedLength);
}

String Header::toString() const
{
    constexpr char Digits[] = "0123456789abcdef";
    String hashText(16, '0');
    for (binjson2::Size index = 0; index < 16; ++index)
    {
        hashText[15 - index] = Digits[(_hash >> (4 * index)) & 0x0F];
    }

    // C# BJHeaderFlags is a [Flags] enum, so ToString() prints its names, not a number.
    String flagText;
    const auto appendFlag = [&flagText](StringView name) {
        if (!flagText.empty())
        {
            flagText += ", ";
        }
        flagText += name;
    };
    if (static_cast<UInt8>(_flags) == 0)
    {
        flagText = "None";
    }
    else
    {
        if ((static_cast<UInt8>(_flags) & static_cast<UInt8>(HeaderFlags::Deflate)) != 0)
        {
            appendFlag("Deflate");
        }
        if ((static_cast<UInt8>(_flags) & static_cast<UInt8>(HeaderFlags::Hmac)) != 0)
        {
            appendFlag("Hmac");
        }
        if ((static_cast<UInt8>(_flags) & static_cast<UInt8>(HeaderFlags::Sections)) != 0)
        {
            appendFlag("Sections");
        }
    }

    return "BJ2 v" + std::to_string(static_cast<unsigned>(_containerVersion)) + " " +
           _kind.toString() + " content v" + std::to_string(_contentVersion) + " flags " +
           flagText + " stored " + std::to_string(_storedLength) + " decoded " +
           std::to_string(_decodedLength) + " hash " + hashText;
}

} // namespace binjson2

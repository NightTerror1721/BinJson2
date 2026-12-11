#pragma once

// The 32-byte container header (spec/FORMAT.md, sections 9.1 and 9.2). The C# reference is
// BJHeader plus the header check of BJContainer.CheckHeader.
//
// `tryRead` parses the first 32 bytes and applies checks 1 and 2 of the verification order
// (magic, container version, unknown flags, reserved bytes) with the exact C# code and offset.
// Kind, length and limit checks belong to the container layer, because they need the whole
// file and the read limits.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/fourcc.hpp>
#include <binjson2/core/types.hpp>

namespace binjson2 {

// Flags of the container header (spec/FORMAT.md, section 9.1).
enum class HeaderFlags : UInt8 {
    None = 0,
    // The stored body is raw Deflate of the decoded body.
    Deflate = 1,
    // A 32-byte HMAC-SHA256 follows the header.
    Hmac = 2,
    // The decoded body is a list of named sections instead of one value.
    Sections = 4,
};

[[nodiscard]] constexpr HeaderFlags operator|(HeaderFlags left, HeaderFlags right) noexcept
{
    return static_cast<HeaderFlags>(static_cast<UInt8>(left) | static_cast<UInt8>(right));
}

[[nodiscard]] constexpr HeaderFlags operator&(HeaderFlags left, HeaderFlags right) noexcept
{
    return static_cast<HeaderFlags>(static_cast<UInt8>(left) & static_cast<UInt8>(right));
}

[[nodiscard]] constexpr HeaderFlags operator~(HeaderFlags value) noexcept
{
    return static_cast<HeaderFlags>(static_cast<UInt8>(~static_cast<UInt8>(value)));
}

constexpr HeaderFlags& operator|=(HeaderFlags& left, HeaderFlags right) noexcept
{
    left = left | right;
    return left;
}

// The only flag bits the format defines; 3 to 7 must be zero.
inline constexpr HeaderFlags KnownHeaderFlags =
    HeaderFlags::Deflate | HeaderFlags::Hmac | HeaderFlags::Sections;

class Header final {
public:
    // The name collides with the `Size` alias; the qualified type keeps the class body usable.
    static constexpr binjson2::Size Size = 32;
    static constexpr binjson2::Size MacSize = 32;

    Header() noexcept = default;
    Header(UInt8 containerVersion, HeaderFlags flags, FourCC kind, UInt32 contentVersion,
           UInt32 storedLength, UInt32 decodedLength, UInt64 hash) noexcept
        : _containerVersion{containerVersion}, _flags{flags}, _kind{kind},
          _contentVersion{contentVersion}, _storedLength{storedLength},
          _decodedLength{decodedLength}, _hash{hash}
    {
    }

    Header(const Header&) = default;
    Header& operator=(const Header&) = default;
    Header(Header&&) noexcept = default;
    Header& operator=(Header&&) noexcept = default;
    ~Header() = default;

    [[nodiscard]] UInt8 containerVersion() const noexcept { return _containerVersion; }
    [[nodiscard]] HeaderFlags flags() const noexcept { return _flags; }
    [[nodiscard]] FourCC kind() const noexcept { return _kind; }
    [[nodiscard]] UInt32 contentVersion() const noexcept { return _contentVersion; }
    // Bytes of body in the file, after the header and the MAC.
    [[nodiscard]] UInt32 storedLength() const noexcept { return _storedLength; }
    // Bytes of body once decompressed (equal to storedLength without Deflate).
    [[nodiscard]] UInt32 decodedLength() const noexcept { return _decodedLength; }
    // xxHash64 (seed 0) of header bytes 0..23 followed by the stored body.
    [[nodiscard]] UInt64 hash() const noexcept { return _hash; }

    [[nodiscard]] bool isCompressed() const noexcept
    {
        return (static_cast<UInt8>(_flags) & static_cast<UInt8>(HeaderFlags::Deflate)) != 0;
    }

    [[nodiscard]] bool hasMac() const noexcept
    {
        return (static_cast<UInt8>(_flags) & static_cast<UInt8>(HeaderFlags::Hmac)) != 0;
    }

    [[nodiscard]] bool hasSections() const noexcept
    {
        return (static_cast<UInt8>(_flags) & static_cast<UInt8>(HeaderFlags::Sections)) != 0;
    }

    // Offset of the stored body: 32, or 64 with a MAC.
    [[nodiscard]] binjson2::Size bodyOffset() const noexcept
    {
        return hasMac() ? Size + MacSize : Size;
    }

    // Total file size this header declares.
    [[nodiscard]] UInt64 fileLength() const noexcept
    {
        return bodyOffset() + static_cast<UInt64>(_storedLength);
    }

    // True when data starts with the magic "BJ2\0".
    [[nodiscard]] static bool hasMagic(Bytes data) noexcept;

    // Parses the first 32 bytes and checks steps 1 and 2 of the verification order (magic,
    // version, flags, reserved bytes). The offset is the one BJContainer.CheckHeader reports:
    // BadMagic 0, UnsupportedContainerVersion 4, UnknownFlags 5, ReservedNotZero 6, and
    // Truncated at the size of the data (or BadMagic 0 for a short non-BJ2 file).
    [[nodiscard]] static Result<Header> tryRead(Bytes data);

    // Writes the 32 header bytes, hash included. Precondition: destination.size() >= Size.
    void write(MutableBytes destination) const noexcept;
    // Bytes 0..23, the part the hash covers. Precondition: destination.size() >= Size - 8.
    void writeWithoutHash(MutableBytes destination) const noexcept;

    // The C# BJHeader.ToString shape.
    [[nodiscard]] String toString() const;

private:
    UInt8 _containerVersion = 1;
    HeaderFlags _flags = HeaderFlags::None;
    FourCC _kind{};
    UInt32 _contentVersion = 0;
    UInt32 _storedLength = 0;
    UInt32 _decodedLength = 0;
    UInt64 _hash = 0;
};

} // namespace binjson2

#pragma once

// Kind of content of a container: the four bytes at offset 8 of the header, chosen by the
// application (spec/FORMAT.md, section 9.1). `none()` is four zero bytes. The C# reference is
// BJFourCC.
//
// Construction from text is a *caller* error, not a data error (ADR 0005, section 7): a
// FourCC has exactly four printable ASCII bytes. `fromBytes` is the unchecked reader path and
// accepts any four bytes, because a file may carry any kind the application wrote.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>

#include <array>

namespace binjson2 {

class FourCC final {
public:
    static constexpr Size ByteCount = 4;

    FourCC() noexcept = default;
    explicit FourCC(UInt32 value) noexcept : _value{value} {}

    FourCC(const FourCC&) = default;
    FourCC& operator=(const FourCC&) = default;
    FourCC(FourCC&&) noexcept = default;
    FourCC& operator=(FourCC&&) noexcept = default;
    ~FourCC() = default;

    // The four zero bytes: "no kind".
    [[nodiscard]] static FourCC none() noexcept { return FourCC{}; }

    // Precondition, asserted in debug builds: exactly four bytes in 0x20..0x7E (printable
    // ASCII), like the C# `new BJFourCC(string)`.
    [[nodiscard]] static FourCC fromString(StringView text) noexcept;

    // Precondition, asserted in debug builds: four bytes. Any byte value is kept, so a file
    // whose kind is not printable still round-trips.
    [[nodiscard]] static FourCC fromBytes(Bytes four) noexcept;

    // The four bytes as a little-endian u32, the way they are stored (the first character is
    // the low byte).
    [[nodiscard]] UInt32 value() const noexcept { return _value; }

    [[nodiscard]] std::array<Byte, ByteCount> bytes() const noexcept;

    // True for the four zero bytes.
    [[nodiscard]] bool isNone() const noexcept { return _value == 0; }

    // The four characters, with non-printable bytes as `\xNN`; "none" for none().
    [[nodiscard]] String toString() const;

    friend bool operator==(const FourCC&, const FourCC&) = default;

private:
    UInt32 _value = 0;
};

inline FourCC FourCC::fromString(StringView text) noexcept
{
    BINJSON2_ASSERT(text.size() == ByteCount);
    UInt32 value = 0;
    // The length is a caller precondition; never read past a short view in a release build.
    const Size count = text.size() < ByteCount ? text.size() : ByteCount;
    for (Size index = 0; index < count; ++index)
    {
        const auto character = static_cast<UInt8>(text[index]);
        BINJSON2_ASSERT(character >= 0x20 && character <= 0x7E);
        value |= static_cast<UInt32>(character) << (8 * index);
    }
    return FourCC{value};
}

inline FourCC FourCC::fromBytes(Bytes four) noexcept
{
    BINJSON2_ASSERT(four.size() == ByteCount);
    UInt32 value = 0;
    const Size count = four.size() < ByteCount ? four.size() : ByteCount;
    for (Size index = 0; index < count; ++index)
    {
        value |= static_cast<UInt32>(four[index]) << (8 * index);
    }
    return FourCC{value};
}

inline std::array<Byte, FourCC::ByteCount> FourCC::bytes() const noexcept
{
    std::array<Byte, ByteCount> four{};
    for (Size index = 0; index < ByteCount; ++index)
    {
        four[index] = static_cast<Byte>(_value >> (8 * index));
    }
    return four;
}

inline String FourCC::toString() const
{
    if (_value == 0)
    {
        return "none";
    }

    constexpr char Digits[] = "0123456789ABCDEF";
    String text;
    text.reserve(4 * ByteCount);
    for (Size index = 0; index < ByteCount; ++index)
    {
        const auto byte = static_cast<UInt8>(_value >> (8 * index));
        if (byte >= 0x20 && byte <= 0x7E)
        {
            text.push_back(static_cast<char>(byte));
        }
        else
        {
            text += "\\x";
            text.push_back(Digits[byte >> 4]);
            text.push_back(Digits[byte & 0x0F]);
        }
    }
    return text;
}

} // namespace binjson2

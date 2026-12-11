#include <files/path_text.hpp>

#include <string>

namespace binjson2::detail {

namespace {

// The largest code point UTF-8 can encode, and the substitution the format uses for a surrogate
// that has no encoding.
constexpr UInt32 MaxCodePoint = 0x10FFFF;
constexpr UInt32 ReplacementCodePoint = 0xFFFD;

void appendUtf8(String& text, UInt32 codePoint)
{
    if (codePoint <= 0x7F)
    {
        text.push_back(static_cast<char>(codePoint));
        return;
    }
    if (codePoint <= 0x7FF)
    {
        text.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
        text.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
        return;
    }
    if (codePoint <= 0xFFFF)
    {
        text.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
        text.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        text.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
        return;
    }
    text.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
    text.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
    text.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
    text.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
}

} // namespace

String pathText(const std::filesystem::path& path)
{
#if defined(_WIN32)
    // The native string is UTF-16. A surrogate pair becomes one code point; an unpaired
    // surrogate becomes U+FFFD, because UTF-8 has no encoding for it.
    const std::wstring& native = path.native();
    String text;
    text.reserve(native.size());

    constexpr UInt32 HighSurrogateFirst = 0xD800;
    constexpr UInt32 HighSurrogateLast = 0xDBFF;
    constexpr UInt32 LowSurrogateFirst = 0xDC00;
    constexpr UInt32 LowSurrogateLast = 0xDFFF;

    for (Size index = 0; index < native.size(); ++index)
    {
        UInt32 codePoint = static_cast<UInt16>(native[index]);
        if (codePoint >= HighSurrogateFirst && codePoint <= HighSurrogateLast &&
            index + 1 < native.size())
        {
            const UInt32 low = static_cast<UInt16>(native[index + 1]);
            if (low >= LowSurrogateFirst && low <= LowSurrogateLast)
            {
                codePoint = 0x10000 + ((codePoint - HighSurrogateFirst) << 10) +
                            (low - LowSurrogateFirst);
                ++index;
            }
        }
        if (codePoint > MaxCodePoint ||
            (codePoint >= HighSurrogateFirst && codePoint <= LowSurrogateLast))
        {
            codePoint = ReplacementCodePoint;
        }
        appendUtf8(text, codePoint);
    }
    return text;
#else
    // POSIX paths are byte strings; keep them verbatim.
    return path.native();
#endif
}

} // namespace binjson2::detail

#include <internal/guid_text.hpp>

namespace binjson2::detail {

namespace {

constexpr char HexDigits[] = "0123456789abcdef";

} // namespace

String formatGuid(const Guid& value)
{
    const auto bytes = value.bytes();
    String text;
    text.reserve(36);

    auto appendByte = [&text](UInt8 byte) {
        text.push_back(HexDigits[byte >> 4]);
        text.push_back(HexDigits[byte & 0x0F]);
    };

    // The first three groups are little-endian in Guid.TryWriteBytes order (section 8).
    appendByte(bytes[3]);
    appendByte(bytes[2]);
    appendByte(bytes[1]);
    appendByte(bytes[0]);
    text.push_back('-');
    appendByte(bytes[5]);
    appendByte(bytes[4]);
    text.push_back('-');
    appendByte(bytes[7]);
    appendByte(bytes[6]);
    text.push_back('-');
    appendByte(bytes[8]);
    appendByte(bytes[9]);
    text.push_back('-');
    for (Size index = 10; index < Guid::ByteCount; ++index)
    {
        appendByte(bytes[index]);
    }
    return text;
}

} // namespace binjson2::detail

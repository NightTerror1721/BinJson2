#include <binjson2/diagnostics/canonical.hpp>

#include <binjson2/dom/dom_reader.hpp>
#include <binjson2/dom/dom_writer.hpp>
#include <binjson2/dom/guid.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/io/writer.hpp>

#include <internal/hex.hpp>
#include <internal/little_endian.hpp>
#include <internal/tags.hpp>
#include <internal/varint.hpp>
#include <json/json_text.hpp>

#include <array>
#include <bit>
#include <cstdint>
#include <string>
#include <utility>

namespace binjson2 {

namespace {

// The canonical text of a float is its stored bits, so every NaN payload and -0 survives.
void appendFloat32Bits(String& out, UInt32 bits)
{
    const std::array<Byte, 4> bytes{static_cast<Byte>(bits & 0xFF),
                                    static_cast<Byte>((bits >> 8) & 0xFF),
                                    static_cast<Byte>((bits >> 16) & 0xFF),
                                    static_cast<Byte>((bits >> 24) & 0xFF)};
    detail::appendHex(out, bytes);
}

void appendFloat64Bits(String& out, UInt64 bits)
{
    std::array<Byte, 8> bytes{};
    for (Size index = 0; index < bytes.size(); ++index)
    {
        bytes[index] = static_cast<Byte>((bits >> (8 * index)) & 0xFF);
    }
    detail::appendHex(out, bytes);
}

void appendGuid(String& out, const std::array<Byte, Guid::ByteCount>& bytes)
{
    out += "g:";
    out += detail::formatGuid(Guid{bytes});
}

// A validated typed-array element stream (Reader::readTypedArray). The bytes were checked, so
// the decode below is not a second validator: it only renders the elements.
void appendTypedArray(String& out, const Reader::TypedArrayView& view)
{
    out += "ta:";
    out += elementTypeName(view.elementType);
    out.push_back('[');

    Size position = 0;
    for (Size index = 0; index < view.count; ++index)
    {
        if (index > 0)
        {
            out.push_back(',');
        }

        switch (view.elementType)
        {
            case ElementType::Bool:
                out += ((view.data[index >> 3] >> (index & 7)) & 1u) != 0 ? "true" : "false";
                break;
            case ElementType::Int:
            {
                UInt64 raw = 0;
                const detail::VarintStatus status = detail::tryReadVarint(view.data, position, raw);
                BINJSON2_ASSERT(status == detail::VarintStatus::Ok);
                (void)status;
                out += "i:";
                out += std::to_string(detail::unZigzag(raw));
                break;
            }
            case ElementType::Float32:
            {
                out += "f:";
                appendFloat32Bits(out, static_cast<UInt32>(
                                           detail::loadLittleEndianAt(view.data, index * 4, 4)));
                break;
            }
            case ElementType::Float64:
            {
                out += "d:";
                appendFloat64Bits(out, detail::loadLittleEndianAt(view.data, index * 8, 8));
                break;
            }
            case ElementType::String:
            {
                UInt64 length = 0;
                const detail::VarintStatus status =
                    detail::tryReadVarint(view.data, position, length);
                BINJSON2_ASSERT(status == detail::VarintStatus::Ok);
                BINJSON2_ASSERT(length <= view.data.size() - position);
                (void)status;
                out += "s:";
                detail::appendHex(out, view.data.subspan(position, static_cast<Size>(length)));
                position += static_cast<Size>(length);
                break;
            }
            case ElementType::Guid:
            {
                const Bytes bytes = view.data.subspan(index * Guid::ByteCount, Guid::ByteCount);
                out += "g:";
                out += detail::formatGuid(Guid::fromBytes(bytes));
                break;
            }
        }
    }

    out.push_back(']');
}

// Appends the canonical text of the next value. Every read is the reader's own, so the first
// failing check, its code, its limit kind and its offset are the ones any other read reports.
Status appendCanonical(Reader& reader, String& out)
{
    const auto peeked = reader.peekTag();
    if (!peeked)
    {
        return std::unexpected(peeked.error());
    }
    const Byte tag = *peeked;

    switch (tokenOf(tag))
    {
        case Token::Null:
        {
            const Status status = reader.readNull();
            if (!status)
            {
                return status;
            }
            out += "null";
            return {};
        }
        case Token::Bool:
        {
            const auto value = reader.readBool();
            if (!value)
            {
                return std::unexpected(value.error());
            }
            out += (*value ? "true" : "false");
            return {};
        }
        case Token::Integer:
        {
            if (tag == TagUIntBig)
            {
                const auto value = reader.readUInt64();
                if (!value)
                {
                    return std::unexpected(value.error());
                }
                out += "i:";
                out += std::to_string(*value);
                return {};
            }
            const auto value = reader.readInt64();
            if (!value)
            {
                return std::unexpected(value.error());
            }
            out += "i:";
            out += std::to_string(*value);
            return {};
        }
        case Token::Float:
        {
            if (tag == TagFloat64)
            {
                const auto bits = reader.readFloat64Bits();
                if (!bits)
                {
                    return std::unexpected(bits.error());
                }
                out += "d:";
                appendFloat64Bits(out, *bits);
                return {};
            }
            const auto bits = reader.readFloat32Bits();
            if (!bits)
            {
                return std::unexpected(bits.error());
            }
            out += "f:";
            appendFloat32Bits(out, *bits);
            return {};
        }
        case Token::String:
        {
            const auto text = reader.readStringView();
            if (!text)
            {
                return std::unexpected(text.error());
            }
            out += "s:";
            detail::appendHex(out, Bytes{reinterpret_cast<const Byte*>(text->data()),
                                         text->size()});
            return {};
        }
        case Token::Binary:
        {
            const auto bytes = reader.readBinaryView();
            if (!bytes)
            {
                return std::unexpected(bytes.error());
            }
            out += "b:";
            detail::appendHex(out, *bytes);
            return {};
        }
        case Token::Guid:
        {
            const auto bytes = reader.readGuid();
            if (!bytes)
            {
                return std::unexpected(bytes.error());
            }
            appendGuid(out, *bytes);
            return {};
        }
        case Token::Timestamp:
        {
            const auto milliseconds = reader.readTimestamp();
            if (!milliseconds)
            {
                return std::unexpected(milliseconds.error());
            }
            out += "t:";
            out += std::to_string(*milliseconds);
            return {};
        }
        case Token::Array:
        {
            const auto count = reader.beginArray();
            if (!count)
            {
                return std::unexpected(count.error());
            }
            out.push_back('[');
            for (Size index = 0; index < *count; ++index)
            {
                if (index > 0)
                {
                    out.push_back(',');
                }
                if (const Status status = appendCanonical(reader, out); !status)
                {
                    return status;
                }
            }
            const Status closed = reader.endArray();
            if (!closed)
            {
                return closed;
            }
            out.push_back(']');
            return {};
        }
        case Token::Object:
        {
            const auto count = reader.beginObject();
            if (!count)
            {
                return std::unexpected(count.error());
            }
            out.push_back('{');
            for (Size index = 0; index < *count; ++index)
            {
                if (index > 0)
                {
                    out.push_back(',');
                }
                const auto key = reader.readKey();
                if (!key)
                {
                    return std::unexpected(key.error());
                }
                detail::appendHex(out, Bytes{reinterpret_cast<const Byte*>(key->data()),
                                             key->size()});
                out.push_back('=');
                if (const Status status = appendCanonical(reader, out); !status)
                {
                    return status;
                }
            }
            const Status closed = reader.endObject();
            if (!closed)
            {
                return closed;
            }
            out.push_back('}');
            return {};
        }
        case Token::TypedArray:
        {
            const auto view = reader.readTypedArray();
            if (!view)
            {
                return std::unexpected(view.error());
            }
            appendTypedArray(out, *view);
            return {};
        }
        case Token::Struct:
        {
            const auto view = reader.readStruct();
            if (!view)
            {
                return std::unexpected(view.error());
            }
            out += "st:";
            out += std::to_string(view->typeId);
            out.push_back(':');
            detail::appendHex(out, view->record);
            return {};
        }
        case Token::Block:
        {
            const auto view = reader.readBlock();
            if (!view)
            {
                return std::unexpected(view.error());
            }
            out += "bl:";
            out += std::to_string(view->typeId);
            out.push_back(':');
            out += std::to_string(view->recordSize);
            out.push_back(':');
            out += std::to_string(view->count);
            out.push_back(':');
            detail::appendHex(out, view->data);
            return {};
        }
        case Token::Extension:
        {
            const auto view = reader.readExtension();
            if (!view)
            {
                return std::unexpected(view.error());
            }
            out += "ex:";
            out += std::to_string(view->typeId);
            out.push_back(':');
            detail::appendHex(out, view->payload);
            return {};
        }
        case Token::EndOfData:
        {
            // peekTag returns a reserved tag raw (it is a byte, not a value). A null read is the
            // reader's own ReservedTag check at that offset, so the error is the reader's.
            const Status status = reader.readNull();
            BINJSON2_ASSERT(!status.has_value());
            return status;
        }
    }

    BINJSON2_ASSERT(false);
    return std::unexpected(Error{ErrorCode::ReservedTag});
}

} // namespace

Result<String> canonicalDump(Bytes data, ReadLimits limits, const TypeRegistry* types)
{
    Reader reader{data, limits, 0, types};
    String text;
    if (const Status status = appendCanonical(reader, text); !status)
    {
        return std::unexpected(status.error());
    }
    if (const Status status = reader.finish(); !status)
    {
        return std::unexpected(status.error());
    }
    return text;
}

Status transcode(Reader& reader, Writer& writer, bool unknownCounts)
{
    const auto peeked = reader.peekTag();
    if (!peeked)
    {
        return std::unexpected(peeked.error());
    }
    const Byte tag = *peeked;

    switch (tokenOf(tag))
    {
        case Token::Null:
        {
            const Status status = reader.readNull();
            if (!status)
            {
                return status;
            }
            writer.writeNull();
            return {};
        }
        case Token::Bool:
        {
            const auto value = reader.readBool();
            if (!value)
            {
                return std::unexpected(value.error());
            }
            writer.writeBool(*value);
            return {};
        }
        case Token::Integer:
        {
            if (tag == TagUIntBig)
            {
                const auto value = reader.readUInt64();
                if (!value)
                {
                    return std::unexpected(value.error());
                }
                writer.writeUInt64(*value);
                return {};
            }
            const auto value = reader.readInt64();
            if (!value)
            {
                return std::unexpected(value.error());
            }
            writer.writeInt64(*value);
            return {};
        }
        case Token::Float:
        {
            if (tag == TagFloat64)
            {
                const auto bits = reader.readFloat64Bits();
                if (!bits)
                {
                    return std::unexpected(bits.error());
                }
                writer.writeFloat64(std::bit_cast<Float64>(*bits));
                return {};
            }
            const auto bits = reader.readFloat32Bits();
            if (!bits)
            {
                return std::unexpected(bits.error());
            }
            writer.writeFloat32(std::bit_cast<Float32>(*bits));
            return {};
        }
        case Token::String:
        {
            const auto text = reader.readStringView();
            if (!text)
            {
                return std::unexpected(text.error());
            }
            writer.writeString(*text);
            return {};
        }
        case Token::Binary:
        {
            const auto bytes = reader.readBinaryView();
            if (!bytes)
            {
                return std::unexpected(bytes.error());
            }
            writer.writeBinary(*bytes);
            return {};
        }
        case Token::Guid:
        {
            const auto bytes = reader.readGuid();
            if (!bytes)
            {
                return std::unexpected(bytes.error());
            }
            writer.writeGuid(*bytes);
            return {};
        }
        case Token::Timestamp:
        {
            const auto milliseconds = reader.readTimestamp();
            if (!milliseconds)
            {
                return std::unexpected(milliseconds.error());
            }
            writer.writeTimestamp(*milliseconds);
            return {};
        }
        case Token::Array:
        {
            const auto count = reader.beginArray();
            if (!count)
            {
                return std::unexpected(count.error());
            }
            if (unknownCounts)
            {
                writer.beginArray();
            }
            else
            {
                writer.beginArray(*count);
            }
            for (Size index = 0; index < *count; ++index)
            {
                if (const Status status = transcode(reader, writer, unknownCounts); !status)
                {
                    return status;
                }
            }
            const Status closed = reader.endArray();
            if (!closed)
            {
                return closed;
            }
            writer.endArray();
            return {};
        }
        case Token::Object:
        {
            const auto count = reader.beginObject();
            if (!count)
            {
                return std::unexpected(count.error());
            }
            if (unknownCounts)
            {
                writer.beginObject();
            }
            else
            {
                writer.beginObject(*count);
            }
            for (Size index = 0; index < *count; ++index)
            {
                const auto key = reader.readKey();
                if (!key)
                {
                    return std::unexpected(key.error());
                }
                writer.key(*key);
                if (const Status status = transcode(reader, writer, unknownCounts); !status)
                {
                    return status;
                }
            }
            const Status closed = reader.endObject();
            if (!closed)
            {
                return closed;
            }
            writer.endObject();
            return {};
        }
        case Token::EndOfData:
        {
            const Status status = reader.readNull();
            BINJSON2_ASSERT(!status.has_value());
            return status;
        }
        default:
        {
            // Typed arrays and registered types: through the DOM, which keeps them exactly (the
            // C# w.WriteValue(r.ReadValue())).
            auto value = readValue(reader);
            if (!value)
            {
                return std::unexpected(value.error());
            }
            writeValue(writer, *value);
            return {};
        }
    }
}

} // namespace binjson2

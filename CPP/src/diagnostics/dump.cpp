#include <binjson2/diagnostics/dump.hpp>

#include <binjson2/dom/block.hpp>
#include <binjson2/dom/dom_reader.hpp>
#include <binjson2/dom/typed_array.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/json/json.hpp>

#include <internal/hex.hpp>
#include <internal/json_path.hpp>
#include <internal/tags.hpp>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <string>
#include <vector>

namespace binjson2 {

namespace {

// U+2026 HORIZONTAL ELLIPSIS: the C# dump cuts a byte column and the `... more bytes` line with
// this character, not with three periods.
constexpr StringView Ellipsis = "\xE2\x80\xA6";

constexpr Size BytesPerLine = 16;
constexpr Size HexColumnWidth = 50;
constexpr Size MaxIndentDepth = 20;
constexpr StringView PathIndent = "   ";

// A description keeps 57 of 60 UTF-16 code units, like the C# Substring(0, 57) + "...".
constexpr Size DescribeLimit = 60;
constexpr Size DescribeKeep = 57;

// The C# ToLowerInvariant() of BJType's names; TypedArray becomes one word.
[[nodiscard]] constexpr StringView typeName(Value::Kind kind) noexcept
{
    switch (kind)
    {
        case Value::Kind::Null: return "null";
        case Value::Kind::Bool: return "bool";
        case Value::Kind::Integer: return "integer";
        case Value::Kind::Float: return "float";
        case Value::Kind::String: return "string";
        case Value::Kind::Binary: return "binary";
        case Value::Kind::Array: return "array";
        case Value::Kind::Object: return "object";
        case Value::Kind::TypedArray: return "typedarray";
        case Value::Kind::Struct: return "struct";
        case Value::Kind::Block: return "block";
        case Value::Kind::Extension: return "extension";
        case Value::Kind::Guid: return "guid";
        case Value::Kind::Timestamp: return "timestamp";
    }
    return {};
}

// The label before the summary: the tag names the encoding where the value type does not.
[[nodiscard]] StringView describeKind(Byte tag, const Value& value) noexcept
{
    switch (tag)
    {
        case TagStringDef: return "string def";
        case TagStringRef: return "string ref";
        case TagFloat32:
        case TagFloat32Integral: return "float32";
        case TagFloat64: return "float64";
        default: return typeName(value.kind());
    }
}

// UTF-16 code units of valid UTF-8, the C# string length.
[[nodiscard]] Size utf16Length(StringView text) noexcept
{
    Size units = 0;
    for (Size index = 0; index < text.size();)
    {
        const auto lead = static_cast<UInt8>(text[index]);
        const Size bytes = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        units += bytes == 4 ? 2 : 1;
        index += bytes;
    }
    return units;
}

// The C# 60-unit cut. A cut through a surrogate pair leaves a lone high surrogate, which .NET
// encodes as U+FFFD; the replacement character keeps the encoded text identical.
[[nodiscard]] String truncateDescription(StringView text)
{
    if (utf16Length(text) <= DescribeLimit)
    {
        return String{text};
    }

    Size units = 0;
    Size cut = 0;
    bool split = false;
    while (cut < text.size())
    {
        const auto lead = static_cast<UInt8>(text[cut]);
        const Size bytes = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        const Size width = bytes == 4 ? 2 : 1;
        if (units + width > DescribeKeep)
        {
            split = width == 2 && units < DescribeKeep;
            break;
        }
        units += width;
        cut += bytes;
    }

    String result{text.substr(0, cut)};
    if (split)
    {
        result += "\xEF\xBF\xBD";
    }
    result += "...";
    return result;
}

// The C# Describe: a compact summary, then the kind label.
[[nodiscard]] String describeValue(Byte tag, const Value& value)
{
    String text;
    if (value.isTypedArray())
    {
        const TypedArray* array = *value.asTypedArray();
        text = String{elementTypeName(array->elementType())} + "[" +
               std::to_string(array->size()) + "]";
    }
    else if (value.isBlock())
    {
        const Block* block = *value.asBlock();
        text = "type " + std::to_string(block->typeId()) + ", " +
               std::to_string(block->count()) + " records of " +
               std::to_string(block->recordSize()) + " bytes";
    }
    else if (value.isBinary())
    {
        text = std::to_string((*value.asBinary()).size()) + " bytes";
    }
    else
    {
        // A malformed value cannot reach here: the reader accepted it. Non-finite numbers have no
        // JSON number form, so they are written as their names like the C# NonFinite.AsString.
        text = serializeJson(value, JsonOptions{}.withNonFinite(NonFinite::AsString));
    }

    return String{describeKind(tag, value)} + " " + truncateDescription(text);
}

// A lower-case hex offset with at least six digits (the C# ToString("x6")); a larger offset
// keeps all its digits.
void appendOffset(String& out, Size offset)
{
    char buffer[2 * sizeof(Size) + 1] = {};
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), offset, 16);
    Size digits = static_cast<Size>(result.ptr - buffer);
    for (; digits < 6; ++digits)
    {
        out.push_back('0');
    }
    out.append(buffer, result.ptr);
}

// One annotated line: the C# BJDump.Line, byte for byte.
void appendLine(String& out, Bytes data, Size start, Size end, StringView what, StringView path,
                Size depth)
{
    appendOffset(out, start);
    out += "  ";

    const Size shown = std::min(end - start, BytesPerLine);
    const bool truncated = end - start > shown;
    String bytes;
    bytes.reserve(BytesPerLine * 3 + Ellipsis.size());
    for (Size index = 0; index < shown; ++index)
    {
        detail::appendHexByte(bytes, data[start + index]);
        bytes.push_back(' ');
    }
    if (truncated)
    {
        bytes += Ellipsis;
    }

    // The column is 50 *characters* wide: two per byte, one space per byte, and the ellipsis
    // counts as one (it is three UTF-8 bytes, so its string length cannot be used here).
    const Size columns = shown * 3 + (truncated ? 1 : 0);
    out += bytes;
    if (columns < HexColumnWidth)
    {
        out.append(HexColumnWidth - columns, ' ');
    }

    out.append(std::min(depth, MaxIndentDepth) * 2, ' ');
    out += what;
    if (!path.empty())
    {
        out += PathIndent;
        out += path;
    }
    out.push_back('\n');
}

// One step of the JSON path the dump prints. The reader builds its own path for errors; this is
// the same form, filled by the dump recursion.
struct Segment final {
    bool isIndex = false;
    Size index = 0;
    StringView key{};
};

// The annotated walk: the C# BJDump.AnnotateValue, with the path tracked here instead of read
// from the reader's frames (the reader has no path accessor, ADR 0014).
class Annotator final {
public:
    Annotator(Reader& reader, Bytes data, Size maxBytes) noexcept
        : _reader{reader}, _data{data}, _maxBytes{maxBytes}
    {
    }

    Annotator(const Annotator&) = delete;
    Annotator& operator=(const Annotator&) = delete;
    Annotator(Annotator&&) = delete;
    Annotator& operator=(Annotator&&) = delete;
    ~Annotator() = default;

    // Appends the whole dump. False when a data error ended it (the ERROR line is already there).
    [[nodiscard]] bool run(String& out) { return annotateValue(0, out); }

    [[nodiscard]] bool stopped() const noexcept { return _stopped; }

private:
    [[nodiscard]] bool failed(const Error& error, String& out)
    {
        _failed = true;
        out += "ERROR ";
        out += error.to_string();
        out.push_back('\n');
        return false;
    }

    [[nodiscard]] String pathText() const
    {
        String path{"$"};
        for (const Segment& segment : _path)
        {
            if (segment.isIndex)
            {
                path.push_back('[');
                path += std::to_string(segment.index);
                path.push_back(']');
            }
            else
            {
                detail::appendPathKey(path, segment.key);
            }
        }
        return path;
    }

    [[nodiscard]] bool annotateValue(Size depth, String& out);

    Reader& _reader;
    Bytes _data;
    Size _maxBytes = 0;
    std::vector<Segment> _path{};
    bool _stopped = false;
    bool _failed = false;
};

bool Annotator::annotateValue(Size depth, String& out)
{
    if (_stopped)
    {
        return true;
    }

    const Size start = static_cast<Size>(_reader.position());
    if (start >= _maxBytes)
    {
        out += Ellipsis;
        out.push_back(' ');
        out += std::to_string(_data.size() - start);
        out += " more bytes\n";
        _stopped = true;
        return true;
    }

    const auto peeked = _reader.peekTag();
    if (!peeked)
    {
        return failed(peeked.error(), out);
    }
    const Byte tag = *peeked;

    switch (tokenOf(tag))
    {
        case Token::Array:
        {
            const auto count = _reader.beginArray();
            if (!count)
            {
                return failed(count.error(), out);
            }
            appendLine(out, _data, start, static_cast<Size>(_reader.position()),
                       "array[" + std::to_string(*count) + "]", pathText(), depth);

            _path.emplace_back();
            _path.back().isIndex = true;
            for (Size index = 0; index < *count; ++index)
            {
                if (_stopped)
                {
                    break;
                }
                _path.back().index = index;
                if (!annotateValue(depth + 1, out))
                {
                    _path.pop_back();
                    return false;
                }
            }
            _path.pop_back();

            if (!_stopped)
            {
                const Status closed = _reader.endArray();
                if (!closed)
                {
                    return failed(closed.error(), out);
                }
            }
            return true;
        }
        case Token::Object:
        {
            const auto count = _reader.beginObject();
            if (!count)
            {
                return failed(count.error(), out);
            }
            appendLine(out, _data, start, static_cast<Size>(_reader.position()),
                       "object{" + std::to_string(*count) + "}", pathText(), depth);

            _path.emplace_back();
            for (Size index = 0; index < *count; ++index)
            {
                if (_stopped)
                {
                    break;
                }

                const Size keyStart = static_cast<Size>(_reader.position());
                // The C# definition test, with the bounds guard the C# Annotate already has: a
                // truncated object reports the reader's error at ReadKey.
                const bool definition =
                    keyStart < _data.size() && (_data[keyStart] & 1) != 0;
                const auto key = _reader.readKey();
                if (!key)
                {
                    _path.pop_back();
                    return failed(key.error(), out);
                }
                _path.back().key = *key;

                String what{definition ? "key def " : "key ref "};
                detail::appendQuotedKey(what, *key);
                appendLine(out, _data, keyStart, static_cast<Size>(_reader.position()), what,
                           StringView{}, depth + 1);

                if (!annotateValue(depth + 1, out))
                {
                    _path.pop_back();
                    return false;
                }
            }
            _path.pop_back();

            if (!_stopped)
            {
                const Status closed = _reader.endObject();
                if (!closed)
                {
                    return failed(closed.error(), out);
                }
            }
            return true;
        }
        default:
        {
            const auto value = readValue(_reader);
            if (!value)
            {
                return failed(value.error(), out);
            }
            appendLine(out, _data, start, static_cast<Size>(_reader.position()),
                       describeValue(tag, *value), pathText(), depth);
            return true;
        }
    }
}

// Left-pads with spaces to `width` (C# PadLeft; never truncates).
void appendPaddedLeft(String& out, StringView text, Size width)
{
    if (text.size() < width)
    {
        out.append(width - text.size(), ' ');
    }
    out += text;
}

// Right-pads with spaces to `width` (C# PadRight; never truncates).
void appendPaddedRight(String& out, StringView text, Size width)
{
    out += text;
    if (text.size() < width)
    {
        out.append(width - text.size(), ' ');
    }
}

// The C# share: 100.0 * bytes / total with one fraction digit, rounded like .NET's "0.0" custom
// format, which rounds midpoints away from zero (not to even). One byte of sixteen is exactly
// 6.25 and must print 6.3; 31.25 must print 31.3.
//
// Twenty fraction digits are enough to read the deciding digit exactly: every value here is at
// least 0.05 when a midpoint matters (the smallest nonzero share is 100/total, and any midpoint
// of one decimal is k/10 + 0.05), where a double's ulp is about 7e-18, far above the 1e-20
// resolution of the twenty digits. The second fraction digit therefore decides: 5 or more rounds
// up, which is exactly "half away from zero" for a one-digit result.
[[nodiscard]] String shareText(Int64 bytes, Int64 total)
{
    const double share =
        total > 0 ? 100.0 * static_cast<double>(bytes) / static_cast<double>(total) : 0.0;

    char buffer[64] = {};
    const auto result =
        std::to_chars(buffer, buffer + sizeof(buffer) - 1, share, std::chars_format::fixed, 20);
    const StringView text{buffer, static_cast<Size>(result.ptr - buffer)};

    const Size point = text.find('.');
    if (point == StringView::npos)
    {
        // Not a finite share; the callers pass byte counts, so this cannot happen.
        BINJSON2_ASSERT(false);
        return "0.0";
    }

    UInt64 tenths = 0;
    for (Size index = 0; index < point; ++index)
    {
        tenths = tenths * 10 + static_cast<UInt64>(text[index] - '0');
    }
    tenths *= 10;
    if (point + 1 < text.size())
    {
        tenths += static_cast<UInt64>(text[point + 1] - '0');
    }
    if (point + 2 < text.size() && text[point + 2] >= '5')
    {
        ++tenths;
    }

    String out = std::to_string(tenths / 10);
    out.push_back('.');
    out += std::to_string(tenths % 10);
    return out;
}

} // namespace

// ---------------------------------------------------------------------------- stats

Int64 Stats::count(Value::Kind kind) const noexcept
{
    const auto index = static_cast<Size>(kind);
    return index < _counts.size() ? _counts[index] : 0;
}

void Stats::add(Value::Kind kind) noexcept
{
    const auto index = static_cast<Size>(kind);
    if (index < _counts.size())
    {
        ++_counts[index];
    }
}

String Stats::to_string() const
{
    String out;
    out += std::to_string(totalBytes);
    out += " bytes, ";
    out += std::to_string(values);
    out += " values, depth ";
    out += std::to_string(maxDepth);
    out.push_back('\n');

    const auto line = [this, &out](StringView what, Int64 bytes) {
        out += "  ";
        appendPaddedRight(out, what, 13);
        appendPaddedLeft(out, std::to_string(bytes), 10);
        out += " B ";
        appendPaddedLeft(out, shareText(bytes, totalBytes), 5);
        out.push_back('%');
    };

    line("keys", keyBytes);
    out += " (";
    out += std::to_string(keyDefinitions);
    out += " defined, ";
    out += std::to_string(keyReferences);
    out += " referenced)\n";

    line("strings", stringBytes);
    out += " (";
    out += std::to_string(count(Value::Kind::String));
    out += ", ";
    out += std::to_string(stringDefinitions);
    out += " interned, ";
    out += std::to_string(stringReferences);
    out += " references)\n";

    line("numbers", numberBytes);
    out += " (";
    out += std::to_string(count(Value::Kind::Integer));
    out += " integers, ";
    out += std::to_string(count(Value::Kind::Float));
    out += " floats)\n";

    line("containers", containerBytes);
    out += " (";
    out += std::to_string(count(Value::Kind::Array));
    out += " arrays, ";
    out += std::to_string(count(Value::Kind::Object));
    out += " objects)\n";

    line("binary", binaryBytes);
    out.push_back('\n');

    line("typed arrays", typedArrayBytes);
    out += " (";
    out += std::to_string(count(Value::Kind::TypedArray));
    out += ")\n";

    line("registered", registeredBytes);
    out += " (";
    out += std::to_string(count(Value::Kind::Struct));
    out += " structs, ";
    out += std::to_string(count(Value::Kind::Block));
    out += " blocks, ";
    out += std::to_string(count(Value::Kind::Extension));
    out += " extensions)\n";

    line("other", otherBytes);
    out += " (null, bool, guid, timestamp)";
    return out;
}

Status Stats::measureValue(Reader& reader, Bytes data, Stats& stats, Size depth)
{
    if (depth > static_cast<Size>(stats.maxDepth))
    {
        stats.maxDepth = static_cast<Int64>(depth);
    }
    ++stats.values;

    const Size start = static_cast<Size>(reader.position());
    const auto peeked = reader.peekTag();
    if (!peeked)
    {
        return std::unexpected(peeked.error());
    }
    const Byte tag = *peeked;
    const Token token = tokenOf(tag);

    if (token == Token::Array)
    {
        const auto count = reader.beginArray();
        if (!count)
        {
            return std::unexpected(count.error());
        }
        stats.add(Value::Kind::Array);
        stats.containerBytes += static_cast<Int64>(reader.position() - static_cast<Int64>(start));
        for (Size index = 0; index < *count; ++index)
        {
            if (const Status status = measureValue(reader, data, stats, depth + 1); !status)
            {
                return status;
            }
        }
        const Status closed = reader.endArray();
        if (!closed)
        {
            return closed;
        }
        return {};
    }

    if (token == Token::Object)
    {
        const auto count = reader.beginObject();
        if (!count)
        {
            return std::unexpected(count.error());
        }
        stats.add(Value::Kind::Object);
        stats.containerBytes += static_cast<Int64>(reader.position() - static_cast<Int64>(start));
        for (Size index = 0; index < *count; ++index)
        {
            const Size keyStart = static_cast<Size>(reader.position());
            // The C# test reads data[keyStart] unguarded; a truncated object would read past the
            // buffer there. The guard leaves the failure to ReadKey, which reports the reader's
            // own Truncated error (ADR 0014 section 5).
            if (keyStart < data.size() && (data[keyStart] & 1) != 0)
            {
                ++stats.keyDefinitions;
            }
            else
            {
                ++stats.keyReferences;
            }
            const auto key = reader.readKey();
            if (!key)
            {
                return std::unexpected(key.error());
            }
            stats.keyBytes +=
                static_cast<Int64>(reader.position() - static_cast<Int64>(keyStart));
            if (const Status status = measureValue(reader, data, stats, depth + 1); !status)
            {
                return status;
            }
        }
        const Status closed = reader.endObject();
        if (!closed)
        {
            return closed;
        }
        return {};
    }

    const Status skipped = reader.skipValue();
    if (!skipped)
    {
        return skipped;
    }
    const Int64 size = static_cast<Int64>(reader.position() - static_cast<Int64>(start));

    switch (token)
    {
        case Token::Integer:
            stats.add(Value::Kind::Integer);
            stats.numberBytes += size;
            return {};
        case Token::Float:
            stats.add(Value::Kind::Float);
            stats.numberBytes += size;
            return {};
        case Token::String:
            stats.add(Value::Kind::String);
            stats.stringBytes += size;
            if (tag == TagStringDef)
            {
                ++stats.stringDefinitions;
            }
            else if (tag == TagStringRef)
            {
                ++stats.stringReferences;
            }
            return {};
        case Token::Binary:
            stats.add(Value::Kind::Binary);
            stats.binaryBytes += size;
            return {};
        case Token::TypedArray:
            stats.add(Value::Kind::TypedArray);
            stats.typedArrayBytes += size;
            return {};
        case Token::Struct:
            stats.add(Value::Kind::Struct);
            stats.registeredBytes += size;
            return {};
        case Token::Block:
            stats.add(Value::Kind::Block);
            stats.registeredBytes += size;
            return {};
        case Token::Extension:
            stats.add(Value::Kind::Extension);
            stats.registeredBytes += size;
            return {};
        case Token::Null:
            stats.add(Value::Kind::Null);
            stats.otherBytes += size;
            return {};
        case Token::Bool:
            stats.add(Value::Kind::Bool);
            stats.otherBytes += size;
            return {};
        case Token::Guid:
            stats.add(Value::Kind::Guid);
            stats.otherBytes += size;
            return {};
        case Token::Timestamp:
            stats.add(Value::Kind::Timestamp);
            stats.otherBytes += size;
            return {};
        // The containers were measured above, and a reserved tag already failed in skipValue
        // (the C# Peek throws before Skip).
        case Token::Array:
        case Token::Object:
        case Token::EndOfData:
            break;
    }

    BINJSON2_ASSERT(false);
    return {};
}

// ---------------------------------------------------------------------------- public

String annotate(Bytes data, Size maxBytes, ReadLimits limits, const TypeRegistry* types)
{
    String out;
    Reader reader{data, limits, 0, types};
    Annotator annotator{reader, data, maxBytes};
    const bool complete = annotator.run(out);

    const Size position = static_cast<Size>(reader.position());
    if (complete && !annotator.stopped() && position < data.size())
    {
        out += "ERROR TrailingBytes: ";
        out += std::to_string(data.size() - position);
        out += " bytes after the root value\n";
    }
    return out;
}

Result<Stats> measure(Bytes data, ReadLimits limits, const TypeRegistry* types)
{
    Stats stats;
    stats.totalBytes = static_cast<Int64>(data.size());

    Reader reader{data, limits, 0, types};
    if (const Status status = Stats::measureValue(reader, data, stats, 1); !status)
    {
        return std::unexpected(status.error());
    }
    if (const Status status = reader.finish(); !status)
    {
        return std::unexpected(status.error());
    }
    return stats;
}

} // namespace binjson2

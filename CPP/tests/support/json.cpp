#include "json.hpp"

#include <charconv>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace test_support {

JsonError::JsonError(std::string message, std::size_t line, std::size_t column)
    : std::runtime_error{std::move(message)}, _line{line}, _column{column}
{
}

JsonValue JsonValue::makeBool(bool value)
{
    JsonValue result;
    result._kind = Kind::Bool;
    result._bool = value;
    return result;
}

JsonValue JsonValue::makeNumber(std::string lexeme, bool integer)
{
    JsonValue result;
    result._kind = Kind::Number;
    result._integer = integer;
    result._text = std::move(lexeme);
    return result;
}

JsonValue JsonValue::makeString(std::string value)
{
    JsonValue result;
    result._kind = Kind::String;
    result._text = std::move(value);
    return result;
}

JsonValue JsonValue::makeArray(std::vector<JsonValue> items)
{
    JsonValue result;
    result._kind = Kind::Array;
    result._items = std::move(items);
    return result;
}

JsonValue JsonValue::makeObject(std::vector<std::pair<std::string, JsonValue>> fields)
{
    JsonValue result;
    result._kind = Kind::Object;
    result._fields = std::move(fields);
    return result;
}

namespace {

[[noreturn]] void wrongKind(JsonValue::Kind expected)
{
    const char* name = "value";
    switch (expected)
    {
        case JsonValue::Kind::Null: name = "null"; break;
        case JsonValue::Kind::Bool: name = "bool"; break;
        case JsonValue::Kind::Number: name = "number"; break;
        case JsonValue::Kind::String: name = "string"; break;
        case JsonValue::Kind::Array: name = "array"; break;
        case JsonValue::Kind::Object: name = "object"; break;
    }
    throw std::logic_error{std::string{"JsonValue is not a "} + name};
}

void requireKind(const JsonValue& value, JsonValue::Kind expected)
{
    if (value.kind() != expected)
    {
        wrongKind(expected);
    }
}

} // namespace

bool JsonValue::asBool() const
{
    requireKind(*this, Kind::Bool);
    return _bool;
}

std::int64_t JsonValue::asInt64() const
{
    requireKind(*this, Kind::Number);
    std::int64_t parsed = 0;
    const auto result = std::from_chars(_text.data(), _text.data() + _text.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != _text.data() + _text.size())
    {
        throw std::out_of_range{"number " + _text + " does not fit in int64"};
    }
    return parsed;
}

std::uint64_t JsonValue::asUInt64() const
{
    requireKind(*this, Kind::Number);
    std::uint64_t parsed = 0;
    const auto result = std::from_chars(_text.data(), _text.data() + _text.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != _text.data() + _text.size())
    {
        throw std::out_of_range{"number " + _text + " does not fit in uint64"};
    }
    return parsed;
}

double JsonValue::asDouble() const
{
    requireKind(*this, Kind::Number);
    double parsed = 0.0;
    const auto result = std::from_chars(_text.data(), _text.data() + _text.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != _text.data() + _text.size())
    {
        throw std::out_of_range{"number " + _text + " does not fit in double"};
    }
    return parsed;
}

std::string_view JsonValue::asString() const
{
    requireKind(*this, Kind::String);
    return _text;
}

const std::vector<JsonValue>& JsonValue::items() const
{
    requireKind(*this, Kind::Array);
    return _items;
}

const std::vector<std::pair<std::string, JsonValue>>& JsonValue::fields() const
{
    requireKind(*this, Kind::Object);
    return _fields;
}

const JsonValue* JsonValue::find(std::string_view key) const noexcept
{
    if (_kind != Kind::Object)
    {
        return nullptr;
    }
    for (const auto& [name, value] : _fields)
    {
        if (name == key)
        {
            return &value;
        }
    }
    return nullptr;
}

const JsonValue& JsonValue::at(std::string_view key) const
{
    const JsonValue* found = find(key);
    if (found == nullptr)
    {
        throw std::out_of_range{"missing key \"" + std::string{key} + "\""};
    }
    return *found;
}

namespace {

class Parser final {
public:
    Parser(std::string_view text, std::string_view source) : _text{text}, _source{source} {}

    JsonValue parseDocument()
    {
        skipWhitespace();
        JsonValue value = parseValue(0);
        skipWhitespace();
        if (!isAtEnd())
        {
            fail("trailing characters after the JSON document");
        }
        return value;
    }

private:
    static constexpr int MaxDepth = 256;

    [[nodiscard]] bool isAtEnd() const noexcept { return _pos >= _text.size(); }

    [[nodiscard]] char peek() const noexcept { return isAtEnd() ? '\0' : _text[_pos]; }

    char take()
    {
        const char current = _text[_pos++];
        if (current == '\n')
        {
            ++_line;
            _column = 1;
        }
        else
        {
            ++_column;
        }
        return current;
    }

    void expect(char expected)
    {
        if (isAtEnd() || peek() != expected)
        {
            fail(std::string{"expected '"} + expected + "'");
        }
        take();
    }

    [[noreturn]] void fail(std::string_view message) const
    {
        std::string text;
        text.reserve(_source.size() + message.size() + 32);
        if (!_source.empty())
        {
            text += _source;
            text += ':';
        }
        text += std::to_string(_line);
        text += ':';
        text += std::to_string(_column);
        text += ": ";
        text += message;
        throw JsonError{std::move(text), _line, _column};
    }

    void skipWhitespace()
    {
        while (!isAtEnd())
        {
            const char current = peek();
            if (current == ' ' || current == '\t' || current == '\n' || current == '\r')
            {
                take();
            }
            else
            {
                return;
            }
        }
    }

    JsonValue parseValue(int depth)
    {
        if (depth > MaxDepth)
        {
            fail("JSON nesting is too deep");
        }
        if (isAtEnd())
        {
            fail("unexpected end of the JSON document");
        }

        switch (peek())
        {
            case '{': return parseObject(depth);
            case '[': return parseArray(depth);
            case '"': take(); return JsonValue::makeString(parseStringBody());
            case 't': parseLiteral("true"); return JsonValue::makeBool(true);
            case 'f': parseLiteral("false"); return JsonValue::makeBool(false);
            case 'n': parseLiteral("null"); return JsonValue{};
            default: return parseNumber();
        }
    }

    void parseLiteral(std::string_view literal)
    {
        for (const char expected : literal)
        {
            if (isAtEnd() || peek() != expected)
            {
                fail("invalid literal, expected \"" + std::string{literal} + "\"");
            }
            take();
        }
    }

    JsonValue parseObject(int depth)
    {
        take(); // '{'
        std::vector<std::pair<std::string, JsonValue>> fields;
        skipWhitespace();
        if (!isAtEnd() && peek() == '}')
        {
            take();
            return JsonValue::makeObject(std::move(fields));
        }

        while (true)
        {
            skipWhitespace();
            if (isAtEnd() || peek() != '"')
            {
                fail("expected a string key");
            }
            take();
            std::string key = parseStringBody();
            skipWhitespace();
            expect(':');
            skipWhitespace();
            JsonValue value = parseValue(depth + 1);
            fields.emplace_back(std::move(key), std::move(value));
            skipWhitespace();
            if (isAtEnd())
            {
                fail("unterminated object");
            }
            if (peek() == ',')
            {
                take();
                continue;
            }
            if (peek() == '}')
            {
                take();
                return JsonValue::makeObject(std::move(fields));
            }
            fail("expected ',' or '}' in an object");
        }
    }

    JsonValue parseArray(int depth)
    {
        take(); // '['
        std::vector<JsonValue> items;
        skipWhitespace();
        if (!isAtEnd() && peek() == ']')
        {
            take();
            return JsonValue::makeArray(std::move(items));
        }

        while (true)
        {
            skipWhitespace();
            items.push_back(parseValue(depth + 1));
            skipWhitespace();
            if (isAtEnd())
            {
                fail("unterminated array");
            }
            if (peek() == ',')
            {
                take();
                continue;
            }
            if (peek() == ']')
            {
                take();
                return JsonValue::makeArray(std::move(items));
            }
            fail("expected ',' or ']' in an array");
        }
    }

    // The opening quote is already consumed.
    std::string parseStringBody()
    {
        std::string result;
        while (true)
        {
            if (isAtEnd())
            {
                fail("unterminated string");
            }
            const auto current = static_cast<unsigned char>(peek());
            if (current == '"')
            {
                take();
                return result;
            }
            if (current < 0x20)
            {
                fail("raw control character in a string");
            }
            if (current != '\\')
            {
                result.push_back(take());
                continue;
            }

            take(); // backslash
            if (isAtEnd())
            {
                fail("unterminated escape sequence");
            }
            switch (take())
            {
                case '"': result.push_back('"'); break;
                case '\\': result.push_back('\\'); break;
                case '/': result.push_back('/'); break;
                case 'b': result.push_back('\b'); break;
                case 'f': result.push_back('\f'); break;
                case 'n': result.push_back('\n'); break;
                case 'r': result.push_back('\r'); break;
                case 't': result.push_back('\t'); break;
                case 'u': appendEscapedCodePoint(result); break;
                default: fail("unknown escape sequence"); break;
            }
        }
    }

    void appendEscapedCodePoint(std::string& output)
    {
        std::uint32_t codePoint = parseHex4();
        if (codePoint >= 0xD800 && codePoint <= 0xDBFF)
        {
            if (isAtEnd() || peek() != '\\')
            {
                fail("unpaired high surrogate");
            }
            take();
            if (isAtEnd() || peek() != 'u')
            {
                fail("unpaired high surrogate");
            }
            take();
            const std::uint32_t low = parseHex4();
            if (low < 0xDC00 || low > 0xDFFF)
            {
                fail("unpaired high surrogate");
            }
            codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (low - 0xDC00);
        }
        else if (codePoint >= 0xDC00 && codePoint <= 0xDFFF)
        {
            fail("unpaired low surrogate");
        }
        appendUtf8(output, codePoint);
    }

    std::uint32_t parseHex4()
    {
        std::uint32_t value = 0;
        for (int index = 0; index < 4; ++index)
        {
            if (isAtEnd())
            {
                fail("truncated \\u escape");
            }
            const char digit = take();
            value <<= 4;
            if (digit >= '0' && digit <= '9')
            {
                value |= static_cast<std::uint32_t>(digit - '0');
            }
            else if (digit >= 'a' && digit <= 'f')
            {
                value |= static_cast<std::uint32_t>(digit - 'a' + 10);
            }
            else if (digit >= 'A' && digit <= 'F')
            {
                value |= static_cast<std::uint32_t>(digit - 'A' + 10);
            }
            else
            {
                fail("invalid hex digit in a \\u escape");
            }
        }
        return value;
    }

    static void appendUtf8(std::string& output, std::uint32_t codePoint)
    {
        if (codePoint <= 0x7F)
        {
            output.push_back(static_cast<char>(codePoint));
        }
        else if (codePoint <= 0x7FF)
        {
            output.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
            output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
        }
        else if (codePoint <= 0xFFFF)
        {
            output.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
            output.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
            output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
        }
        else
        {
            output.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
            output.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
            output.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
            output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
        }
    }

    JsonValue parseNumber()
    {
        const std::size_t start = _pos;
        bool integer = true;

        if (peek() == '-')
        {
            take();
        }
        if (isAtEnd())
        {
            fail("truncated number");
        }

        if (peek() == '0')
        {
            take();
        }
        else if (peek() >= '1' && peek() <= '9')
        {
            while (!isAtEnd() && peek() >= '0' && peek() <= '9')
            {
                take();
            }
        }
        else
        {
            fail("invalid number");
        }

        if (!isAtEnd() && peek() == '.')
        {
            integer = false;
            take();
            if (isAtEnd() || peek() < '0' || peek() > '9')
            {
                fail("expected a digit after the decimal point");
            }
            while (!isAtEnd() && peek() >= '0' && peek() <= '9')
            {
                take();
            }
        }

        if (!isAtEnd() && (peek() == 'e' || peek() == 'E'))
        {
            integer = false;
            take();
            if (!isAtEnd() && (peek() == '+' || peek() == '-'))
            {
                take();
            }
            if (isAtEnd() || peek() < '0' || peek() > '9')
            {
                fail("expected a digit in the exponent");
            }
            while (!isAtEnd() && peek() >= '0' && peek() <= '9')
            {
                take();
            }
        }

        return JsonValue::makeNumber(std::string{_text.substr(start, _pos - start)}, integer);
    }

    std::string_view _text;
    std::string_view _source;
    std::size_t _pos = 0;
    std::size_t _line = 1;
    std::size_t _column = 1;
};

} // namespace

JsonValue parseJson(std::string_view text, std::string_view source)
{
    Parser parser{text, source};
    return parser.parseDocument();
}

} // namespace test_support

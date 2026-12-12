#include "mini_json.hpp"

#include <string>

namespace binjson2::bench {

namespace {

constexpr Size MaxJsonDepth = 128;

[[nodiscard]] int hexValue(char character) noexcept
{
    if (character >= '0' && character <= '9')
    {
        return character - '0';
    }
    if (character >= 'a' && character <= 'f')
    {
        return character - 'a' + 10;
    }
    if (character >= 'A' && character <= 'F')
    {
        return character - 'A' + 10;
    }
    return -1;
}

void appendUtf8(String& text, UInt32 codePoint)
{
    if (codePoint <= 0x7F)
    {
        text.push_back(static_cast<char>(codePoint));
    }
    else if (codePoint <= 0x7FF)
    {
        text.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
        text.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    }
    else if (codePoint <= 0xFFFF)
    {
        text.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
        text.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        text.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    }
    else
    {
        text.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
        text.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
        text.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        text.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    }
}

class Parser final {
public:
    explicit Parser(StringView text) noexcept : _text{text} {}

    Parser(const Parser&) = delete;
    Parser& operator=(const Parser&) = delete;
    Parser(Parser&&) = delete;
    Parser& operator=(Parser&&) = delete;
    ~Parser() = default;

    [[nodiscard]] JsonValue parseDocument()
    {
        skipWhitespace();
        JsonValue value = parseValue(0);
        skipWhitespace();
        if (_position != _text.size())
        {
            fail("trailing characters");
        }
        return value;
    }

private:
    [[nodiscard]] bool atEnd() const noexcept { return _position >= _text.size(); }
    [[nodiscard]] char peek() const noexcept { return _text[_position]; }
    [[nodiscard]] bool peekIs(char character) const noexcept
    {
        return !atEnd() && peek() == character;
    }

    [[noreturn]] void fail(StringView message) const
    {
        Size line = 1;
        Size column = 1;
        const Size end = _position < _text.size() ? _position : _text.size();
        for (Size index = 0; index < end; ++index)
        {
            if (_text[index] == '\n')
            {
                ++line;
                column = 1;
            }
            else
            {
                ++column;
            }
        }
        throw BenchError("corpus JSON: " + String{message} + " at line " + std::to_string(line) +
                         ", column " + std::to_string(column));
    }

    void skipWhitespace() noexcept
    {
        while (!atEnd())
        {
            const char character = peek();
            if (character != ' ' && character != '\t' && character != '\n' &&
                character != '\r')
            {
                break;
            }
            ++_position;
        }
    }

    [[nodiscard]] bool consume(char character) noexcept
    {
        if (peekIs(character))
        {
            ++_position;
            return true;
        }
        return false;
    }

    void expect(char character)
    {
        if (!consume(character))
        {
            String message{"expected '"};
            message.push_back(character);
            message.push_back('\'');
            fail(message);
        }
    }

    [[nodiscard]] JsonValue parseValue(Size depth)
    {
        if (depth > MaxJsonDepth)
        {
            fail("nesting too deep");
        }
        if (atEnd())
        {
            fail("unexpected end of input");
        }

        const char character = peek();
        if (character == '{')
        {
            return parseObject(depth + 1);
        }
        if (character == '[')
        {
            return parseArray(depth + 1);
        }
        if (character == '"')
        {
            return JsonValue::string(parseString());
        }
        if (character == 't')
        {
            parseLiteral("true");
            return JsonValue::boolean(true);
        }
        if (character == 'f')
        {
            parseLiteral("false");
            return JsonValue::boolean(false);
        }
        if (character == 'n')
        {
            parseLiteral("null");
            return JsonValue{};
        }
        if (character == '-' || (character >= '0' && character <= '9'))
        {
            return JsonValue::number(parseNumber());
        }
        fail("unexpected character");
    }

    [[nodiscard]] JsonValue parseObject(Size depth)
    {
        expect('{');
        JsonValue::Object fields;
        skipWhitespace();
        if (consume('}'))
        {
            return JsonValue::object(std::move(fields));
        }
        while (true)
        {
            skipWhitespace();
            if (!peekIs('"'))
            {
                fail("expected an object key");
            }
            String key = parseString();
            skipWhitespace();
            expect(':');
            skipWhitespace();
            fields.emplace_back(std::move(key), parseValue(depth));
            skipWhitespace();
            if (consume(','))
            {
                continue;
            }
            expect('}');
            break;
        }
        return JsonValue::object(std::move(fields));
    }

    [[nodiscard]] JsonValue parseArray(Size depth)
    {
        expect('[');
        JsonValue::Array items;
        skipWhitespace();
        if (consume(']'))
        {
            return JsonValue::array(std::move(items));
        }
        while (true)
        {
            skipWhitespace();
            items.push_back(parseValue(depth));
            skipWhitespace();
            if (consume(','))
            {
                continue;
            }
            expect(']');
            break;
        }
        return JsonValue::array(std::move(items));
    }

    [[nodiscard]] String parseString()
    {
        expect('"');
        String text;
        while (true)
        {
            if (atEnd())
            {
                fail("unterminated string");
            }
            const char character = _text[_position++];
            if (character == '"')
            {
                return text;
            }
            if (character == '\\')
            {
                parseEscape(text);
                continue;
            }
            if (static_cast<unsigned char>(character) < 0x20)
            {
                fail("control character in string");
            }
            text.push_back(character);
        }
    }

    void parseEscape(String& text)
    {
        if (atEnd())
        {
            fail("unterminated escape");
        }
        const char character = _text[_position++];
        switch (character)
        {
            case '"': text.push_back('"'); return;
            case '\\': text.push_back('\\'); return;
            case '/': text.push_back('/'); return;
            case 'b': text.push_back('\b'); return;
            case 'f': text.push_back('\f'); return;
            case 'n': text.push_back('\n'); return;
            case 'r': text.push_back('\r'); return;
            case 't': text.push_back('\t'); return;
            case 'u':
            {
                const UInt32 first = parseHexCodeUnit();
                if (first >= 0xD800 && first <= 0xDBFF)
                {
                    if (!peekIs('\\'))
                    {
                        fail("missing low surrogate");
                    }
                    ++_position;
                    if (atEnd() || _text[_position++] != 'u')
                    {
                        fail("missing low surrogate");
                    }
                    const UInt32 second = parseHexCodeUnit();
                    if (second < 0xDC00 || second > 0xDFFF)
                    {
                        fail("invalid low surrogate");
                    }
                    appendUtf8(text, 0x10000 + ((first - 0xD800) << 10) + (second - 0xDC00));
                    return;
                }
                if (first >= 0xDC00 && first <= 0xDFFF)
                {
                    fail("unpaired low surrogate");
                }
                appendUtf8(text, first);
                return;
            }
            default: fail("invalid escape");
        }
    }

    [[nodiscard]] UInt32 parseHexCodeUnit()
    {
        UInt32 codeUnit = 0;
        for (int digit = 0; digit < 4; ++digit)
        {
            if (atEnd())
            {
                fail("truncated \\u escape");
            }
            const int value = hexValue(_text[_position]);
            if (value < 0)
            {
                fail("invalid \\u escape");
            }
            ++_position;
            codeUnit = (codeUnit << 4) | static_cast<UInt32>(value);
        }
        return codeUnit;
    }

    [[nodiscard]] String parseNumber()
    {
        const Size start = _position;
        if (consume('-'))
        {
            // A sign must be followed by a digit or a fraction.
        }
        bool hasDigit = false;
        while (!atEnd() && _text[_position] >= '0' && _text[_position] <= '9')
        {
            hasDigit = true;
            ++_position;
        }
        if (!hasDigit)
        {
            fail("invalid number");
        }
        if (consume('.'))
        {
            bool fractionDigit = false;
            while (!atEnd() && _text[_position] >= '0' && _text[_position] <= '9')
            {
                fractionDigit = true;
                ++_position;
            }
            if (!fractionDigit)
            {
                fail("invalid fraction");
            }
        }
        if (consume('e') || consume('E'))
        {
            static_cast<void>(consume('+'));
            static_cast<void>(consume('-'));
            bool exponentDigit = false;
            while (!atEnd() && _text[_position] >= '0' && _text[_position] <= '9')
            {
                exponentDigit = true;
                ++_position;
            }
            if (!exponentDigit)
            {
                fail("invalid exponent");
            }
        }
        return String{_text.substr(start, _position - start)};
    }

    void parseLiteral(StringView literal)
    {
        if (_text.size() - _position < literal.size() ||
            _text.substr(_position, literal.size()) != literal)
        {
            fail("invalid literal");
        }
        _position += literal.size();
    }

    StringView _text{};
    Size _position = 0;
};

} // namespace

BenchError::BenchError(const String& message) : std::runtime_error{message} {}

JsonValue JsonValue::boolean(bool value)
{
    JsonValue result;
    result._kind = Kind::Bool;
    result._bool = value;
    return result;
}

JsonValue JsonValue::number(String lexeme)
{
    JsonValue result;
    result._kind = Kind::Number;
    result._text = std::move(lexeme);
    return result;
}

JsonValue JsonValue::string(String value)
{
    JsonValue result;
    result._kind = Kind::String;
    result._text = std::move(value);
    return result;
}

JsonValue JsonValue::array(Array items)
{
    JsonValue result;
    result._kind = Kind::Array;
    result._items = std::move(items);
    return result;
}

JsonValue JsonValue::object(Object fields)
{
    JsonValue result;
    result._kind = Kind::Object;
    result._fields = std::move(fields);
    return result;
}

bool JsonValue::asBool() const
{
    if (!isBool())
    {
        throw BenchError("corpus JSON: expected a boolean");
    }
    return _bool;
}

StringView JsonValue::asString() const
{
    if (!isString())
    {
        throw BenchError("corpus JSON: expected a string");
    }
    return _text;
}

StringView JsonValue::asNumber() const
{
    if (!isNumber())
    {
        throw BenchError("corpus JSON: expected a number");
    }
    return _text;
}

const JsonValue::Array& JsonValue::items() const
{
    if (!isArray())
    {
        throw BenchError("corpus JSON: expected an array");
    }
    return _items;
}

const JsonValue::Object& JsonValue::fields() const
{
    if (!isObject())
    {
        throw BenchError("corpus JSON: expected an object");
    }
    return _fields;
}

const JsonValue* JsonValue::find(StringView key) const noexcept
{
    if (!isObject())
    {
        return nullptr;
    }
    for (const auto& field : _fields)
    {
        if (field.first == key)
        {
            return &field.second;
        }
    }
    return nullptr;
}

const JsonValue& JsonValue::at(StringView key) const
{
    const JsonValue* value = find(key);
    if (value == nullptr)
    {
        throw BenchError("corpus JSON: missing field '" + String{key} + "'");
    }
    return *value;
}

JsonValue parseJsonDocument(StringView text)
{
    Parser parser{text};
    return parser.parseDocument();
}

} // namespace binjson2::bench

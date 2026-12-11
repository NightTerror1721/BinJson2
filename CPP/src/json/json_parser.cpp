#include <binjson2/json/json.hpp>

#include <binjson2/dom/array.hpp>
#include <binjson2/dom/block.hpp>
#include <binjson2/dom/extension.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_value.hpp>
#include <binjson2/dom/typed_array.hpp>
#include <binjson2/types/registry.hpp>

#include "json_text.hpp"

#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace binjson2 {

namespace {

constexpr char16_t Bom = 0xFEFF;

[[nodiscard]] constexpr bool isDigit(char16_t character) noexcept
{
    return character >= u'0' && character <= u'9';
}

[[nodiscard]] constexpr bool isHexDigit(char16_t character) noexcept
{
    return (character >= u'0' && character <= u'9') ||
           (character >= u'a' && character <= u'f') ||
           (character >= u'A' && character <= u'F');
}

[[nodiscard]] constexpr UInt8 hexValue(char16_t character) noexcept
{
    if (character >= u'0' && character <= u'9')
    {
        return static_cast<UInt8>(character - u'0');
    }
    if (character >= u'a' && character <= u'f')
    {
        return static_cast<UInt8>(character - u'a' + 10);
    }
    return static_cast<UInt8>(character - u'A' + 10);
}

[[nodiscard]] String unicodeEscape(char16_t value)
{
    constexpr char Hex[] = "0123456789abcdef";
    String text{"\\u"};
    text.push_back(Hex[(value >> 12) & 0xF]);
    text.push_back(Hex[(value >> 8) & 0xF]);
    text.push_back(Hex[(value >> 4) & 0xF]);
    text.push_back(Hex[value & 0xF]);
    return text;
}

// A character for an error detail: printable ASCII as-is, anything else as \uXXXX.
[[nodiscard]] String characterText(char16_t value)
{
    if (value >= 0x20 && value <= 0x7E)
    {
        return String(1, static_cast<char>(value));
    }
    return unicodeEscape(value);
}

// The C# BJType spelling of a kind, used in struct field error details.
[[nodiscard]] constexpr StringView kindName(Value::Kind kind) noexcept
{
    switch (kind)
    {
        case Value::Kind::Null: return "Null";
        case Value::Kind::Bool: return "Bool";
        case Value::Kind::Integer: return "Integer";
        case Value::Kind::Float: return "Float";
        case Value::Kind::String: return "String";
        case Value::Kind::Binary: return "Binary";
        case Value::Kind::Array: return "Array";
        case Value::Kind::Object: return "Object";
        case Value::Kind::TypedArray: return "TypedArray";
        case Value::Kind::Struct: return "Struct";
        case Value::Kind::Block: return "Block";
        case Value::Kind::Extension: return "Extension";
        case Value::Kind::Guid: return "Guid";
        case Value::Kind::Timestamp: return "Timestamp";
    }
    return {};
}

[[nodiscard]] const Value* findField(const Object& object, StringView key) noexcept
{
    const Size index = object.indexOf(key);
    return index == Object::Npos ? nullptr : &object.valueAt(index);
}

[[nodiscard]] bool tryParseElementType(StringView name, ElementType& type) noexcept
{
    constexpr std::array<ElementType, 6> Types{
        ElementType::Bool,    ElementType::Int,    ElementType::Float32,
        ElementType::Float64, ElementType::String, ElementType::Guid,
    };
    for (const ElementType candidate : Types)
    {
        if (elementTypeName(candidate) == name)
        {
            type = candidate;
            return true;
        }
    }
    return false;
}

// The effective decimal exponent of the first significant digit of a JSON number, clamped.
// On a from_chars out-of-range this decides overflow (>= 0) from underflow (< 0).
[[nodiscard]] Int32 numberDecimalExponent(std::u16string_view number) noexcept
{
    Size index = !number.empty() && number[0] == u'-' ? 1 : 0;
    const Size integerStart = index;
    while (index < number.size() && isDigit(number[index]))
    {
        ++index;
    }
    const Size integerDigits = index - integerStart;
    Int32 exponent = 0;
    bool found = false;
    for (Size position = integerStart; position < integerStart + integerDigits; ++position)
    {
        if (number[position] != u'0')
        {
            exponent = static_cast<Int32>(integerDigits - 1 - (position - integerStart));
            found = true;
            break;
        }
    }
    if (!found && index < number.size() && number[index] == u'.')
    {
        ++index;
        Int32 fractionIndex = 1;
        while (index < number.size() && isDigit(number[index]))
        {
            if (number[index] != u'0')
            {
                exponent = -fractionIndex;
                found = true;
                break;
            }
            ++index;
            ++fractionIndex;
        }
    }
    if (!found)
    {
        return 0;
    }

    // The explicit exponent, clamped so a million-digit exponent cannot overflow.
    for (Size position = index; position < number.size(); ++position)
    {
        if (number[position] != u'e' && number[position] != u'E')
        {
            continue;
        }
        ++position;
        bool negative = false;
        if (position < number.size() && (number[position] == u'+' || number[position] == u'-'))
        {
            negative = number[position] == u'-';
            ++position;
        }
        Int64 explicitExponent = 0;
        while (position < number.size() && isDigit(number[position]))
        {
            if (explicitExponent < 100000)
            {
                explicitExponent = explicitExponent * 10 + (number[position] - u'0');
            }
            ++position;
        }
        if (negative)
        {
            explicitExponent = -explicitExponent;
        }
        const Int64 combined = static_cast<Int64>(exponent) + explicitExponent;
        if (combined < -100000)
        {
            return -100000;
        }
        if (combined > 100000)
        {
            return 100000;
        }
        return static_cast<Int32>(combined);
    }
    return exponent;
}

// JSON text to DOM (spec/FORMAT.md, section 13). This is the C# BJJsonParser over the UTF-16
// code units of the converted input, so line, column and offset match it exactly.
class JsonParser final {
public:
    JsonParser(std::u16string_view text, const ReadLimits& limits, const JsonOptions& options)
        : _text{text}, _limits{limits}, _options{options}
    {
    }

    JsonParser(const JsonParser&) = delete;
    JsonParser& operator=(const JsonParser&) = delete;
    JsonParser(JsonParser&&) = delete;
    JsonParser& operator=(JsonParser&&) = delete;
    ~JsonParser() = default;

    [[nodiscard]] Result<Value> parseDocument();

private:
    // ------------------------------------------------------------------ grammar
    [[nodiscard]] bool parseValue(Value& value);
    [[nodiscard]] bool parseArray(Value& value);
    [[nodiscard]] bool parseObject(Value& value);
    [[nodiscard]] bool parseTagged(StringView tag, Size at, Value& value);
    [[nodiscard]] bool parseNumber(bool forceDouble, Value& value);
    [[nodiscard]] bool parseString(String& text);

    // ------------------------------------------------------------------ typed arrays and registered types
    [[nodiscard]] bool parsePrecise(Value& value);
    [[nodiscard]] bool parseTypedArray(Size at, Value& value);
    [[nodiscard]] bool parseRawStruct(Size at, Value& value);
    [[nodiscard]] bool parseRawBlock(Size at, Value& value);
    [[nodiscard]] bool parseRawExtension(Size at, Value& value);
    [[nodiscard]] bool parseRawFields(StringView tag, Size at, bool block, UInt32& id,
                                      Int64& size, Int64& count, ByteVector& data);
    [[nodiscard]] bool parseNamedType(StringView tag, Size at, Value& value);

    // Fills one record from an object with exactly the layout fields (any order) or an array
    // with one value per field in order (the C# BJStructLayout.FromValue rules).
    [[nodiscard]] Status fillRecord(const StructLayout& layout, const Value& payload,
                                    MutableBytes record);
    [[nodiscard]] Status setRecordField(const StructLayout& layout, MutableBytes record,
                                        Size index, const Value& value);

    // ------------------------------------------------------------------ cursor helpers
    [[nodiscard]] bool skipWhite();
    [[nodiscard]] bool parseStringValue(StringView tag, String& text);
    [[nodiscard]] bool expectWord(StringView word);
    [[nodiscard]] bool expect(char16_t character);
    [[nodiscard]] bool tryConsume(char16_t character) noexcept;
    [[nodiscard]] bool readHex4(char16_t& value);
    [[nodiscard]] bool enter();
    [[nodiscard]] bool checkStringBytes(const String& text, Size at);

    // ------------------------------------------------------------------ errors
    bool fail(Error error);
    [[nodiscard]] Error syntax(String detail) const;
    [[nodiscard]] Error syntaxAt(Size at, String detail) const;
    [[nodiscard]] Error error(ErrorCode code, String detail, LimitKind limit) const;
    [[nodiscard]] Error rewritten(const Error& error, StringView tag, Size at) const;

    [[nodiscard]] Int32 lineOf(Size at) const noexcept;
    [[nodiscard]] Int32 columnOf(Size at) const noexcept;

    std::u16string_view _text{};
    ReadLimits _limits{};
    JsonOptions _options{};
    Size _pos = 0;
    Size _depth = 0;
    UInt64 _nodes = 0;
    // Inside $arr and struct payloads: every number with '.' or an exponent is a double (the
    // element or field type gives the precision).
    bool _preciseFloats = false;
    std::u16string _stringBuffer{};
    std::optional<Error> _error{};
};

Result<Value> JsonParser::parseDocument()
{
    if (_text.size() > _limits.maxDecodedBytes())
    {
        return std::unexpected(error(ErrorCode::LimitExceeded,
                                     "JSON text of " + std::to_string(_text.size()) +
                                         " characters over the limit.",
                                     LimitKind::DecodedBytes));
    }
    if (!_text.empty() && _text[0] == Bom)
    {
        _pos = 1;
    }

    Value value;
    if (!parseValue(value))
    {
        return std::unexpected(_error.value_or(Error{}));
    }
    if (!skipWhite())
    {
        return std::unexpected(_error.value_or(Error{}));
    }
    if (_pos != _text.size())
    {
        return std::unexpected(syntax("Unexpected text after the root value."));
    }
    return value;
}

// ---------------------------------------------------------------------------- grammar

bool JsonParser::parseValue(Value& value)
{
    if (!skipWhite())
    {
        return false;
    }
    if (_pos >= _text.size())
    {
        return fail(syntax("Expected a value, found the end of the text."));
    }
    if (++_nodes > _limits.maxNodes())
    {
        return fail(error(ErrorCode::LimitExceeded,
                          "More than " + std::to_string(_limits.maxNodes()) + " values.",
                          LimitKind::Nodes));
    }

    const char16_t character = _text[_pos];
    switch (character)
    {
        case u'{':
            return parseObject(value);
        case u'[':
            return parseArray(value);
        case u'"':
        {
            String text;
            if (!parseString(text))
            {
                return false;
            }
            value = Value::string(text);
            return true;
        }
        case u't':
            if (!expectWord("true"))
            {
                return false;
            }
            value = Value::boolean(true);
            return true;
        case u'f':
            if (!expectWord("false"))
            {
                return false;
            }
            value = Value::boolean(false);
            return true;
        case u'n':
            if (!expectWord("null"))
            {
                return false;
            }
            value = Value{};
            return true;
        default:
            if (character == u'-' || isDigit(character))
            {
                return parseNumber(false, value);
            }
            return fail(syntax("Unexpected character '" + characterText(character) + "'."));
    }
}

bool JsonParser::parseArray(Value& value)
{
    if (!enter())
    {
        return false;
    }
    ++_pos;
    auto array = std::make_shared<Array>();
    if (!skipWhite())
    {
        return false;
    }
    if (tryConsume(u']'))
    {
        --_depth;
        value = Value::array(std::move(array));
        return true;
    }
    while (true)
    {
        if (array->size() >= _limits.maxContainerCount())
        {
            return fail(error(ErrorCode::LimitExceeded,
                              "More than " + std::to_string(_limits.maxContainerCount()) +
                                  " elements.",
                              LimitKind::ContainerCount));
        }
        Value item;
        if (!parseValue(item))
        {
            return false;
        }
        array->add(std::move(item));
        if (!skipWhite())
        {
            return false;
        }
        if (tryConsume(u']'))
        {
            break;
        }
        if (!expect(u','))
        {
            return false;
        }
        if (!skipWhite())
        {
            return false;
        }
        if (_options.allowTrailingCommas() && tryConsume(u']'))
        {
            break;
        }
    }
    --_depth;
    value = Value::array(std::move(array));
    return true;
}

bool JsonParser::parseObject(Value& value)
{
    if (!enter())
    {
        return false;
    }
    ++_pos;
    auto object = std::make_shared<Object>();
    if (!skipWhite())
    {
        return false;
    }
    if (tryConsume(u'}'))
    {
        --_depth;
        value = Value::object(std::move(object));
        return true;
    }
    while (true)
    {
        if (!skipWhite())
        {
            return false;
        }
        const Size keyAt = _pos;
        if (_pos >= _text.size() || _text[_pos] != u'"')
        {
            return fail(syntax("Expected a key."));
        }
        String key;
        if (!parseString(key))
        {
            return false;
        }
        if (!key.empty() && key.front() == '$')
        {
            if (key.size() > 1 && key[1] == '$')
            {
                key.erase(0, 1);
            }
            else
            {
                if (!object->empty())
                {
                    return fail(syntaxAt(keyAt, "Key \"" + key + "\" starts with '$': write it as \"$" +
                                                    key +
                                                    "\" (tagged forms have a single key)."));
                }
                if (!skipWhite() || !expect(u':'))
                {
                    return false;
                }
                if (!parseTagged(key, keyAt, value))
                {
                    return false;
                }
                if (!skipWhite())
                {
                    return false;
                }
                if (!tryConsume(u'}'))
                {
                    return fail(syntax("A tagged form {\"" + key +
                                       "\":...} must have a single key."));
                }
                --_depth;
                return true;
            }
        }
        if (!skipWhite() || !expect(u':'))
        {
            return false;
        }
        if (object->size() >= _limits.maxContainerCount())
        {
            return fail(error(ErrorCode::LimitExceeded,
                              "More than " + std::to_string(_limits.maxContainerCount()) +
                                  " fields.",
                              LimitKind::ContainerCount));
        }
        Value fieldValue;
        if (!parseValue(fieldValue))
        {
            return false;
        }
        if (!object->tryAdd(key, std::move(fieldValue)))
        {
            return fail(Error{ErrorCode::DuplicateKey,
                              "Key \"" + key + "\" appears twice in the object.",
                              static_cast<Int64>(keyAt), String{}, LimitKind::None,
                              lineOf(keyAt), columnOf(keyAt)});
        }
        if (!skipWhite())
        {
            return false;
        }
        if (tryConsume(u'}'))
        {
            break;
        }
        if (!expect(u','))
        {
            return false;
        }
        if (!skipWhite())
        {
            return false;
        }
        if (_options.allowTrailingCommas() && tryConsume(u'}'))
        {
            break;
        }
    }
    --_depth;
    value = Value::object(std::move(object));
    return true;
}

bool JsonParser::parseTagged(StringView tag, Size at, Value& value)
{
    if (!skipWhite())
    {
        return false;
    }

    if (tag == "$bin")
    {
        String text;
        if (!parseStringValue(tag, text))
        {
            return false;
        }
        ByteVector bytes;
        const detail::Base64Decode decoded =
            detail::decodeBase64(text, _limits.maxBinaryBytes(), bytes);
        if (decoded.status == detail::Base64Status::Invalid)
        {
            return fail(syntaxAt(at, "$bin is not valid base64."));
        }
        if (decoded.status == detail::Base64Status::TooLarge)
        {
            return fail(error(ErrorCode::LimitExceeded,
                              "Binary of " + std::to_string(decoded.size) +
                                  " bytes over the limit.",
                              LimitKind::BinaryBytes));
        }
        value = Value::binary(Bytes{bytes.data(), bytes.size()});
        return true;
    }

    if (tag == "$guid")
    {
        String text;
        if (!parseStringValue(tag, text))
        {
            return false;
        }
        Guid guid;
        if (!detail::tryParseGuid(text, guid))
        {
            return fail(syntaxAt(at, "$guid is not a guid."));
        }
        value = Value::guid(guid);
        return true;
    }

    if (tag == "$time")
    {
        if (_pos < _text.size() && _text[_pos] != u'"')
        {
            Value number;
            if (!parseNumber(false, number))
            {
                return false;
            }
            Int64 milliseconds = 0;
            if (!number.tryGetInt64(milliseconds))
            {
                return fail(syntaxAt(
                    at, "$time must be an ISO 8601 UTC string or whole milliseconds."));
            }
            value = Value::timestamp(milliseconds);
            return true;
        }
        String text;
        if (!parseStringValue(tag, text))
        {
            return false;
        }
        Int64 milliseconds = 0;
        if (!detail::tryParseTimestampText(text, milliseconds))
        {
            return fail(syntaxAt(at, "$time is not an ISO 8601 date."));
        }
        value = Value::timestamp(milliseconds);
        return true;
    }

    if (tag == "$f64")
    {
        if (_pos >= _text.size() || !(_text[_pos] == u'-' || isDigit(_text[_pos])))
        {
            return fail(syntaxAt(at, "$f64 must be a number."));
        }
        Value number;
        if (!parseNumber(true, number))
        {
            return false;
        }
        Float64 numberValue = 0;
        if (!number.tryGetFloat64(numberValue))
        {
            return fail(syntaxAt(at, "$f64 must be a number."));
        }
        value = Value::float64(numberValue);
        return true;
    }

    if (tag == "$arr")
    {
        return parseTypedArray(at, value);
    }
    if (tag == "$struct")
    {
        return parseRawStruct(at, value);
    }
    if (tag == "$block")
    {
        return parseRawBlock(at, value);
    }
    if (tag == "$ext")
    {
        return parseRawExtension(at, value);
    }
    return parseNamedType(tag, at, value);
}

// ---------------------------------------------------------------------------- typed arrays

bool JsonParser::parsePrecise(Value& value)
{
    const bool saved = _preciseFloats;
    _preciseFloats = true;
    const bool parsed = parseValue(value);
    _preciseFloats = saved;
    return parsed;
}

bool JsonParser::parseTypedArray(Size at, Value& value)
{
    Value spec;
    if (!parsePrecise(spec))
    {
        return false;
    }

    Object* object = nullptr;
    if (!spec.tryGetObject(object) || object->size() != 2)
    {
        return fail(syntaxAt(at, "$arr must be {\"t\":<element type>,\"v\":[…]}."));
    }
    const Value* typeField = findField(*object, "t");
    const Value* itemsField = findField(*object, "v");
    StringView typeName;
    Array* items = nullptr;
    if (typeField == nullptr || !typeField->tryGetString(typeName) || itemsField == nullptr ||
        !itemsField->tryGetArray(items))
    {
        return fail(syntaxAt(at, "$arr must be {\"t\":<element type>,\"v\":[…]}."));
    }

    ElementType elementType = ElementType::Bool;
    if (!tryParseElementType(typeName, elementType))
    {
        return fail(syntaxAt(at, "$arr has an unknown element type \"" + String{typeName} + "\"."));
    }

    const Size count = items->size();
    switch (elementType)
    {
        case ElementType::Bool:
        {
            std::vector<UInt8> values;
            values.reserve(count);
            for (Size index = 0; index < count; ++index)
            {
                bool element = false;
                if (!items->at(index).tryGetBool(element))
                {
                    return fail(syntaxAt(at, "$arr of bool: element " + std::to_string(index) +
                                                " is not a bool."));
                }
                values.push_back(element ? UInt8{1} : UInt8{0});
            }
            value = Value::typedArray(
                std::make_shared<TypedArray>(TypedArray::fromBools(std::move(values))));
            return true;
        }
        case ElementType::Int:
        {
            std::vector<Int64> values;
            values.reserve(count);
            for (Size index = 0; index < count; ++index)
            {
                const Value& item = items->at(index);
                if (!item.isInteger())
                {
                    return fail(syntaxAt(at, "$arr of int: element " + std::to_string(index) +
                                                " is not an integer."));
                }
                Int64 element = 0;
                if (!item.tryGetInt64(element))
                {
                    return fail(Error{ErrorCode::NumberOutOfRange,
                                      "$arr of int: element " + std::to_string(index) +
                                          " does not fit in 64 signed bits.",
                                      static_cast<Int64>(at), String{}, LimitKind::None,
                                      lineOf(at), columnOf(at)});
                }
                values.push_back(element);
            }
            value = Value::typedArray(
                std::make_shared<TypedArray>(TypedArray::fromInt64(std::move(values))));
            return true;
        }
        case ElementType::Float32:
        {
            std::vector<Float32> values;
            values.reserve(count);
            for (Size index = 0; index < count; ++index)
            {
                const Value& item = items->at(index);
                Float64 element = 0;
                if (!item.isNumber() || !item.tryGetFloat64(element))
                {
                    return fail(syntaxAt(at, "$arr of float32: element " +
                                                std::to_string(index) + " is not a number."));
                }
                values.push_back(static_cast<Float32>(element));
            }
            value = Value::typedArray(
                std::make_shared<TypedArray>(TypedArray::fromFloat32(std::move(values))));
            return true;
        }
        case ElementType::Float64:
        {
            std::vector<Float64> values;
            values.reserve(count);
            for (Size index = 0; index < count; ++index)
            {
                const Value& item = items->at(index);
                Float64 element = 0;
                if (!item.isNumber() || !item.tryGetFloat64(element))
                {
                    return fail(syntaxAt(at, "$arr of float64: element " +
                                                std::to_string(index) + " is not a number."));
                }
                values.push_back(element);
            }
            value = Value::typedArray(
                std::make_shared<TypedArray>(TypedArray::fromFloat64(std::move(values))));
            return true;
        }
        case ElementType::String:
        {
            std::vector<String> values;
            values.reserve(count);
            for (Size index = 0; index < count; ++index)
            {
                StringView element;
                if (!items->at(index).tryGetString(element))
                {
                    return fail(syntaxAt(at, "$arr of string: element " +
                                                std::to_string(index) + " is not a string."));
                }
                values.emplace_back(element);
            }
            value = Value::typedArray(
                std::make_shared<TypedArray>(TypedArray::fromStrings(std::move(values))));
            return true;
        }
        case ElementType::Guid:
        {
            std::vector<Guid> values;
            values.reserve(count);
            for (Size index = 0; index < count; ++index)
            {
                const Value& item = items->at(index);
                Guid element;
                if (item.isGuid())
                {
                    const auto guid = item.asGuid();
                    BINJSON2_ASSERT(guid.has_value());
                    element = guid.has_value() ? *guid : Guid{};
                }
                else
                {
                    StringView text;
                    if (!item.tryGetString(text) || !detail::tryParseGuid(text, element))
                    {
                        return fail(syntaxAt(at, "$arr of guid: element " +
                                                    std::to_string(index) +
                                                    " is not a guid."));
                    }
                }
                values.push_back(element);
            }
            value = Value::typedArray(
                std::make_shared<TypedArray>(TypedArray::fromGuids(std::move(values))));
            return true;
        }
    }
    return fail(syntaxAt(at, "$arr has an unknown element type."));
}

// ---------------------------------------------------------------------------- registered types

bool JsonParser::parseRawStruct(Size at, Value& value)
{
    UInt32 id = 0;
    Int64 size = -1;
    Int64 count = -1;
    ByteVector data;
    if (!parseRawFields("$struct", at, false, id, size, count, data))
    {
        return false;
    }

    const RegisteredType* type = nullptr;
    if (_options.types() != nullptr)
    {
        const RegisteredType* known = _options.types()->findStruct(id);
        if (known != nullptr)
        {
            if (known->size() != data.size())
            {
                return fail(Error{ErrorCode::StructSizeMismatch,
                                  "$struct " + known->toString() + " with " +
                                      std::to_string(data.size()) + " bytes, the layout has " +
                                      std::to_string(known->size()) + ".",
                                  static_cast<Int64>(at), String{}, LimitKind::None, lineOf(at),
                                  columnOf(at)});
            }
            type = known;
        }
    }
    value = Value::structValue(std::make_shared<StructValue>(
        StructValue::fromRaw(id, Bytes{data.data(), data.size()}, type)));
    return true;
}

bool JsonParser::parseRawBlock(Size at, Value& value)
{
    UInt32 id = 0;
    Int64 size = -1;
    Int64 count = -1;
    ByteVector data;
    if (!parseRawFields("$block", at, true, id, size, count, data))
    {
        return false;
    }

    const Size dataSize = data.size();
    const bool wrongShape =
        size == 0 ? dataSize != 0
                  : (count >= 0 ? count * size != static_cast<Int64>(dataSize)
                                : dataSize % static_cast<Size>(size) != 0);
    if (wrongShape)
    {
        return fail(syntaxAt(at, "$block data is not a whole number of records of " +
                                    std::to_string(size) + " bytes."));
    }
    if (size > 0)
    {
        count = static_cast<Int64>(dataSize) / size;
    }
    else if (count < 0)
    {
        return fail(syntaxAt(at, "$block with records of 0 bytes needs \"count\"."));
    }
    if (static_cast<UInt64>(count) > _limits.maxContainerCount())
    {
        return fail(error(ErrorCode::LimitExceeded,
                          "Block of " + std::to_string(count) + " records.",
                          LimitKind::ContainerCount));
    }

    const RegisteredType* type = nullptr;
    if (_options.types() != nullptr)
    {
        const RegisteredType* known = _options.types()->findStruct(id);
        if (known != nullptr)
        {
            if (known->size() != static_cast<Size>(size))
            {
                return fail(Error{ErrorCode::StructSizeMismatch,
                                  "$block of " + known->toString() + " with records of " +
                                      std::to_string(size) + " bytes, the layout has " +
                                      std::to_string(known->size()) + ".",
                                  static_cast<Int64>(at), String{}, LimitKind::None, lineOf(at),
                                  columnOf(at)});
            }
            type = known;
        }
    }
    value = Value::block(std::make_shared<Block>(Block::fromRaw(
        id, static_cast<UInt32>(size), static_cast<Size>(count),
        Bytes{data.data(), data.size()}, type)));
    return true;
}

bool JsonParser::parseRawExtension(Size at, Value& value)
{
    UInt32 id = 0;
    Int64 size = -1;
    Int64 count = -1;
    ByteVector data;
    if (!parseRawFields("$ext", at, false, id, size, count, data))
    {
        return false;
    }

    const RegisteredType* type = nullptr;
    if (_options.types() != nullptr)
    {
        type = _options.types()->findExtension(id);
    }
    value = Value::extension(std::make_shared<Extension>(
        Extension::fromRaw(id, Bytes{data.data(), data.size()}, type)));
    return true;
}

bool JsonParser::parseRawFields(StringView tag, Size at, bool block, UInt32& id, Int64& size,
                                Int64& count, ByteVector& data)
{
    Value spec;
    if (!parseValue(spec))
    {
        return false;
    }
    size = -1;
    count = -1;

    Object* object = nullptr;
    if (!spec.tryGetObject(object))
    {
        return fail(syntaxAt(at, String{tag} + " must be an object."));
    }

    Size expected = 2;
    const Value* idValue = findField(*object, "id");
    Int32 idNumber = 0;
    if (idValue == nullptr || !idValue->tryGetInt32(idNumber) || idNumber <= 0)
    {
        return fail(syntaxAt(at, String{tag} + " needs an \"id\" from 1 to 2^31-1."));
    }
    id = static_cast<UInt32>(idNumber);

    if (block)
    {
        ++expected;
        const Value* sizeValue = findField(*object, "size");
        Int32 sizeNumber = 0;
        if (sizeValue == nullptr || !sizeValue->tryGetInt32(sizeNumber) || sizeNumber < 0)
        {
            return fail(syntaxAt(at, String{tag} + " needs a \"size\" of 0 or more."));
        }
        size = sizeNumber;
        if (object->contains("count"))
        {
            ++expected;
            const Value* countValue = findField(*object, "count");
            Int32 countNumber = 0;
            if (countValue == nullptr || !countValue->tryGetInt32(countNumber) ||
                countNumber < 0)
            {
                return fail(syntaxAt(at, String{tag} + " has a bad \"count\"."));
            }
            count = countNumber;
        }
    }

    const Value* dataValue = findField(*object, "data");
    StringView text;
    if (dataValue == nullptr || !dataValue->tryGetString(text))
    {
        return fail(syntaxAt(at, String{tag} + " needs \"data\" in base64."));
    }
    if (object->size() != expected)
    {
        return fail(syntaxAt(at, String{tag} + " has unknown fields."));
    }
    const detail::Base64Decode decoded =
        detail::decodeBase64(text, _limits.maxBinaryBytes(), data);
    if (decoded.status == detail::Base64Status::Invalid)
    {
        return fail(syntaxAt(at, String{tag} + " data is not valid base64."));
    }
    if (decoded.status == detail::Base64Status::TooLarge)
    {
        return fail(error(ErrorCode::LimitExceeded,
                          String{tag} + " of " + std::to_string(decoded.size) +
                              " bytes over the limit.",
                          LimitKind::BinaryBytes));
    }
    return true;
}

bool JsonParser::parseNamedType(StringView tag, Size at, Value& value)
{
    const bool block = tag.size() >= 2 && tag.substr(tag.size() - 2) == "[]";
    const Size nameLength = tag.size() - (block ? 3 : 1);
    const StringView name = tag.substr(1, nameLength);

    const TypeRegistry* types = _options.types();
    const RegisteredType* registered = types != nullptr ? types->findByName(name) : nullptr;
    if (registered == nullptr || (block && registered->kind() != RegisteredKind::Struct))
    {
        return fail(syntaxAt(at, "Unknown tagged form \"" + String{tag} +
                                    "\" (a real key starting with '$' is written \"$" +
                                    String{tag} + "\"; registered types need JsonOptions::types)."));
    }

    if (registered->kind() == RegisteredKind::Struct)
    {
        const StructLayout& layout = registered->layout();
        Value payload;
        if (!parsePrecise(payload))
        {
            return false;
        }

        if (!block)
        {
            ByteVector record(layout.size());
            const Status status =
                fillRecord(layout, payload, MutableBytes{record.data(), record.size()});
            if (!status)
            {
                return fail(rewritten(status.error(), tag, at));
            }
            value = Value::structValue(std::make_shared<StructValue>(StructValue::fromRaw(
                registered->id(), Bytes{record.data(), record.size()}, registered)));
            return true;
        }

        Array* records = nullptr;
        if (!payload.tryGetArray(records))
        {
            return fail(syntaxAt(at, String{tag} + " must be an array of records."));
        }
        const UInt64 bytesNeeded = static_cast<UInt64>(records->size()) *
                                   static_cast<UInt64>(layout.size());
        if (bytesNeeded > _limits.maxBinaryBytes())
        {
            return fail(error(ErrorCode::LimitExceeded,
                              "Block of " + std::to_string(records->size()) +
                                  " records over the binary limit.",
                              LimitKind::BinaryBytes));
        }
        ByteVector data(static_cast<Size>(bytesNeeded));
        for (Size index = 0; index < records->size(); ++index)
        {
            const Status status =
                fillRecord(layout, records->at(index),
                           MutableBytes{data.data() + index * layout.size(), layout.size()});
            if (!status)
            {
                return fail(rewritten(status.error(), tag, at));
            }
        }
        value = Value::block(std::make_shared<Block>(
            Block::fromRaw(registered->id(), static_cast<UInt32>(layout.size()),
                           records->size(), Bytes{data.data(), data.size()}, registered)));
        return true;
    }

    // A registered extension without a converter keeps raw bytes.
    Value payload;
    if (!parseValue(payload))
    {
        return false;
    }
    ByteVector bytes;
    const auto binary = payload.asBinary();
    if (!binary.has_value())
    {
        return fail(syntaxAt(at, String{tag} + " holds raw bytes: {\"$bin\":\"…\"}."));
    }
    bytes.assign(binary->begin(), binary->end());
    if (bytes.size() > _limits.maxBinaryBytes())
    {
        return fail(error(ErrorCode::LimitExceeded,
                          String{tag} + " of " + std::to_string(bytes.size()) +
                              " bytes over the limit.",
                          LimitKind::BinaryBytes));
    }
    value = Value::extension(std::make_shared<Extension>(Extension::fromRaw(
        registered->id(), Bytes{bytes.data(), bytes.size()}, registered)));
    return true;
}

Status JsonParser::setRecordField(const StructLayout& layout, MutableBytes record, Size index,
                                  const Value& value)
{
    FieldValue field;
    switch (value.kind())
    {
        case Value::Kind::Bool:
            field = FieldValue::boolean(value.bits() != 0);
            break;
        case Value::Kind::Integer:
            field = value.numberKind() == NumberKind::UInt64
                        ? FieldValue::uint64(value.bits())
                        : FieldValue::int64(std::bit_cast<Int64>(value.bits()));
            break;
        case Value::Kind::Float:
            field = value.numberKind() == NumberKind::Float32
                        ? FieldValue::float32Bits(static_cast<UInt32>(value.bits()))
                        : FieldValue::float64Bits(value.bits());
            break;
        default:
        {
            const Field& current = layout.field(index);
            return std::unexpected(Error{
                ErrorCode::TypeMismatch,
                "Field \"" + current.name + "\" (" + String{fieldTypeName(current.type)} +
                    ") cannot hold a " + String{kindName(value.kind())} + "."});
        }
    }
    return layout.setField(record, index, field);
}

Status JsonParser::fillRecord(const StructLayout& layout, const Value& payload,
                              MutableBytes record)
{
    Object* object = nullptr;
    if (payload.tryGetObject(object))
    {
        if (object->size() != layout.fieldCount())
        {
            return std::unexpected(
                Error{ErrorCode::CustomTypeMismatch,
                      "The object has " + std::to_string(object->size()) + " fields, the struct " +
                          std::to_string(layout.fieldCount()) + "."});
        }
        for (Size index = 0; index < layout.fieldCount(); ++index)
        {
            const Value* field = findField(*object, layout.field(index).name);
            if (field == nullptr)
            {
                return std::unexpected(Error{ErrorCode::CustomTypeMismatch,
                                             "The object has no field \"" +
                                                 layout.field(index).name + "\"."});
            }
            if (const Status status = setRecordField(layout, record, index, *field); !status)
            {
                return status;
            }
        }
        return {};
    }

    Array* array = nullptr;
    if (payload.tryGetArray(array))
    {
        if (array->size() != layout.fieldCount())
        {
            return std::unexpected(
                Error{ErrorCode::CustomTypeMismatch,
                      "The array has " + std::to_string(array->size()) +
                          " elements, the struct " + std::to_string(layout.fieldCount()) +
                          " fields."});
        }
        for (Size index = 0; index < layout.fieldCount(); ++index)
        {
            if (const Status status = setRecordField(layout, record, index, array->at(index));
                !status)
            {
                return status;
            }
        }
        return {};
    }

    return std::unexpected(Error{ErrorCode::CustomTypeMismatch,
                                 "A struct is read from an object with its fields or an array of "
                                 "numbers, not a " +
                                     String{kindName(payload.kind())} + "."});
}

// ---------------------------------------------------------------------------- numbers

bool JsonParser::parseNumber(bool forceDouble, Value& value)
{
    const Size start = _pos;
    bool isFloat = false;
    if (_text[_pos] == u'-')
    {
        ++_pos;
    }
    if (_pos >= _text.size() || !isDigit(_text[_pos]))
    {
        return fail(syntax("Invalid number."));
    }
    if (_text[_pos] == u'0')
    {
        ++_pos;
        if (_pos < _text.size() && isDigit(_text[_pos]))
        {
            return fail(syntaxAt(start, "Numbers cannot have leading zeros."));
        }
    }
    else
    {
        while (_pos < _text.size() && isDigit(_text[_pos]))
        {
            ++_pos;
        }
    }
    if (_pos < _text.size() && _text[_pos] == u'.')
    {
        isFloat = true;
        ++_pos;
        if (_pos >= _text.size() || !isDigit(_text[_pos]))
        {
            return fail(syntax("Expected a digit after the decimal point."));
        }
        while (_pos < _text.size() && isDigit(_text[_pos]))
        {
            ++_pos;
        }
    }
    if (_pos < _text.size() && (_text[_pos] == u'e' || _text[_pos] == u'E'))
    {
        isFloat = true;
        ++_pos;
        if (_pos < _text.size() && (_text[_pos] == u'+' || _text[_pos] == u'-'))
        {
            ++_pos;
        }
        if (_pos >= _text.size() || !isDigit(_text[_pos]))
        {
            return fail(syntax("Expected a digit in the exponent."));
        }
        while (_pos < _text.size() && isDigit(_text[_pos]))
        {
            ++_pos;
        }
    }

    const std::u16string_view number = _text.substr(start, _pos - start);
    if (!isFloat && !forceDouble)
    {
        const bool negative = number[0] == u'-';
        UInt64 magnitude = 0;
        bool overflow = false;
        for (Size index = negative ? 1 : 0; index < number.size(); ++index)
        {
            const auto digit = static_cast<UInt64>(number[index] - u'0');
            if (magnitude > (std::numeric_limits<UInt64>::max() - digit) / 10)
            {
                overflow = true;
            }
            else
            {
                magnitude = magnitude * 10 + digit;
            }
        }

        constexpr UInt64 Int64Maximum = static_cast<UInt64>(std::numeric_limits<Int64>::max());
        constexpr UInt64 Int64MinimumMagnitude = Int64Maximum + 1;
        if (!overflow && (negative ? magnitude <= Int64MinimumMagnitude
                                   : magnitude <= Int64Maximum))
        {
            if (!negative)
            {
                value = Value::int64(static_cast<Int64>(magnitude));
            }
            else if (magnitude == Int64MinimumMagnitude)
            {
                value = Value::int64(std::numeric_limits<Int64>::min());
            }
            else
            {
                value = Value::int64(-static_cast<Int64>(magnitude));
            }
            return true;
        }
        if (!overflow && !negative)
        {
            value = Value::uint64(magnitude);
            return true;
        }
        // Too big for any integer: a 64-bit float.
    }

    std::array<char, 64> local{};
    String heap;
    const char* data = local.data();
    if (number.size() <= local.size())
    {
        for (Size index = 0; index < number.size(); ++index)
        {
            local[index] = static_cast<char>(number[index]);
        }
    }
    else
    {
        heap.reserve(number.size());
        for (const char16_t character : number)
        {
            heap.push_back(static_cast<char>(character));
        }
        data = heap.data();
    }

    Float64 parsed = 0;
    const auto result = std::from_chars(data, data + number.size(), parsed,
                                        std::chars_format::general);
    if (result.ec == std::errc::result_out_of_range)
    {
        // C# parses an overflow as infinity (rejected below) and an underflow as zero.
        if (numberDecimalExponent(number) >= 0)
        {
            return fail(syntaxAt(start, "Number out of the range of a 64-bit float."));
        }
        parsed = number[0] == u'-' ? -0.0 : 0.0;
    }
    else if (result.ec != std::errc{} || result.ptr != data + number.size() ||
             std::isinf(parsed))
    {
        return fail(syntaxAt(start, "Number out of the range of a 64-bit float."));
    }

    if (isFloat && !forceDouble && !_preciseFloats && detail::readsAsFloat32(parsed))
    {
        value = Value::float32(static_cast<Float32>(parsed));
        return true;
    }
    value = Value::float64(parsed);
    return true;
}

// ---------------------------------------------------------------------------- strings

bool JsonParser::parseString(String& text)
{
    const Size start = _pos;
    ++_pos;
    Size run = _pos;

    // Fast path: no escapes.
    while (_pos < _text.size())
    {
        const char16_t character = _text[_pos];
        if (character == u'"')
        {
            ++_pos;
            if (!detail::utf16ToUtf8(_text.substr(run, _pos - 1 - run), text))
            {
                return fail(syntaxAt(start, "String with an unpaired surrogate (not valid Unicode)."));
            }
            return checkStringBytes(text, start);
        }
        if (character == u'\\')
        {
            break;
        }
        if (character < 0x20)
        {
            return fail(syntax("Control character in a string (use " + unicodeEscape(character) +
                               ")."));
        }
        ++_pos;
    }

    _stringBuffer.assign(_text.substr(run, _pos - run));
    while (true)
    {
        if (_pos >= _text.size())
        {
            return fail(syntaxAt(start, "Unterminated string."));
        }
        const char16_t character = _text[_pos];
        if (character == u'"')
        {
            ++_pos;
            break;
        }
        if (character < 0x20)
        {
            return fail(syntax("Control character in a string."));
        }
        if (character != u'\\')
        {
            _stringBuffer.push_back(character);
            ++_pos;
            continue;
        }
        ++_pos;
        if (_pos >= _text.size())
        {
            return fail(syntaxAt(start, "Unterminated string."));
        }
        const char16_t escape = _text[_pos++];
        switch (escape)
        {
            case u'"': _stringBuffer.push_back(u'"'); break;
            case u'\\': _stringBuffer.push_back(u'\\'); break;
            case u'/': _stringBuffer.push_back(u'/'); break;
            case u'b': _stringBuffer.push_back(u'\b'); break;
            case u'f': _stringBuffer.push_back(u'\f'); break;
            case u'n': _stringBuffer.push_back(u'\n'); break;
            case u'r': _stringBuffer.push_back(u'\r'); break;
            case u't': _stringBuffer.push_back(u'\t'); break;
            case u'u':
            {
                char16_t codeUnit = 0;
                if (!readHex4(codeUnit))
                {
                    return false;
                }
                _stringBuffer.push_back(codeUnit);
                break;
            }
            default:
                return fail(syntaxAt(_pos - 2, "Invalid escape \\" + characterText(escape) + "."));
        }
    }

    if (!detail::utf16ToUtf8(_stringBuffer, text))
    {
        return fail(syntaxAt(start, "String with an unpaired surrogate (not valid Unicode)."));
    }
    return checkStringBytes(text, start);
}

bool JsonParser::checkStringBytes(const String& text, Size at)
{
    if (text.size() > _limits.maxStringBytes())
    {
        return fail(Error{ErrorCode::LimitExceeded,
                          "String of " + std::to_string(text.size()) + " bytes over the limit of " +
                              std::to_string(_limits.maxStringBytes()) + ".",
                          static_cast<Int64>(at), String{}, LimitKind::StringBytes, lineOf(at),
                          columnOf(at)});
    }
    return true;
}

bool JsonParser::readHex4(char16_t& value)
{
    if (_text.size() - _pos < 4)
    {
        return fail(syntax("Incomplete \\u escape."));
    }
    UInt32 result = 0;
    for (Size index = 0; index < 4; ++index)
    {
        const char16_t character = _text[_pos++];
        if (!isHexDigit(character))
        {
            return fail(syntaxAt(_pos - 1, "Invalid hex digit in \\u escape."));
        }
        result = (result << 4) | hexValue(character);
    }
    value = static_cast<char16_t>(result);
    return true;
}

// ---------------------------------------------------------------------------- cursor

bool JsonParser::skipWhite()
{
    while (_pos < _text.size())
    {
        const char16_t character = _text[_pos];
        if (character == u' ' || character == u'\t' || character == u'\n' ||
            character == u'\r')
        {
            ++_pos;
            continue;
        }
        if (character == u'/' && _pos + 1 < _text.size() &&
            (_text[_pos + 1] == u'/' || _text[_pos + 1] == u'*'))
        {
            if (!_options.allowComments())
            {
                return fail(syntax("Comments are not allowed (JsonOptions::allowComments)."));
            }
            if (_text[_pos + 1] == u'/')
            {
                while (_pos < _text.size() && _text[_pos] != u'\n')
                {
                    ++_pos;
                }
            }
            else
            {
                const Size start = _pos;
                _pos += 2;
                while (_pos + 1 < _text.size() &&
                       !(_text[_pos] == u'*' && _text[_pos + 1] == u'/'))
                {
                    ++_pos;
                }
                if (_pos + 1 >= _text.size())
                {
                    return fail(syntaxAt(start, "Unterminated comment."));
                }
                _pos += 2;
            }
            continue;
        }
        return true;
    }
    return true;
}

bool JsonParser::parseStringValue(StringView tag, String& text)
{
    if (_pos >= _text.size() || _text[_pos] != u'"')
    {
        return fail(syntax(String{tag} + " must be a string."));
    }
    return parseString(text);
}

bool JsonParser::expectWord(StringView word)
{
    if (_text.size() - _pos < word.size())
    {
        return fail(syntax("Unexpected text; expected " + String{word} + "."));
    }
    for (Size index = 0; index < word.size(); ++index)
    {
        if (_text[_pos + index] != static_cast<char16_t>(static_cast<UInt8>(word[index])))
        {
            return fail(syntax("Unexpected text; expected " + String{word} + "."));
        }
    }
    _pos += word.size();
    return true;
}

bool JsonParser::expect(char16_t character)
{
    if (_pos >= _text.size() || _text[_pos] != character)
    {
        return fail(syntax(_pos >= _text.size()
                               ? "Expected '" + characterText(character) +
                                     "', found the end of the text."
                               : "Expected '" + characterText(character) + "', found '" +
                                     characterText(_text[_pos]) + "'."));
    }
    ++_pos;
    return true;
}

bool JsonParser::tryConsume(char16_t character) noexcept
{
    if (_pos < _text.size() && _text[_pos] == character)
    {
        ++_pos;
        return true;
    }
    return false;
}

bool JsonParser::enter()
{
    ++_depth;
    if (_depth > _limits.maxDepth())
    {
        return fail(error(ErrorCode::LimitExceeded,
                          "Nesting deeper than " + std::to_string(_limits.maxDepth()) + ".",
                          LimitKind::Depth));
    }
    return true;
}

// ---------------------------------------------------------------------------- errors

bool JsonParser::fail(Error error)
{
    if (!_error.has_value())
    {
        _error.emplace(std::move(error));
    }
    return false;
}

Error JsonParser::syntax(String detail) const
{
    return syntaxAt(_pos, std::move(detail));
}

Error JsonParser::syntaxAt(Size at, String detail) const
{
    return Error{ErrorCode::JsonSyntax, std::move(detail), static_cast<Int64>(at), String{},
                 LimitKind::None, lineOf(at), columnOf(at)};
}

Error JsonParser::error(ErrorCode code, String detail, LimitKind limit) const
{
    return Error{code, std::move(detail), static_cast<Int64>(_pos), String{}, limit, lineOf(_pos),
                 columnOf(_pos)};
}

Error JsonParser::rewritten(const Error& error, StringView tag, Size at) const
{
    return Error{error.code(), String{tag} + ": " + String{error.detail()},
                 static_cast<Int64>(at), String{}, error.limit(), lineOf(at), columnOf(at)};
}

Int32 JsonParser::lineOf(Size at) const noexcept
{
    Int32 line = 1;
    for (Size index = 0; index < at && index < _text.size(); ++index)
    {
        if (_text[index] == u'\n')
        {
            ++line;
        }
    }
    return line;
}

Int32 JsonParser::columnOf(Size at) const noexcept
{
    Int32 column = 1;
    const Size bounded = at < _text.size() ? at : _text.size();
    for (Size index = bounded; index > 0; --index)
    {
        if (_text[index - 1] == u'\n')
        {
            break;
        }
        ++column;
    }
    return column;
}

void lineAndColumn(std::u16string_view text, Size at, Int32& line, Int32& column) noexcept
{
    line = 1;
    const Size bounded = at < text.size() ? at : text.size();
    Size lastNewline = 0;
    bool hasNewline = false;
    for (Size index = 0; index < bounded; ++index)
    {
        if (text[index] == u'\n')
        {
            ++line;
            lastNewline = index + 1;
            hasNewline = true;
        }
    }
    column = static_cast<Int32>((hasNewline ? bounded - lastNewline : bounded) + 1);
}

} // namespace

Result<Value> parseJson(StringView utf8, const ReadLimits& limits, const JsonOptions& options)
{
    BINJSON2_ASSERT(limits.isValid());
    BINJSON2_ASSERT(options.isValid());
    BINJSON2_ASSERT(options.types() == nullptr || options.types()->isSealed());

    const UInt64 maximumUnits = limits.maxDecodedBytes();
    const Size maximumSize = maximumUnits > static_cast<UInt64>(std::numeric_limits<Size>::max())
                                 ? std::numeric_limits<Size>::max()
                                 : static_cast<Size>(maximumUnits);

    std::u16string text;
    const detail::Utf8Conversion conversion = detail::utf8ToUtf16(utf8, text, maximumSize);
    switch (conversion.status)
    {
        case detail::Utf8Status::InvalidByte:
        {
            Int32 line = 1;
            Int32 column = 1;
            lineAndColumn(text, text.size(), line, column);
            return std::unexpected(Error{ErrorCode::JsonSyntax,
                                         "Invalid UTF-8 in the JSON text.",
                                         static_cast<Int64>(text.size()), String{},
                                         LimitKind::None, line, column});
        }
        case detail::Utf8Status::UnitLimit:
            return std::unexpected(Error{ErrorCode::LimitExceeded,
                                         "JSON text over the decoded-bytes limit.", 0, String{},
                                         LimitKind::DecodedBytes, 1, 1});
        case detail::Utf8Status::Ok:
            break;
    }

    JsonParser parser{std::u16string_view{text}, limits, options};
    return parser.parseDocument();
}

bool tryParseJson(StringView utf8, Value& value, Error& error, const ReadLimits& limits,
                  const JsonOptions& options)
{
    Result<Value> result = parseJson(utf8, limits, options);
    if (result.has_value())
    {
        value = std::move(*result);
        error = Error{};
        return true;
    }
    value = Value{};
    error = std::move(result.error());
    return false;
}

} // namespace binjson2

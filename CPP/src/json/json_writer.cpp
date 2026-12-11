#include <binjson2/json/json.hpp>

#include <binjson2/dom/array.hpp>
#include <binjson2/dom/block.hpp>
#include <binjson2/dom/extension.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_value.hpp>
#include <binjson2/dom/typed_array.hpp>
#include <binjson2/types/registry.hpp>

#include <dom/tree_ops.hpp>

#include "json_text.hpp"

#include <bit>
#include <cmath>
#include <span>
#include <string>

namespace binjson2 {

namespace {

constexpr char HexDigits[] = "0123456789abcdef";

template <class T>
[[nodiscard]] std::span<const T> checkedView(Result<std::span<const T>> view) noexcept
{
    BINJSON2_ASSERT(view.has_value());
    return view.has_value() ? *view : std::span<const T>{};
}

// Writes one DOM value as JSON text (spec/FORMAT.md, section 13). This is the whole writer:
// scalars, tagged extended types, typed arrays and the raw/known registered-type forms.
class JsonWriter final {
public:
    JsonWriter(String& output, const JsonOptions& options) noexcept
        : _output{output}, _options{options}
    {
    }

    JsonWriter(const JsonWriter&) = delete;
    JsonWriter& operator=(const JsonWriter&) = delete;
    JsonWriter(JsonWriter&&) = delete;
    JsonWriter& operator=(JsonWriter&&) = delete;
    ~JsonWriter() = default;

    void write(const Value& value, Size depth);

private:
    // ------------------------------------------------------------------ dispatch
    void writeArray(const Array& array, Size depth);
    void writeObject(const Object& object, Size depth);
    void writeTypedArray(const TypedArray& array, Size depth);
    void writeStruct(const StructValue& value, Size depth);
    void writeBlock(const Block& value, Size depth);
    void writeExtension(const Extension& value, Size depth);

    // ------------------------------------------------------------------ pieces
    void writeInteger(UInt64 bits, NumberKind kind);
    void writeSingle(Float32 value);
    void writeDouble(Float64 value);
    // A double whose text is known to be one: no $f64 wrapper.
    void writePlainDouble(Float64 value);
    void writeNonFinite(StringView name);
    void writeString(StringView text);
    void writeTimestamp(Int64 milliseconds);
    void writeTypedElement(const TypedArray& array, Size index);
    void writeRecord(const StructLayout& layout, Bytes record, Size depth);
    // {"id":...,("size":...,)("count":...,)"data":"base64"}
    void writeRawFields(Size depth, UInt32 id, Int64 size, Int64 count, Bytes data);

    // {"tag":, the value follows at depth + 1. `tag` includes the leading '$'.
    void openTag(StringView tag, Size depth);
    void closeTag(Size depth);
    // {"tag":<string>}, or the bare string when tagged forms are off.
    void writeTagged(StringView tag, StringView text);
    void newLine(Size depth);

    // The registered struct to show an id with: the one the value carries, or the options'
    // one when its record size matches.
    [[nodiscard]] const RegisteredType* knownStruct(const RegisteredType* attached, UInt32 id,
                                                    Size size) const noexcept;

    String& _output;
    const JsonOptions& _options;
    // Decoded extension payload levels currently open. Each one costs ExtensionDepthCost tree
    // levels, so a chain of extensions is bounded like the C# writer.
    Size _extensionNesting = 0;
};

void JsonWriter::write(const Value& value, Size depth)
{
    switch (value.kind())
    {
        case Value::Kind::Null:
            _output.append("null");
            return;
        case Value::Kind::Bool:
            _output.append(value.bits() != 0 ? "true" : "false");
            return;
        case Value::Kind::Integer:
            writeInteger(value.bits(), value.numberKind());
            return;
        case Value::Kind::Float:
            if (value.numberKind() == NumberKind::Float32)
            {
                writeSingle(std::bit_cast<Float32>(static_cast<UInt32>(value.bits())));
            }
            else
            {
                writeDouble(std::bit_cast<Float64>(value.bits()));
            }
            return;
        case Value::Kind::String:
        {
            const auto text = value.asString();
            BINJSON2_ASSERT(text.has_value());
            if (text.has_value())
            {
                writeString(*text);
            }
            return;
        }
        case Value::Kind::Binary:
        {
            const auto data = value.asBinary();
            BINJSON2_ASSERT(data.has_value());
            if (data.has_value())
            {
                if (_options.taggedExtendedTypes())
                {
                    writeTagged("$bin", detail::encodeBase64(*data));
                }
                else
                {
                    writeString(detail::encodeBase64(*data));
                }
            }
            return;
        }
        case Value::Kind::Guid:
        {
            const auto guid = value.asGuid();
            BINJSON2_ASSERT(guid.has_value());
            if (guid.has_value())
            {
                const String text = detail::formatGuid(*guid);
                if (_options.taggedExtendedTypes())
                {
                    writeTagged("$guid", text);
                }
                else
                {
                    writeString(text);
                }
            }
            return;
        }
        case Value::Kind::Timestamp:
            writeTimestamp(std::bit_cast<Int64>(value.bits()));
            return;
        case Value::Kind::Array:
        {
            const auto array = value.asArray();
            BINJSON2_ASSERT(array.has_value());
            if (array.has_value())
            {
                writeArray(**array, depth);
            }
            return;
        }
        case Value::Kind::Object:
        {
            const auto object = value.asObject();
            BINJSON2_ASSERT(object.has_value());
            if (object.has_value())
            {
                writeObject(**object, depth);
            }
            return;
        }
        case Value::Kind::TypedArray:
        {
            const auto array = value.asTypedArray();
            BINJSON2_ASSERT(array.has_value());
            if (array.has_value())
            {
                writeTypedArray(**array, depth);
            }
            return;
        }
        case Value::Kind::Struct:
        {
            const auto structValue = value.asStruct();
            BINJSON2_ASSERT(structValue.has_value());
            if (structValue.has_value())
            {
                writeStruct(**structValue, depth);
            }
            return;
        }
        case Value::Kind::Block:
        {
            const auto block = value.asBlock();
            BINJSON2_ASSERT(block.has_value());
            if (block.has_value())
            {
                writeBlock(**block, depth);
            }
            return;
        }
        case Value::Kind::Extension:
        {
            const auto extension = value.asExtension();
            BINJSON2_ASSERT(extension.has_value());
            if (extension.has_value())
            {
                writeExtension(**extension, depth);
            }
            return;
        }
    }
}

// ---------------------------------------------------------------------------- typed arrays

void JsonWriter::writeTypedArray(const TypedArray& array, Size depth)
{
    BINJSON2_ASSERT(depth <= detail::MaxTreeDepth);

    const bool tagged = _options.taggedExtendedTypes();
    Size inner = depth;
    if (tagged)
    {
        // {"$arr":{"t":"int","v":[...]}}
        openTag("$arr", depth);
        _output.push_back('{');
        newLine(depth + 2);
        _output.append(_options.indent() > 0 ? "\"t\": " : "\"t\":");
        writeString(elementTypeName(array.elementType()));
        _output.push_back(',');
        newLine(depth + 2);
        _output.append(_options.indent() > 0 ? "\"v\": " : "\"v\":");
        inner = depth + 2;
    }

    if (array.size() == 0)
    {
        _output.append("[]");
    }
    else
    {
        _output.push_back('[');
        for (Size index = 0; index < array.size(); ++index)
        {
            if (index > 0)
            {
                _output.push_back(',');
            }
            newLine(inner + 1);
            writeTypedElement(array, index);
        }
        newLine(inner);
        _output.push_back(']');
    }

    if (tagged)
    {
        newLine(depth + 1);
        _output.push_back('}');
        closeTag(depth);
    }
}

void JsonWriter::writeTypedElement(const TypedArray& array, Size index)
{
    switch (array.elementType())
    {
        case ElementType::Bool:
        {
            const auto values = checkedView(array.boolValues());
            if (index < values.size())
            {
                _output.append(values[index] != 0 ? "true" : "false");
            }
            return;
        }
        case ElementType::Int:
        {
            const auto values = checkedView(array.int64Values());
            if (index < values.size())
            {
                _output.append(std::to_string(values[index]));
            }
            return;
        }
        case ElementType::Float32:
        {
            const auto values = checkedView(array.float32Values());
            if (index < values.size())
            {
                writeSingle(values[index]);
            }
            return;
        }
        case ElementType::Float64:
        {
            const auto values = checkedView(array.float64Values());
            if (index < values.size())
            {
                writePlainDouble(values[index]);
            }
            return;
        }
        case ElementType::String:
        {
            const auto values = checkedView(array.stringValues());
            if (index < values.size())
            {
                writeString(values[index]);
            }
            return;
        }
        case ElementType::Guid:
        {
            const auto values = checkedView(array.guidValues());
            if (index < values.size())
            {
                writeString(detail::formatGuid(values[index]));
            }
            return;
        }
    }
}

// ---------------------------------------------------------------------------- registered types

const RegisteredType* JsonWriter::knownStruct(const RegisteredType* attached, UInt32 id,
                                              Size size) const noexcept
{
    if (attached != nullptr && attached->kind() == RegisteredKind::Struct)
    {
        return attached;
    }
    if (_options.types() != nullptr)
    {
        const RegisteredType* known = _options.types()->findStruct(id);
        if (known != nullptr && known->size() == size)
        {
            return known;
        }
    }
    return nullptr;
}

void JsonWriter::writeStruct(const StructValue& value, Size depth)
{
    BINJSON2_ASSERT(depth <= detail::MaxTreeDepth);

    const RegisteredType* type = knownStruct(value.type(), value.typeId(), value.size());
    if (type == nullptr)
    {
        if (!_options.taggedExtendedTypes())
        {
            writeString(detail::encodeBase64(value.data()));
            return;
        }
        openTag("$struct", depth);
        writeRawFields(depth + 1, value.typeId(), -1, -1, value.data());
        closeTag(depth);
        return;
    }

    if (!_options.taggedExtendedTypes())
    {
        writeRecord(type->layout(), value.data(), depth);
        return;
    }
    const String tag = "$" + String{type->name()};
    openTag(tag, depth);
    writeRecord(type->layout(), value.data(), depth + 1);
    closeTag(depth);
}

void JsonWriter::writeBlock(const Block& value, Size depth)
{
    BINJSON2_ASSERT(depth <= detail::MaxTreeDepth);

    const RegisteredType* type = knownStruct(value.type(), value.typeId(), value.recordSize());
    if (type == nullptr)
    {
        if (!_options.taggedExtendedTypes())
        {
            writeString(detail::encodeBase64(value.data()));
            return;
        }
        // The count is only meaningful when the record size is 0.
        const Int64 count = value.recordSize() == 0 ? static_cast<Int64>(value.count()) : -1;
        openTag("$block", depth);
        writeRawFields(depth + 1, value.typeId(), static_cast<Int64>(value.recordSize()), count,
                       value.data());
        closeTag(depth);
        return;
    }

    const bool tagged = _options.taggedExtendedTypes();
    const Size inner = tagged ? depth + 1 : depth;
    if (tagged)
    {
        const String tag = "$" + String{type->name()} + "[]";
        openTag(tag, depth);
    }

    if (value.count() == 0)
    {
        _output.append("[]");
    }
    else
    {
        _output.push_back('[');
        for (Size index = 0; index < value.count(); ++index)
        {
            if (index > 0)
            {
                _output.push_back(',');
            }
            newLine(inner + 1);
            writeRecord(type->layout(), value.record(index), inner + 1);
        }
        newLine(inner);
        _output.push_back(']');
    }

    if (tagged)
    {
        closeTag(depth);
    }
}

void JsonWriter::writeExtension(const Extension& value, Size depth)
{
    BINJSON2_ASSERT(depth <= detail::MaxTreeDepth);

    const RegisteredType* type = value.type();
    if (type == nullptr || type->kind() != RegisteredKind::Extension)
    {
        type = _options.types() != nullptr ? _options.types()->findExtension(value.typeId())
                                           : nullptr;
    }
    const bool tagged = _options.taggedExtendedTypes();
    if (type != nullptr)
    {
        if (type->payloadIsValue())
        {
            // A converter payload is shown as the bare value it decodes to (section 13). A
            // payload that is not a value falls back to the raw $ext form, like the C# writer.
            const Result<Value> payload = value.payloadAsValue();
            if (payload)
            {
                // One payload level costs ExtensionDepthCost tree levels (the C# CheckDepth).
                // The counter is restored below on every normal exit; a failed allocation
                // aborts the whole serialization, so no observer sees it.
                ++_extensionNesting;
                BINJSON2_ASSERT(depth + detail::ExtensionDepthCost * _extensionNesting <=
                                detail::MaxTreeDepth);

                if (tagged)
                {
                    const String tag = "$" + String{type->name()};
                    openTag(tag, depth);
                }
                write(*payload, tagged ? depth + 1 : depth);
                if (tagged)
                {
                    closeTag(depth);
                }
                --_extensionNesting;
                return;
            }
        }
        else
        {
            if (tagged)
            {
                const String tag = "$" + String{type->name()};
                openTag(tag, depth);
            }
            writeTagged("$bin", detail::encodeBase64(value.payload()));
            if (tagged)
            {
                closeTag(depth);
            }
            return;
        }
    }

    if (!tagged)
    {
        writeString(detail::encodeBase64(value.payload()));
        return;
    }
    openTag("$ext", depth);
    writeRawFields(depth + 1, value.typeId(), -1, -1, value.payload());
    closeTag(depth);
}

void JsonWriter::writeRecord(const StructLayout& layout, Bytes record, Size depth)
{
    _output.push_back('{');
    for (Size index = 0; index < layout.fieldCount(); ++index)
    {
        if (index > 0)
        {
            _output.push_back(',');
        }
        newLine(depth + 1);
        writeString(layout.field(index).name);
        _output.append(_options.indent() > 0 ? ": " : ":");
        const FieldValue field = layout.getField(record, index);
        switch (field.kind())
        {
            case FieldValue::Kind::Bool:
                _output.append(field.asBool() ? "true" : "false");
                break;
            case FieldValue::Kind::Int64:
            {
                Int64 integer = 0;
                if (field.tryGetInt64(integer))
                {
                    _output.append(std::to_string(integer));
                }
                break;
            }
            case FieldValue::Kind::UInt64:
            {
                UInt64 integer = 0;
                if (field.tryGetUInt64(integer))
                {
                    _output.append(std::to_string(integer));
                }
                break;
            }
            case FieldValue::Kind::Float32:
            {
                Float32 number = 0;
                if (field.tryGetFloat32(number))
                {
                    writeSingle(number);
                }
                break;
            }
            case FieldValue::Kind::Float64:
            {
                Float64 number = 0;
                if (field.tryGetFloat64(number))
                {
                    writePlainDouble(number);
                }
                break;
            }
        }
    }
    newLine(depth);
    _output.push_back('}');
}

void JsonWriter::writeRawFields(Size depth, UInt32 id, Int64 size, Int64 count, Bytes data)
{
    const char* colon = _options.indent() > 0 ? ": " : ":";
    _output.push_back('{');
    newLine(depth + 1);
    _output.append("\"id\"");
    _output.append(colon);
    _output.append(std::to_string(id));
    if (size >= 0)
    {
        _output.push_back(',');
        newLine(depth + 1);
        _output.append("\"size\"");
        _output.append(colon);
        _output.append(std::to_string(size));
    }
    if (count >= 0)
    {
        _output.push_back(',');
        newLine(depth + 1);
        _output.append("\"count\"");
        _output.append(colon);
        _output.append(std::to_string(count));
    }
    _output.push_back(',');
    newLine(depth + 1);
    _output.append("\"data\"");
    _output.append(colon);
    writeString(detail::encodeBase64(data));
    newLine(depth);
    _output.push_back('}');
}

// ---------------------------------------------------------------------------- containers

void JsonWriter::writeArray(const Array& array, Size depth)
{
    BINJSON2_ASSERT(depth <= detail::MaxTreeDepth);
    if (array.empty())
    {
        _output.append("[]");
        return;
    }
    _output.push_back('[');
    for (Size index = 0; index < array.size(); ++index)
    {
        if (index > 0)
        {
            _output.push_back(',');
        }
        newLine(depth + 1);
        write(array.at(index), depth + 1);
    }
    newLine(depth);
    _output.push_back(']');
}

void JsonWriter::writeObject(const Object& object, Size depth)
{
    BINJSON2_ASSERT(depth <= detail::MaxTreeDepth);
    if (object.empty())
    {
        _output.append("{}");
        return;
    }
    _output.push_back('{');
    for (Size index = 0; index < object.size(); ++index)
    {
        if (index > 0)
        {
            _output.push_back(',');
        }
        newLine(depth + 1);
        const StringView key = object.keyAt(index);
        // A real key starting with '$' gets one more, so it is never taken for a tagged form.
        if (!key.empty() && key.front() == '$')
        {
            String escaped;
            escaped.reserve(key.size() + 1);
            escaped.push_back('$');
            escaped.append(key);
            writeString(escaped);
        }
        else
        {
            writeString(key);
        }
        _output.append(_options.indent() > 0 ? ": " : ":");
        write(object.valueAt(index), depth + 1);
    }
    newLine(depth);
    _output.push_back('}');
}

// ---------------------------------------------------------------------------- scalars

void JsonWriter::writeInteger(UInt64 bits, NumberKind kind)
{
    if (kind == NumberKind::UInt64)
    {
        _output.append(std::to_string(bits));
    }
    else
    {
        _output.append(std::to_string(std::bit_cast<Int64>(bits)));
    }
}

void JsonWriter::writeSingle(Float32 value)
{
    if (!std::isfinite(value))
    {
        writeNonFinite(std::isnan(value) ? "NaN" : value > 0 ? "Infinity" : "-Infinity");
        return;
    }
    _output.append(detail::formatFloat32(value));
}

void JsonWriter::writePlainDouble(Float64 value)
{
    if (!std::isfinite(value))
    {
        writeNonFinite(std::isnan(value) ? "NaN" : value > 0 ? "Infinity" : "-Infinity");
        return;
    }
    _output.append(detail::formatFloat64(value));
}

void JsonWriter::writeDouble(Float64 value)
{
    if (!std::isfinite(value))
    {
        writeNonFinite(std::isnan(value) ? "NaN" : value > 0 ? "Infinity" : "-Infinity");
        return;
    }
    const String text = detail::formatFloat64(value);
    if (_options.taggedExtendedTypes() && detail::readsAsFloat32(value))
    {
        // The text alone would be read back as a 32-bit float.
        _output.append(_options.indent() > 0 ? "{\"$f64\": " : "{\"$f64\":");
        _output.append(text);
        _output.push_back('}');
        return;
    }
    _output.append(text);
}

void JsonWriter::writeNonFinite(StringView name)
{
    switch (_options.nonFinite())
    {
        case NonFinite::AsString:
            writeString(name);
            return;
        case NonFinite::AsNull:
            _output.append("null");
            return;
        case NonFinite::Throw:
            break;
    }
    // C# InvalidOperationException: a programmer error, not a data error (ADR 0005).
    BINJSON2_ASSERT(false);
}

void JsonWriter::writeTimestamp(Int64 milliseconds)
{
    if (detail::fitsDateTime(milliseconds))
    {
        writeTagged("$time", detail::formatTimestampText(milliseconds));
        return;
    }
    // Outside .NET DateTime: milliseconds as a number.
    if (!_options.taggedExtendedTypes())
    {
        _output.append(std::to_string(milliseconds));
        return;
    }
    _output.append(_options.indent() > 0 ? "{\"$time\": " : "{\"$time\":");
    _output.append(std::to_string(milliseconds));
    _output.push_back('}');
}

void JsonWriter::writeString(StringView text)
{
    _output.push_back('"');
    Size run = 0;
    for (Size index = 0; index < text.size(); ++index)
    {
        const char character = text[index];
        StringView escape;
        switch (character)
        {
            case '"': escape = "\\\""; break;
            case '\\': escape = "\\\\"; break;
            case '\n': escape = "\\n"; break;
            case '\r': escape = "\\r"; break;
            case '\t': escape = "\\t"; break;
            case '\b': escape = "\\b"; break;
            case '\f': escape = "\\f"; break;
            default:
            {
                const auto value = static_cast<UInt8>(character);
                if (value >= 0x20)
                {
                    continue;
                }
                if (index > run)
                {
                    _output.append(text.data() + run, index - run);
                }
                _output.append("\\u00");
                _output.push_back(HexDigits[value >> 4]);
                _output.push_back(HexDigits[value & 0x0F]);
                run = index + 1;
                continue;
            }
        }
        if (index > run)
        {
            _output.append(text.data() + run, index - run);
        }
        _output.append(escape);
        run = index + 1;
    }
    if (run < text.size())
    {
        _output.append(text.data() + run, text.size() - run);
    }
    _output.push_back('"');
}

// ---------------------------------------------------------------------------- layout helpers

void JsonWriter::openTag(StringView tag, Size depth)
{
    _output.push_back('{');
    newLine(depth + 1);
    writeString(tag);
    _output.append(_options.indent() > 0 ? ": " : ":");
}

void JsonWriter::closeTag(Size depth)
{
    newLine(depth);
    _output.push_back('}');
}

void JsonWriter::writeTagged(StringView tag, StringView text)
{
    if (!_options.taggedExtendedTypes())
    {
        writeString(text);
        return;
    }
    _output.append("{\"");
    _output.append(tag);
    _output.append(_options.indent() > 0 ? "\": " : "\":");
    writeString(text);
    _output.push_back('}');
}

void JsonWriter::newLine(Size depth)
{
    if (_options.indent() == 0)
    {
        return;
    }
    _output.push_back('\n');
    _output.append(depth * _options.indent(), ' ');
}

} // namespace

String serializeJson(const Value& value, const JsonOptions& options)
{
    BINJSON2_ASSERT(options.isValid());
    String output;
    output.reserve(64);
    JsonWriter writer{output, options};
    writer.write(value, 0);
    return output;
}

} // namespace binjson2

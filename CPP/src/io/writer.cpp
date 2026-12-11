#include <binjson2/io/writer.hpp>
#include <binjson2/dom/typed_array.hpp>
#include <binjson2/types/registry.hpp>

#include <internal/little_endian.hpp>
#include <internal/tags.hpp>
#include <internal/text_hash.hpp>
#include <internal/utf8.hpp>
#include <internal/varint.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <limits>
#include <utility>

namespace binjson2 {

namespace {

constexpr Int64 MaxFixInt = 63;
constexpr Int64 MinFixNeg = -32;
constexpr Size MaxFixStrBytes = 31;
constexpr Size MaxFixContainerCount = 15;

// One tag byte plus a five-byte varint reserved for a container whose count is unknown until
// it closes (spec/FORMAT.md, section 12.1). The reserved bytes are placeholders: the tag is
// rewritten and the varint is written over them before the tail is moved back.
constexpr Size ReservedHeaderBytes = 6;
constexpr Size ReservedVarintBytes = 5;
constexpr UInt64 ReservedCountLimit = UInt64{1} << (ReservedVarintBytes * 7);
constexpr Byte ReservedContinuation = 0x80;
constexpr Byte ReservedLast = 0x00;

// Integral float32s compact to tag 07 only inside (-2^24, 2^24), excluding -0.
constexpr Float32 CompactFloatLimit = 16777216.0f;
constexpr UInt32 NegativeZeroFloat32Bits = 0x80000000u;

// Guid payload size (spec/FORMAT.md, section 8).
constexpr Size GuidBytes = 16;

constexpr Size Npos = static_cast<Size>(-1);

// writeString()/key() take UTF-8. Only the debug assertion calls this; release builds have
// no other reference, hence maybe-unused.
[[maybe_unused]] bool isValidText(StringView text) noexcept
{
    return detail::isValidUtf8(
        Bytes{reinterpret_cast<const Byte*>(text.data()), text.size()});
}

// Typed-array Int data is one zigzag varint per element and must consume exactly the declared
// byte length (spec/FORMAT.md, section 6). Called from a debug assertion, hence maybe-unused.
[[maybe_unused]] bool consumesIntData(Bytes data, Size count) noexcept
{
    Size position = 0;
    for (Size index = 0; index < count; ++index)
    {
        UInt64 value = 0;
        if (detail::tryReadVarint(data, position, value) != detail::VarintStatus::Ok)
        {
            return false;
        }
    }
    return position == data.size();
}

// Typed-array String data is one length-prefixed UTF-8 string per element and must consume
// exactly the declared byte length. Called from a debug assertion, hence maybe-unused.
[[maybe_unused]] bool consumesStringData(Bytes data, Size count) noexcept
{
    Size position = 0;
    for (Size index = 0; index < count; ++index)
    {
        UInt64 length = 0;
        if (detail::tryReadVarint(data, position, length) != detail::VarintStatus::Ok)
        {
            return false;
        }
        if (length > data.size() - position)
        {
            return false;
        }
        position += static_cast<Size>(length);
    }
    return position == data.size();
}

// A known struct's raw record must be exactly its layout size (the C# CheckKnownSize). An
// unknown id and an extension id are opaque and keep whatever size they carry. Misuse is a
// caller error, not a data error (ADR 0005, section 8), so this asserts. The rule itself lives
// in TypeRegistry::acceptsRecordSize so the writer and the tools cannot disagree.
[[maybe_unused]] void checkKnownRecordSize([[maybe_unused]] const WriterOptions& options,
                                           [[maybe_unused]] UInt32 typeId,
                                           [[maybe_unused]] Size size) noexcept
{
    const TypeRegistry* types = options.types();
    if (types != nullptr)
    {
        BINJSON2_ASSERT(types->acceptsRecordSize(typeId, size));
    }
}

// Slots are a power-of-two open-addressing table; the stored value is the table index + 1.
void placeSlot(const std::vector<String>& texts, std::vector<UInt32>& slots, Size index) noexcept
{
    const Size mask = slots.size() - 1;
    Size slot = static_cast<Size>(detail::textHash(texts[index])) & mask;
    while (slots[slot] != 0)
    {
        slot = (slot + 1) & mask;
    }
    slots[slot] = static_cast<UInt32>(index + 1);
}

[[nodiscard]] Size findInTable(const std::vector<String>& texts,
                               const std::vector<UInt32>& slots, StringView text) noexcept
{
    if (slots.empty())
    {
        return Npos;
    }

    const Size mask = slots.size() - 1;
    Size slot = static_cast<Size>(detail::textHash(text)) & mask;
    while (true)
    {
        const UInt32 entry = slots[slot];
        if (entry == 0)
        {
            return Npos;
        }
        const Size index = static_cast<Size>(entry - 1);
        if (StringView{texts[index]} == text)
        {
            return index;
        }
        slot = (slot + 1) & mask;
    }
}

// Appends a copy of text to the table and returns its index. The table owns the text because a
// StringView argument is only valid for the duration of the write call; a repeated key or
// interned string is then a lookup, not a copy.
[[nodiscard]] Size addToTable(std::vector<String>& texts, std::vector<UInt32>& slots,
                              StringView text)
{
    BINJSON2_ASSERT(texts.size() + 1 < static_cast<Size>(std::numeric_limits<UInt32>::max()));
    texts.emplace_back(text);
    const Size index = texts.size() - 1;

    if (slots.empty() || texts.size() * 2 > slots.size())
    {
        const Size capacity = slots.empty() ? 16 : slots.size() * 2;
        slots.assign(capacity, 0);
        for (Size existing = 0; existing < texts.size(); ++existing)
        {
            placeSlot(texts, slots, existing);
        }
    }
    else
    {
        placeSlot(texts, slots, index);
    }
    return index;
}

// ---- typed-array element packing (section 6). The raw writer takes the already-encoded
// element stream, so the packing lives here and nowhere else; the DOM writer and the span
// overloads below both go through these helpers and then through writeTypedArrayRaw.

void appendVarint(ByteVector& out, UInt64 value)
{
    const Size size = detail::varintSize(value);
    const Size start = out.size();
    out.resize(start + size);
    detail::writeVarint(MutableBytes{out.data() + start, size}, value);
}

void appendBytes(ByteVector& out, Bytes data)
{
    out.insert(out.end(), data.begin(), data.end());
}

// Element i is bit i mod 8 of byte i / 8; unused high bits stay zero. bool and UInt8 both
// convert to a truth test, so the DOM's stored-byte view and a bool span share one packer.
template <class T>
[[nodiscard]] ByteVector packBoolBits(std::span<const T> values)
{
    BINJSON2_ASSERT(typedArrayLengthFits((values.size() + 7) / 8));
    ByteVector packed((values.size() + 7) / 8, 0);
    for (Size index = 0; index < values.size(); ++index)
    {
        if (values[index] != 0)
        {
            packed[index >> 3] |= static_cast<Byte>(1u << (index & 7));
        }
    }
    return packed;
}

template <class T>
[[nodiscard]] ByteVector encodeIntElements(std::span<const T> values)
{
    ByteVector data;
    data.reserve(values.size());
    for (const T value : values)
    {
        appendVarint(data, detail::zigzag(static_cast<Int64>(value)));
    }
    BINJSON2_ASSERT(typedArrayLengthFits(data.size()));
    return data;
}

[[nodiscard]] ByteVector encodeFloat32Elements(std::span<const Float32> values)
{
    BINJSON2_ASSERT(typedArrayLengthFits(static_cast<UInt64>(values.size()) * 4));
    ByteVector data;
    data.reserve(values.size() * 4);
    for (const Float32 value : values)
    {
        detail::appendLittleEndian(data, std::bit_cast<UInt32>(value), 4);
    }
    return data;
}

[[nodiscard]] ByteVector encodeFloat64Elements(std::span<const Float64> values)
{
    BINJSON2_ASSERT(typedArrayLengthFits(static_cast<UInt64>(values.size()) * 8));
    ByteVector data;
    data.reserve(values.size() * 8);
    for (const Float64 value : values)
    {
        detail::appendLittleEndian(data, std::bit_cast<UInt64>(value), 8);
    }
    return data;
}

// String and StringView both expose data()/size(); the caller has checked UTF-8.
template <class T>
[[nodiscard]] ByteVector encodeStringElements(std::span<const T> values)
{
    ByteVector data;
    for (const T& value : values)
    {
        appendVarint(data, value.size());
        if (!value.empty())
        {
            appendBytes(data, Bytes{reinterpret_cast<const Byte*>(value.data()), value.size()});
        }
    }
    BINJSON2_ASSERT(typedArrayLengthFits(data.size()));
    return data;
}

[[nodiscard]] ByteVector encodeGuidElements(std::span<const Guid> values)
{
    BINJSON2_ASSERT(typedArrayLengthFits(static_cast<UInt64>(values.size()) * Guid::ByteCount));
    ByteVector data;
    data.reserve(values.size() * Guid::ByteCount);
    for (const Guid& value : values)
    {
        const auto bytes = value.bytes();
        appendBytes(data, Bytes{bytes.data(), bytes.size()});
    }
    return data;
}

} // namespace

Writer::Writer(WriterOptions options) : _options{options}
{
    BINJSON2_ASSERT(_options.isValid());
    _buffer.reserve(_options.initialCapacity());
    _frames.reserve(8);
}

// ---------------------------------------------------------------------------- scalars

void Writer::writeNull()
{
    beforeValue();
    appendByte(TagNull);
    afterValue();
}

void Writer::writeBool(bool value)
{
    beforeValue();
    appendByte(value ? TagTrue : TagFalse);
    afterValue();
}

void Writer::writeInt64(Int64 value)
{
    beforeValue();
    writeIntegerBody(value);
    afterValue();
}

void Writer::writeUInt64(UInt64 value)
{
    if (value <= static_cast<UInt64>(std::numeric_limits<Int64>::max()))
    {
        writeInt64(static_cast<Int64>(value));
        return;
    }

    beforeValue();
    appendByte(TagUIntBig);
    appendVarint(value);
    afterValue();
}

void Writer::writeFloat32(Float32 value)
{
    beforeValue();
    if (_options.compactIntegralFloats() && value > -CompactFloatLimit &&
        value < CompactFloatLimit)
    {
        const Int32 integral = static_cast<Int32>(value);
        if (static_cast<Float32>(integral) == value &&
            std::bit_cast<UInt32>(value) != NegativeZeroFloat32Bits)
        {
            appendByte(TagFloat32Integral);
            appendVarint(detail::zigzag(static_cast<Int64>(integral)));
            afterValue();
            return;
        }
    }

    appendByte(TagFloat32);
    appendLittleEndian(static_cast<UInt64>(std::bit_cast<UInt32>(value)), 4);
    afterValue();
}

void Writer::writeFloat64(Float64 value)
{
    beforeValue();
    appendByte(TagFloat64);
    appendLittleEndian(std::bit_cast<UInt64>(value), 8);
    afterValue();
}

void Writer::writeString(StringView text)
{
    BINJSON2_ASSERT(isValidText(text));
    const Size byteCount = text.size();

    beforeValue();
    const bool internable = _options.internStrings() &&
                            byteCount >= static_cast<UInt64>(_options.internMinBytes()) &&
                            byteCount <= static_cast<UInt64>(_options.internMaxBytes());
    if (internable)
    {
        const Size index = findInTable(_strings, _stringSlots, text);
        if (index != Npos)
        {
            appendByte(TagStringRef);
            appendVarint(index);
        }
        else
        {
            (void)addToTable(_strings, _stringSlots, text);
            writeText(TagStringDef, text, byteCount);
        }
    }
    else if (byteCount <= MaxFixStrBytes)
    {
        appendByte(static_cast<Byte>(TagFixStrFirst + byteCount));
        appendBytes(Bytes{reinterpret_cast<const Byte*>(text.data()), byteCount});
    }
    else
    {
        writeText(TagString, text, byteCount);
    }
    afterValue();
}

void Writer::writeBinary(Bytes data)
{
    beforeValue();
    appendByte(TagBinary);
    appendVarint(data.size());
    appendBytes(data);
    afterValue();
}

void Writer::writeGuid(Bytes bytes)
{
    BINJSON2_ASSERT(bytes.size() == GuidBytes);
    beforeValue();
    appendByte(TagGuid);
    appendBytes(bytes);
    afterValue();
}

void Writer::writeTimestamp(Int64 unixMilliseconds)
{
    beforeValue();
    appendByte(TagTimestamp);
    appendVarint(detail::zigzag(unixMilliseconds));
    afterValue();
}

// ---------------------------------------------------------------------------- typed arrays

void Writer::writeTypedArrayRaw(ElementType elementType, Size count, Bytes data)
{
    // The C# CheckedLength bound: the caller (or the packer above) must not build a typed array
    // of more than INT32_MAX - 64 element bytes. A caller error, not a data error.
    BINJSON2_ASSERT(typedArrayLengthFits(data.size()));
    switch (elementType)
    {
        case ElementType::Bool:
        {
            BINJSON2_ASSERT(data.size() == (count + 7) / 8);
            // Unused high bits MUST be 0 (spec/FORMAT.md, section 6).
            if (count % 8 != 0 && !data.empty())
            {
                BINJSON2_ASSERT((data.back() >> (count % 8)) == 0);
            }
            break;
        }
        case ElementType::Float32:
            BINJSON2_ASSERT(count <= std::numeric_limits<Size>::max() / 4);
            BINJSON2_ASSERT(data.size() == count * 4);
            break;
        case ElementType::Float64:
            BINJSON2_ASSERT(count <= std::numeric_limits<Size>::max() / 8);
            BINJSON2_ASSERT(data.size() == count * 8);
            break;
        case ElementType::Guid:
            BINJSON2_ASSERT(count <= std::numeric_limits<Size>::max() / GuidBytes);
            BINJSON2_ASSERT(data.size() == count * GuidBytes);
            break;
        case ElementType::Int:
            BINJSON2_ASSERT(consumesIntData(data, count));
            break;
        case ElementType::String:
            BINJSON2_ASSERT(consumesStringData(data, count));
            break;
    }

    beforeValue();
    appendByte(TagTypedArray);
    appendByte(static_cast<Byte>(elementType));
    appendVarint(count);
    appendVarint(data.size());
    appendBytes(data);
    afterValue();
}

void Writer::writeBoolArray(Bytes packedBits, Size count)
{
    BINJSON2_ASSERT(packedBits.size() == (count + 7) / 8);
    writeTypedArrayRaw(ElementType::Bool, count, packedBits);
}

void Writer::writeArray(std::span<const bool> values)
{
    const ByteVector packed = packBoolBits(values);
    writeBoolArray(Bytes{packed.data(), packed.size()}, values.size());
}

void Writer::writeArray(std::span<const Int32> values)
{
    const ByteVector data = encodeIntElements(values);
    writeTypedArrayRaw(ElementType::Int, values.size(), Bytes{data.data(), data.size()});
}

void Writer::writeArray(std::span<const Int64> values)
{
    const ByteVector data = encodeIntElements(values);
    writeTypedArrayRaw(ElementType::Int, values.size(), Bytes{data.data(), data.size()});
}

void Writer::writeArray(std::span<const Float32> values)
{
    const ByteVector data = encodeFloat32Elements(values);
    writeTypedArrayRaw(ElementType::Float32, values.size(), Bytes{data.data(), data.size()});
}

void Writer::writeArray(std::span<const Float64> values)
{
    const ByteVector data = encodeFloat64Elements(values);
    writeTypedArrayRaw(ElementType::Float64, values.size(), Bytes{data.data(), data.size()});
}

void Writer::writeArray(std::span<const StringView> values)
{
    // The writer's writeString contract: text is UTF-8. An empty string is valid; there is no
    // null element to reject because a StringView cannot be null (size 0 is the empty string).
    BINJSON2_ASSERT(std::all_of(values.begin(), values.end(),
                                [](StringView value) noexcept { return isValidText(value); }));
    const ByteVector data = encodeStringElements(values);
    writeTypedArrayRaw(ElementType::String, values.size(), Bytes{data.data(), data.size()});
}

void Writer::writeArray(std::span<const Guid> values)
{
    const ByteVector data = encodeGuidElements(values);
    writeTypedArrayRaw(ElementType::Guid, values.size(), Bytes{data.data(), data.size()});
}

void Writer::writeTypedArray(const TypedArray& array)
{
    const Size count = array.size();
    switch (array.elementType())
    {
        case ElementType::Bool:
        {
            const Result<std::span<const UInt8>> values = array.boolValues();
            BINJSON2_ASSERT(values.has_value());
            const ByteVector packed = packBoolBits(*values);
            writeBoolArray(Bytes{packed.data(), packed.size()}, count);
            return;
        }
        case ElementType::Int:
        {
            const Result<std::span<const Int64>> values = array.int64Values();
            BINJSON2_ASSERT(values.has_value());
            writeArray(*values);
            return;
        }
        case ElementType::Float32:
        {
            const Result<std::span<const Float32>> values = array.float32Values();
            BINJSON2_ASSERT(values.has_value());
            writeArray(*values);
            return;
        }
        case ElementType::Float64:
        {
            const Result<std::span<const Float64>> values = array.float64Values();
            BINJSON2_ASSERT(values.has_value());
            writeArray(*values);
            return;
        }
        case ElementType::String:
        {
            const Result<std::span<const String>> values = array.stringValues();
            BINJSON2_ASSERT(values.has_value());
            BINJSON2_ASSERT(std::all_of(values->begin(), values->end(),
                                        [](const String& value) noexcept {
                                            return isValidText(StringView{value});
                                        }));
            const ByteVector data = encodeStringElements(*values);
            writeTypedArrayRaw(ElementType::String, count, Bytes{data.data(), data.size()});
            return;
        }
        case ElementType::Guid:
        {
            const Result<std::span<const Guid>> values = array.guidValues();
            BINJSON2_ASSERT(values.has_value());
            writeArray(*values);
            return;
        }
    }
}

// ---------------------------------------------------------------------------- registered types

void Writer::writeStructRaw(UInt32 typeId, Bytes record)
{
    BINJSON2_ASSERT(typeId != 0 && typeId <= TypeRegistry::MaxId);
    checkKnownRecordSize(_options, typeId, record.size());
    beforeValue();
    appendByte(TagStruct);
    appendVarint(typeId);
    appendVarint(record.size());
    appendBytes(record);
    afterValue();
}

void Writer::writeBlockRaw(UInt32 typeId, UInt32 recordSize, Size count, Bytes data)
{
    BINJSON2_ASSERT(typeId != 0 && typeId <= TypeRegistry::MaxId);
    // Overflow-safe: a zero record size allows any count but no bytes, otherwise the data must
    // hold exactly count records.
    BINJSON2_ASSERT(recordSize == 0
                        ? data.empty()
                        : (data.size() % recordSize == 0 && data.size() / recordSize == count));

    checkKnownRecordSize(_options, typeId, recordSize);

    beforeValue();
    appendByte(TagBlock);
    appendVarint(typeId);
    appendVarint(recordSize);
    appendVarint(count);
    appendBytes(data);
    afterValue();
}

void Writer::writeExtensionRaw(UInt32 typeId, Bytes payload)
{
    BINJSON2_ASSERT(typeId != 0 && typeId <= TypeRegistry::MaxId);
    beforeValue();
    appendByte(TagExtension);
    appendVarint(typeId);
    appendVarint(payload.size());
    appendBytes(payload);
    afterValue();
}

// ---------------------------------------------------------------------------- containers

void Writer::beginArray(Size count)
{
    beginContainer(false, true, count);
}

void Writer::beginArray()
{
    beginContainer(false, false, 0);
}

void Writer::endArray()
{
    endContainer(false);
}

void Writer::beginObject(Size count)
{
    beginContainer(true, true, count);
}

void Writer::beginObject()
{
    beginContainer(true, false, 0);
}

void Writer::key(StringView keyText)
{
    BINJSON2_ASSERT(!_frames.empty() && _frames.back().isObject);
    BINJSON2_ASSERT(isValidText(keyText));

    Frame& frame = _frames.back();
    BINJSON2_ASSERT(frame.expectingKey);
    BINJSON2_ASSERT(!frame.hasKnownCount || frame.written < frame.declared);

    Size index = findInTable(_keys, _keySlots, keyText);
    if (index == Npos)
    {
        index = addToTable(_keys, _keySlots, keyText);
        const Size byteCount = keyText.size();
        appendVarint((static_cast<UInt64>(byteCount) << 1) | 1);
        appendBytes(Bytes{reinterpret_cast<const Byte*>(keyText.data()), byteCount});
    }
    else
    {
        appendVarint(static_cast<UInt64>(index) << 1);
    }

    // A key may appear only once per object. The stack checks the innermost object, so a
    // nested object that used the key first does not mask the outer duplicate.
    BINJSON2_ASSERT(index <= static_cast<Size>(std::numeric_limits<UInt32>::max() - 1));
    BINJSON2_ASSERT(_keySets.add(static_cast<UInt32>(index)));
    frame.expectingKey = false;
}

void Writer::endObject()
{
    endContainer(true);
}

void Writer::beginContainer(bool isObject, bool hasKnownCount, Size count)
{
    beforeValue();
    BINJSON2_ASSERT(_frames.size() < _options.maxDepth());

    Frame frame;
    frame.isObject = isObject;
    frame.hasKnownCount = hasKnownCount;
    frame.declared = count;
    frame.headerPos = _buffer.size();
    frame.expectingKey = isObject;

    if (hasKnownCount)
    {
        writeContainerHeader(isObject, count);
    }
    else
    {
        // Reserve the tag and a five-byte varint; the content follows and is moved back when
        // the count is known (spec/FORMAT.md, section 12.1).
        appendByte(isObject ? TagFixObjectFirst : TagFixArrayFirst);
        appendByte(ReservedContinuation);
        appendByte(ReservedContinuation);
        appendByte(ReservedContinuation);
        appendByte(ReservedContinuation);
        appendByte(ReservedLast);
    }

    _frames.push_back(frame);
    if (isObject)
    {
        // The new object is the innermost one from now on; its key set starts empty.
        _keySets.push();
    }
}

void Writer::endContainer(bool isObject)
{
    BINJSON2_ASSERT(!_frames.empty());
    BINJSON2_ASSERT(_frames.back().isObject == isObject);

    const Frame frame = _frames.back();
    if (isObject)
    {
        BINJSON2_ASSERT(frame.expectingKey);
    }
    if (frame.hasKnownCount)
    {
        BINJSON2_ASSERT(frame.written == frame.declared);
    }
    else
    {
        patchUnknownCount(frame, isObject);
    }

    if (isObject)
    {
        _keySets.pop();
    }
    _frames.pop_back();
    afterValue();
}

void Writer::writeContainerHeader(bool isObject, Size count)
{
    if (count <= MaxFixContainerCount)
    {
        appendByte(static_cast<Byte>((isObject ? TagFixObjectFirst : TagFixArrayFirst) + count));
        return;
    }

    appendByte(isObject ? TagObject : TagArray);
    appendVarint(count);
}

void Writer::patchUnknownCount(const Frame& frame, bool isObject)
{
    const Size count = frame.written;
    const Size position = frame.headerPos;
    // One tag plus five varint bytes can encode 35 bits; no real document reaches that and
    // the reference writer has the same bound.
    BINJSON2_ASSERT(static_cast<UInt64>(count) < ReservedCountLimit);

    Size headerSize = 1;
    if (count <= MaxFixContainerCount)
    {
        _buffer[position] =
            static_cast<Byte>((isObject ? TagFixObjectFirst : TagFixArrayFirst) + count);
    }
    else
    {
        _buffer[position] = isObject ? TagObject : TagArray;
        headerSize +=
            detail::writeVarint(MutableBytes{_buffer.data() + position + 1, ReservedVarintBytes},
                                static_cast<UInt64>(count));
    }

    // Move the content back so the final bytes are canonical (spec/FORMAT.md, section 12.1).
    const auto begin = static_cast<std::ptrdiff_t>(position);
    _buffer.erase(_buffer.begin() + begin + static_cast<std::ptrdiff_t>(headerSize),
                  _buffer.begin() + begin + static_cast<std::ptrdiff_t>(ReservedHeaderBytes));
}

// ---------------------------------------------------------------------------- state

Bytes Writer::writtenBytes() const noexcept
{
    return Bytes{_buffer.data(), _buffer.size()};
}

ByteVector Writer::takeBytes()
{
    BINJSON2_ASSERT(isComplete());
    ByteVector result = std::move(_buffer);
    reset();
    return result;
}

void Writer::reset() noexcept
{
    _buffer.clear();
    _keys.clear();
    _strings.clear();
    std::fill(_keySlots.begin(), _keySlots.end(), 0);
    std::fill(_stringSlots.begin(), _stringSlots.end(), 0);
    _keySets.reset();
    _frames.clear();
    _rootWritten = false;
}

// ---------------------------------------------------------------------------- internals

void Writer::beforeValue()
{
    if (_frames.empty())
    {
        // A BinJson 2 value has a single root; takeBytes()/reset() start another one.
        BINJSON2_ASSERT(!_rootWritten);
        return;
    }

    const Frame& frame = _frames.back();
    if (frame.isObject)
    {
        // Inside an object every value needs a key() first.
        BINJSON2_ASSERT(!frame.expectingKey);
    }
    else
    {
        // The array already has the elements it declared.
        BINJSON2_ASSERT(!frame.hasKnownCount || frame.written < frame.declared);
    }
}

void Writer::afterValue()
{
    if (_frames.empty())
    {
        _rootWritten = true;
        return;
    }

    Frame& frame = _frames.back();
    ++frame.written;
    if (frame.isObject)
    {
        frame.expectingKey = true;
    }
}

void Writer::writeIntegerBody(Int64 value)
{
    if (value >= 0 && value <= MaxFixInt)
    {
        appendByte(static_cast<Byte>(TagFixIntFirst + value));
        return;
    }
    if (value < 0 && value >= MinFixNeg)
    {
        // FixNeg: tag - 256, so -1 is FF and -32 is E0.
        appendByte(static_cast<Byte>(value + 256));
        return;
    }

    appendByte(TagInt);
    appendVarint(detail::zigzag(value));
}

void Writer::writeText(Byte tag, StringView text, Size byteCount)
{
    appendByte(tag);
    appendVarint(byteCount);
    appendBytes(Bytes{reinterpret_cast<const Byte*>(text.data()), byteCount});
}

void Writer::appendByte(Byte value)
{
    _buffer.push_back(value);
}

void Writer::appendBytes(Bytes data)
{
    _buffer.insert(_buffer.end(), data.begin(), data.end());
}

void Writer::appendVarint(UInt64 value)
{
    const Size size = detail::varintSize(value);
    const Size start = _buffer.size();
    _buffer.resize(start + size);
    detail::writeVarint(MutableBytes{_buffer.data() + start, size}, value);
}

void Writer::appendLittleEndian(UInt64 bits, Size byteCount)
{
    const Size start = _buffer.size();
    _buffer.resize(start + byteCount);
    for (Size index = 0; index < byteCount; ++index)
    {
        _buffer[start + index] = static_cast<Byte>((bits >> (8 * index)) & 0xFF);
    }
}

} // namespace binjson2

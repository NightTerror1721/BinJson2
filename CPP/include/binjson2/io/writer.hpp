#pragma once

// Canonical writer for one bare BinJson 2 value (spec/FORMAT.md, sections 3 to 8).
//
// The same calls always produce the same bytes, so output is byte-identical to the C#
// reference for the same options and value (section 3.2). A Writer owns one root: write one
// complete value, takeBytes(), then reuse it with reset() or write another root after
// takeBytes()/reset(). Not thread-safe.
//
// Failures: the writer never reports a data error. Calling out of order (a value without a
// key, closing a container that is not open, a count that does not match, more than
// maxDepth), an invalid option combination, a guid that is not 16 bytes, a typed array whose
// declared length does not match its data, a struct/block/extension id of 0, and non-UTF-8
// text are all *programmer errors*: they assert in debug builds and are documented
// preconditions otherwise (ADR 0005, section 8). Only allocation can fail, as bad_alloc.
//
// Output is an owned ByteVector; there is no std::ostream dependency (ADR 0006). Reuse a
// Writer to reuse its buffer and tables.
//
// Registered application types: the raw entry points below take the already-packed record
// and payload bytes. When WriterOptions::types() is set and the id is a known struct, the
// declared size is checked against its layout; a mismatch is a caller error (asserted), and an
// unknown id is written unchanged. The typed wrappers (writeStruct<T>, writeBlock<T>,
// writeExtension<T>, writeWithConverter and the Writable concepts) are declared here and
// defined in io/writer_types.hpp, which needs the complete registered-type and converter types;
// the typed DOM access is in dom/struct_value.hpp, dom/block.hpp and dom/extension.hpp. Struct
// fields are packed little-endian without padding (spec/FORMAT.md, section 7.1).

#include <binjson2/core/types.hpp>
#include <binjson2/detail/key_set_stack.hpp>
#include <binjson2/dom/guid.hpp>
#include <binjson2/io/element_type.hpp>
#include <binjson2/io/writer_options.hpp>

#include <concepts>
#include <span>
#include <vector>

namespace binjson2 {

class RegisteredType;

class TypedArray;

class Writer;

template <class T>
class Converter;

// A type that writes itself as one complete value (the C# IBJWritable): it has a
// `void writeTo(Writer&) const`. The writer checks that the call wrote exactly one complete
// value, like the C# BJWriter.Write(IBJWritable).
template <class T>
concept Writable = requires(const T& value, Writer& writer) {
    { value.writeTo(writer) } -> std::same_as<void>;
};

// A Writable that may decline to be written (the C# IBJConditionalWritable): a false
// shouldWrite() makes writeField skip the key and the value.
template <class T>
concept ConditionalWritable = Writable<T> && requires(const T& value) {
    { value.shouldWrite() } -> std::convertible_to<bool>;
};

class Writer final {
public:
    // Builds a writer with the given options. The options are validated by their own
    // constructor; the buffer is reserved up front and reused across reset().
    explicit Writer(WriterOptions options = WriterOptions{});

    Writer(const Writer&) = delete;
    Writer& operator=(const Writer&) = delete;
    Writer(Writer&&) noexcept = default;
    Writer& operator=(Writer&&) noexcept = default;
    ~Writer() = default;

    [[nodiscard]] const WriterOptions& options() const noexcept { return _options; }

    // ------------------------------------------------------------------ scalars

    void writeNull();
    void writeBool(bool value);
    void writeInt64(Int64 value);
    // Values above INT64_MAX use tag 04; smaller values normalize to writeInt64.
    void writeUInt64(UInt64 value);
    void writeFloat32(Float32 value);
    void writeFloat64(Float64 value);
    // Precondition: text is valid UTF-8 (asserted in debug). Invalid UTF-8 is a caller bug,
    // not a data error: writeString copies the bytes it is given.
    void writeString(StringView text);
    void writeBinary(Bytes data);
    // 16 bytes in .NET Guid.TryWriteBytes order (spec/FORMAT.md, section 8).
    void writeGuid(Bytes bytes);
    // Milliseconds since 1970-01-01T00:00:00Z; negative values are allowed.
    void writeTimestamp(Int64 unixMilliseconds);

    // ------------------------------------------------------------------ typed arrays

    // Writes 0E elementType count byteLength data. The declared length is data.size(); for
    // Bool it must be ceil(count/8) with zero padding bits, for Float32/Float64/Guid it must
    // be 4/8/16 bytes per element, and for Int/String the element stream must consume exactly
    // data (checked by a debug-only walk). A mismatch is a caller bug and asserts.
    // The data length must fit the C# CheckedLength bound, INT32_MAX - 64 bytes
    // (typedArrayLengthFits); exceeding it is a caller precondition and asserts.
    void writeTypedArrayRaw(ElementType elementType, Size count, Bytes data);

    // Packed bool bits: element i is bit i mod 8 of byte i / 8, unused high bits zero.
    void writeBoolArray(Bytes packedBits, Size count);

    // Typed-array convenience overloads (the C# BJWriter.WriteArray family, section 6). Each
    // packs the elements and writes 0E elementType count byteLength data through the one raw
    // entry point. Int uses one zigzag varint per element, Float32/Float64/Guid are
    // little-endian, a String is a varint byte length plus UTF-8 (never interned, and no null:
    // an empty string is valid), and bools are packed into bits. Precondition, asserted in
    // debug builds: every string is valid UTF-8 (writeString's contract). Use key() +
    // writeArray for a keyed field; there is no WriteArray(key, span<T>) overload. An encoded
    // element stream over MaxTypedArrayByteLength (INT32_MAX - 64 bytes, the C# CheckedLength
    // bound) is a caller error and asserts (typedArrayLengthFits).
    void writeArray(std::span<const bool> values);
    void writeArray(std::span<const Int32> values);
    void writeArray(std::span<const Int64> values);
    void writeArray(std::span<const Float32> values);
    void writeArray(std::span<const Float64> values);
    void writeArray(std::span<const StringView> values);
    void writeArray(std::span<const Guid> values);

    // A DOM typed array (the C# BJWriter.WriteTypedArray): dispatches on its element type and
    // uses the same writeArray overloads, so there is one encoded-stream implementation. The
    // typed array owns its strings; they are not interned.
    void writeTypedArray(const TypedArray& array);

    // ------------------------------------------------------------------ registered types (raw)

    // 10 typeId size bytes. typeId must be 1..2^31-1 (the C# int id space).
    void writeStructRaw(UInt32 typeId, Bytes record);
    // 0F typeId recordSize count bytes; data.size() must be recordSize * count.
    void writeBlockRaw(UInt32 typeId, UInt32 recordSize, Size count, Bytes data);
    // 11 typeId length payload. typeId must be 1..2^31-1.
    void writeExtensionRaw(UInt32 typeId, Bytes payload);

    // ------------------------------------------------------------------ typed values (io/writer_types.hpp)

    // Writes `value` with `converter`, which must write exactly one complete value
    // (precondition, asserted; the C# BJWriter.Write<T>(in T, BJConverter<T>)).
    template <class T>
    void writeWithConverter(const T& value, const Converter<T>& converter);

    // A struct of an already resolved type. Preconditions, asserted in debug builds: `type` is
    // the registered struct bound to T and its record is exactly sizeof(T) bytes (the C#
    // BJWriter.WriteStruct<T>(BJStructType<T>, in T)).
    template <class T>
    void writeStruct(const RegisteredType& type, const T& value);

    // A struct of the type options().types() has registered for T. Precondition, asserted: the
    // writer has a registry with that struct (the C# Registry()); use the resolved form when it
    // does not.
    template <class T>
    void writeStruct(const T& value);

    // A block of an already resolved type (one copy, no lookup per record).
    template <class T>
    void writeBlock(const RegisteredType& type, std::span<const T> records);
    template <class T>
    void writeBlock(std::span<const T> records);

    // An extension of an already resolved type: its converter writes the payload into a nested,
    // registry-aware canonical writer (an independent root with its own key and string tables,
    // spec/FORMAT.md section 7.3).
    template <class T>
    void writeExtension(const RegisteredType& type, const T& value);
    template <class T>
    void writeExtension(const T& value);

    // Key, then `value` with `converter` (the C# Write(string, in T, BJConverter<T>)).
    template <class T>
    void writeField(StringView keyText, const T& value, const Converter<T>& converter);

    // A type that writes itself as one complete value. Precondition, asserted: it writes exactly
    // one complete value (the C# IBJWritable).
    template <class T>
        requires Writable<T>
    void writeWritable(const T& value)
    {
        [[maybe_unused]] const Size depthBefore = depth();
        [[maybe_unused]] const Size markBefore = valueMark();
        value.writeTo(*this);
        BINJSON2_ASSERT(depth() == depthBefore && valueMark() == markBefore + 1);
    }

    // Key and value; a ConditionalWritable whose shouldWrite() is false writes neither (the C#
    // Write(string, IBJWritable?)).
    template <class T>
        requires Writable<T>
    void writeField(StringView keyText, const T& value)
    {
        if constexpr (ConditionalWritable<T>)
        {
            if (!value.shouldWrite())
            {
                return;
            }
        }
        key(keyText);
        writeWritable(value);
    }

    // ------------------------------------------------------------------ containers

    // A known count writes its header once; the value must then write exactly that many
    // entries. The overload without a count patches the header when the container closes
    // (spec/FORMAT.md, section 12.1) and produces the same canonical bytes.
    void beginArray(Size count);
    void beginArray();
    void endArray();

    // Inside an object every value is preceded by key(). Keys are case-sensitive, may be
    // empty, and may be reused in sibling objects. The same key twice in one object is a
    // programmer error (asserted).
    void beginObject(Size count);
    void beginObject();
    void key(StringView keyText);
    void endObject();

    // ------------------------------------------------------------------ output

    // Bytes written so far. Only a complete value (isComplete()) is a valid document.
    [[nodiscard]] Bytes writtenBytes() const noexcept;
    [[nodiscard]] Size size() const noexcept { return _buffer.size(); }
    // Open arrays and objects.
    [[nodiscard]] Size depth() const noexcept { return _frames.size(); }
    // True when the root value has been written and every container is closed.
    [[nodiscard]] bool isComplete() const noexcept { return _rootWritten && _frames.empty(); }

    // Moves the complete value out and empties the writer (bytes, tables, open containers).
    // The next document starts with a fresh output buffer; use writtenBytes() + reset() when
    // the buffer capacity must be reused. Precondition: isComplete().
    [[nodiscard]] ByteVector takeBytes();
    // Empties the writer and keeps its buffer and table capacity for the next document.
    void reset() noexcept;

private:
    // One open array or object.
    struct Frame final {
        Size declared = 0;
        Size written = 0;
        Size headerPos = 0;
        bool isObject = false;
        bool hasKnownCount = false;
        bool expectingKey = false;
    };

    void beginContainer(bool isObject, bool hasKnownCount, Size count);
    void endContainer(bool isObject);
    void writeContainerHeader(bool isObject, Size count);
    void patchUnknownCount(const Frame& frame, bool isObject);

    void beforeValue();
    void afterValue();

    // Values written at the current level, the root counting as one (the C# ValueMark). This is
    // how writeWithConverter/writeWritable check that a writer wrote exactly one value.
    [[nodiscard]] Size valueMark() const noexcept
    {
        return _frames.empty() ? (_rootWritten ? Size{1} : Size{0}) : _frames.back().written;
    }

    void writeIntegerBody(Int64 value);
    void writeText(Byte tag, StringView text, Size byteCount);
    void appendByte(Byte value);
    void appendBytes(Bytes data);
    void appendVarint(UInt64 value);
    void appendLittleEndian(UInt64 bits, Size byteCount);

    WriterOptions _options{};
    ByteVector _buffer{};
    // Insertion-ordered key and string tables plus a private open-addressing slot index
    // (ADR 0006, section 7). The vector is the source of truth for indices; the slots are
    // only a lookup detail. slot value - 1 is the table index, 0 means empty.
    std::vector<String> _keys{};
    std::vector<UInt32> _keySlots{};
    std::vector<String> _strings{};
    std::vector<UInt32> _stringSlots{};
    // One key-index set per open object, to reject a duplicate key in the same object.
    detail::KeySetStack _keySets{};
    std::vector<Frame> _frames{};
    bool _rootWritten = false;
};

} // namespace binjson2

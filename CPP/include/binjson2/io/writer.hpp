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
// unknown id is written unchanged. The typed wrappers that take a pointer to a C++ struct are
// PORT-012c; the typed DOM access is in dom/struct_value.hpp, dom/block.hpp and
// dom/extension.hpp. Struct fields are packed little-endian without padding (spec/FORMAT.md,
// section 7.1).

#include <binjson2/core/types.hpp>
#include <binjson2/detail/key_set_stack.hpp>
#include <binjson2/io/element_type.hpp>
#include <binjson2/io/writer_options.hpp>

#include <vector>

namespace binjson2 {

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
    void writeTypedArrayRaw(ElementType elementType, Size count, Bytes data);

    // Packed bool bits: element i is bit i mod 8 of byte i / 8, unused high bits zero.
    void writeBoolArray(Bytes packedBits, Size count);

    // ------------------------------------------------------------------ registered types (raw)

    // 10 typeId size bytes. typeId must be 1..2^31-1 (the C# int id space).
    void writeStructRaw(UInt32 typeId, Bytes record);
    // 0F typeId recordSize count bytes; data.size() must be recordSize * count.
    void writeBlockRaw(UInt32 typeId, UInt32 recordSize, Size count, Bytes data);
    // 11 typeId length payload. typeId must be 1..2^31-1.
    void writeExtensionRaw(UInt32 typeId, Bytes payload);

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

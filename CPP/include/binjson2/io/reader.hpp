#pragma once

// Streaming reader for one bare BinJson 2 value (spec/FORMAT.md, sections 3 to 8, 10, 11).
//
// The reader walks the byte stream token by token and never builds a tree, so a caller that
// needs one field allocates nothing. String and binary payloads are returned as views into the
// input buffer; the caller keeps that buffer alive while a view is used (ADR 0006).
//
// Failures: every read is checked against the read limits and against the bytes left *before*
// anything is allocated. A data error is stored once, at the failing check, and returned as
// `Result<T>`/`Status` by this and every later call (ADR 0005). Calling the reader out of
// order (closing a container that is not open, a value where the object still expects a key,
// finish() before the root is complete) is a programmer error: it asserts in debug builds and
// is undefined in release builds; it never produces an ErrorCode.
//
// Check order, error code, limit kind and offset mirror the C# BJReader exactly. Paths are
// built only when an error is created and format ASCII keys as `$.key`; the C# path formatter
// also classifies non-ASCII letters, while this one treats them as quoted keys. The path is a
// diagnostic and is not part of the accept/reject contract.
//
// UTF-8: with validateUtf8 on, strings and keys are rejected with InvalidUtf8 exactly where C#
// rejects them. With validation off, the reader trusts the data and returns the raw bytes as a
// view; the C# reference decodes leniently and replaces invalid sequences with U+FFFD. The
// difference is deliberate: the C++ reader is zero-copy for trusted data and never rewrites
// the bytes it is given.
//
// Registered application types: the raw entry points below return the type id and a view of
// the record or payload. With a TypeRegistry, a known struct's declared size (and a known
// block's record size) is checked against its layout and a mismatch is StructSizeMismatch at
// the size varint, exactly like the C# CheckStructSize. An unknown id is preserved raw; a
// known type is never required and no UnknownType comes from a raw read (that is a DOM/access
// error). The typed wrappers (readStruct<T>, readBlock<T>, readBlockInto<T>, readExtension<T>,
// readWithConverter) are declared here and defined in io/reader_types.hpp, which needs the
// complete registered-type and converter types; the typed DOM access is in
// dom/struct_value.hpp, dom/block.hpp and dom/extension.hpp.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/detail/key_set_stack.hpp>
#include <binjson2/dom/guid.hpp>
#include <binjson2/io/element_type.hpp>
#include <binjson2/io/read_limits.hpp>

#include <array>
#include <optional>
#include <span>
#include <vector>

namespace binjson2 {

class RegisteredType;

class StructLayout;

class TypeRegistry;

template <class T>
class Converter;

class Reader final {
public:
    // A typed array's header checks passed; data is a view of its validated element bytes.
    struct TypedArrayView final {
        ElementType elementType = ElementType::Bool;
        Size count = 0;
        Bytes data{};
    };

    // A struct's id and its record bytes (one record, little-endian, no padding).
    struct StructView final {
        UInt32 typeId = 0;
        Bytes record{};
    };

    // A block's id, record size, record count and the concatenated records.
    struct BlockView final {
        UInt32 typeId = 0;
        UInt32 recordSize = 0;
        Size count = 0;
        Bytes data{};
    };

    // An extension's id and its opaque payload.
    struct ExtensionView final {
        UInt32 typeId = 0;
        Bytes payload{};
    };

    // When input.size() exceeds limits.maxDecodedBytes(), the first read or peek reports
    // LimitExceeded/DecodedBytes at offset 0 with path "$" (the constructor cannot return a
    // Result, so the error is stored and returned at the boundary).
    //
    // baseOffset makes position() and every Error offset absolute: a document reader over a
    // section value passes the section's offset in the decoded body, exactly like the internal
    // BJReader(data, limits, baseOffset, owner, types) constructor of the C# reference.
    //
    // `types` is optional and not owned: it must outlive the reader. It only tightens raw
    // struct/block reads (a known layout size); without it every registered type is opaque.
    explicit Reader(Bytes input, ReadLimits limits = {}, Int64 baseOffset = 0,
                    const TypeRegistry* types = nullptr);

    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;
    Reader(Reader&&) noexcept = default;
    Reader& operator=(Reader&&) noexcept = default;
    ~Reader() = default;

    // ------------------------------------------------------------------ queries

    // Absolute offset of the next byte to read (baseOffset + the local position).
    [[nodiscard]] Int64 position() const noexcept
    {
        return _baseOffset + static_cast<Int64>(_position);
    }
    [[nodiscard]] const ReadLimits& limits() const noexcept { return _limits; }
    // Registered types used for the raw size checks; nullptr when the reader is registry-free.
    [[nodiscard]] const TypeRegistry* types() const noexcept { return _types; }
    // Open arrays and objects.
    [[nodiscard]] Size depth() const noexcept { return _frames.size(); }
    // True when the root value has been read and every container is closed.
    [[nodiscard]] bool isComplete() const noexcept { return _rootRead && _frames.empty(); }

    // Tag byte of the next value without consuming it. Runs the same ordered-position checks
    // as a read; a reserved tag is returned as its raw byte (a typed read reports it).
    [[nodiscard]] Result<UInt8> peekTag();

    // ------------------------------------------------------------------ scalars

    [[nodiscard]] Status readNull();
    [[nodiscard]] Result<bool> readBool();
    [[nodiscard]] Result<Int64> readInt64();
    [[nodiscard]] Result<UInt64> readUInt64();
    // Tags 05 (f32 bits) and 07 (integral f32); 07 is converted to float32 and returned
    // bit-exact. Another float precision is TypeMismatch.
    [[nodiscard]] Result<UInt32> readFloat32Bits();
    // Tag 06 (f64 bits).
    [[nodiscard]] Result<UInt64> readFloat64Bits();
    // FixStr, 08 and 0A (definition, interned) and 09 (reference), via the root string table.
    [[nodiscard]] Result<StringView> readStringView();
    // The same read for a tag that peekTag() already returned and that is still at the cursor:
    // the ordered-position checks run once, while the body and the scalar accounting are shared.
    [[nodiscard]] Result<StringView> readStringView(Byte tag);
    [[nodiscard]] Result<Bytes> readBinaryView();
    // Tags 12 and 13; the timestamp is milliseconds since 1970-01-01T00:00:00Z.
    [[nodiscard]] Result<std::array<Byte, 16>> readGuid();
    [[nodiscard]] Result<Int64> readTimestamp();

    // ------------------------------------------------------------------ containers

    [[nodiscard]] Result<Size> beginArray();
    [[nodiscard]] Status endArray();
    [[nodiscard]] Result<Size> beginObject();
    [[nodiscard]] Result<StringView> readKey();
    [[nodiscard]] Status endObject();

    // ------------------------------------------------------------------ typed arrays

    // Reads 0E and validates everything BJReader.ValidateTypedArray does: element type, the
    // element-count and byte-length limits, the fixed-size lengths, bool padding bits, exact
    // varint and string consumption, and UTF-8. The returned data is a view of the input.
    [[nodiscard]] Result<TypedArrayView> readTypedArray();

    // Typed-array convenience readers (the C# BJReader.Read*Array family, section 6). Each
    // accepts a typed array of the corresponding element type OR a normal array of the
    // corresponding logical elements, exactly like C#. The element-type conversions are:
    //   readInt32Array  typed Int only; normal integers range-checked to int32;
    //   readInt64Array  typed Int only; normal integers;
    //   readSingleArray typed Float32/Float64/Int and normal numbers;
    //   readDoubleArray typed Float64/Float32/Int and normal numbers;
    //   readBoolArray   typed Bool; normal bools;
    //   readStringArray typed String; normal strings (the result owns its UTF-8 text);
    //   readGuidArray   typed Guid; normal guids.
    // A wrong typed element type is TypeMismatch at the value start; an int32 out of range is
    // NumberOutOfRange; a normal array element of the wrong kind is TypeMismatch. Allocation
    // happens only after the typed header or the array count has been validated.
    [[nodiscard]] Result<std::vector<Int32>> readInt32Array();
    [[nodiscard]] Result<std::vector<Int64>> readInt64Array();
    [[nodiscard]] Result<std::vector<Float32>> readSingleArray();
    [[nodiscard]] Result<std::vector<Float64>> readDoubleArray();
    [[nodiscard]] Result<std::vector<bool>> readBoolArray();
    [[nodiscard]] Result<std::vector<String>> readStringArray();
    [[nodiscard]] Result<std::vector<Guid>> readGuidArray();

    // The allocating read into a caller buffer. Returns the element count. When the destination
    // is too small, consumes nothing (the position is unchanged) and returns a failure with
    // ErrorCode::None: a caller-buffer condition, not a format error, so the reader stays
    // usable (the C# ArgumentException plus its position guarantee). The typed header and, for
    // a normal array, the count are checked before BeginArray, so nothing is allocated or
    // consumed on the too-small path.
    [[nodiscard]] Result<Size> readInt32ArrayInto(std::span<Int32> destination);
    [[nodiscard]] Result<Size> readSingleArrayInto(std::span<Float32> destination);

    // ------------------------------------------------------------------ registered types (raw)

    // 10 typeId size bytes. typeId 0 or above 2^31-1 is BadTag.
    [[nodiscard]] Result<StructView> readStruct();
    // 0F typeId recordSize count bytes. recordSize and recordSize * count are checked against
    // the BinaryBytes limit; count against ContainerCount.
    [[nodiscard]] Result<BlockView> readBlock();
    // 11 typeId length payload.
    [[nodiscard]] Result<ExtensionView> readExtension();

    // ------------------------------------------------------------------ typed values (reader_types.hpp)

    // A struct of the type this reader's registry has for T. Precondition, asserted: the reader
    // carries that registry and T is registered as a struct (the C# Registry().GetStruct<T>).
    // Also accepts an object with exactly the layout fields (any order) or an array with one
    // value per field, as hand-written JSON gives: another id or shape is CustomTypeMismatch,
    // another declared size StructSizeMismatch, and a field conversion TypeMismatch or
    // NumberOutOfRange.
    template <class T>
    [[nodiscard]] Result<T> readStruct();

    // The same for an already resolved type (no lookup); it does not need this reader's registry.
    template <class T>
    [[nodiscard]] Result<T> readStruct(const RegisteredType& type);

    // A block of the registered struct T, one copy, no lookup per record.
    template <class T>
    [[nodiscard]] Result<std::vector<T>> readBlock();
    template <class T>
    [[nodiscard]] Result<std::vector<T>> readBlock(const RegisteredType& type);

    // A block into `destination` without allocating. Returns the record count. When the
    // destination cannot hold the block, consumes nothing (the position is unchanged) and
    // returns a failure with ErrorCode::None: a caller-buffer condition, not a format error, so
    // the reader stays usable (the C# ArgumentException plus its position guarantee).
    template <class T>
    [[nodiscard]] Result<Size> readBlockInto(std::span<T> destination);
    template <class T>
    [[nodiscard]] Result<Size> readBlockInto(const RegisteredType& type,
                                             std::span<T> destination);

    // An extension of the type this reader's registry has for T: its converter decodes the
    // payload with a nested reader that carries the type's registry, and finish() is applied.
    template <class T>
    [[nodiscard]] Result<T> readExtension();
    template <class T>
    [[nodiscard]] Result<T> readExtension(const RegisteredType& type);

    // One value read by `converter`, which must read exactly one complete value (precondition,
    // asserted; the C# BJReader.Read<T>(BJConverter<T>)).
    template <class T>
    [[nodiscard]] Result<T> readWithConverter(const Converter<T>& converter);

    // ------------------------------------------------------------------ skipping

    // Consumes exactly one complete value, validating it as a typed read would: containers
    // recursively, object keys through the key table, every limit and UTF-8 check. Keys and
    // interned strings defined inside it stay registered, because later values may refer to
    // them. It builds no value; only the root key and string tables grow, exactly like a typed
    // read. The position ends after the value; at the root the reader is then complete and
    // finish() applies. Mirrors BJReader.Skip/SkipOne/SkipScalar.
    [[nodiscard]] Status skipValue();

    // ------------------------------------------------------------------ completion

    // TrailingBytes when bytes follow the root value. Precondition: the root is complete
    // (asserted, like the C# InvalidOperationException).
    [[nodiscard]] Status finish();

private:
    // One open array or object.
    struct Frame final {
        Size count = 0;
        Size remaining = 0;
        // Index of the last key read in an object; -1 before the first. Matches the C# int.
        Int64 keyIndex = -1;
        bool isObject = false;
        bool expectingKey = false;
    };

    enum class IntegerResult : UInt8 {
        Small,
        Big,
        Failed,
    };

    // Small sentinel shared with findKey(); a valid key index is never -1.
    static constexpr Size Npos = static_cast<Size>(-1);

    void fail(ErrorCode code, String detail, Size at, LimitKind limit = LimitKind::None);
    [[nodiscard]] Status failedStatus() const;
    template <class T>
    [[nodiscard]] Result<T> failed() const
    {
        BINJSON2_ASSERT(_error.has_value());
        return std::unexpected(*_error);
    }

    // JSON-style path of the open frames, `$`, `$.a[2].b`; built only inside fail().
    [[nodiscard]] String buildPath() const;

    // Checks that a value may be read here and reports the tag without consuming it.
    [[nodiscard]] bool startValue(Byte& tag);
    void mismatch(StringView expected, Byte tag, Size at);
    // Counts the value and moves the enclosing container on.
    [[nodiscard]] bool endScalar();
    [[nodiscard]] bool endScalarAt(Size start);
    void consumed();

    [[nodiscard]] bool readVarint(UInt64& value);
    // Consumes the tag and size bytes.
    [[nodiscard]] bool fixed(Size size, Bytes& out);
    [[nodiscard]] bool readLength(Size max, LimitKind kind, StringView what, Size& length);
    [[nodiscard]] bool checkLength(UInt64 length, Size max, LimitKind kind, StringView what,
                                   Size at, Size& out);
    [[nodiscard]] bool checkCount(UInt64 count, Size at, Size& out);
    [[nodiscard]] bool readTypeId(UInt32& typeId);

    // Validates and returns a view of `length` text bytes; advances the position.
    [[nodiscard]] bool decode(Size length, StringView& text);
    [[nodiscard]] bool readStringBody(Byte tag, StringView& text);
    [[nodiscard]] IntegerResult readIntegerCore(Int64& value, UInt64& big);

    [[nodiscard]] bool openContainer(bool isObject, Byte tag, Size start, Size& count);
    void closeContainer(bool isObject);
    [[nodiscard]] bool readKeyIndexCore(Frame& frame, StringView& key);
    [[nodiscard]] bool tryAddKey(StringView key);
    [[nodiscard]] Size findKey(StringView key) const noexcept;
    void placeKeySlot(Size index) noexcept;

    [[nodiscard]] bool validateTypedArray(ElementType& elementType, Size& count,
                                          Size& dataStart);
    [[nodiscard]] bool readBlockHeader(UInt32& typeId, UInt32& recordSize, Size& count,
                                       Size& total);
    // The C# CheckStructSize: a known struct of another size is StructSizeMismatch at `at`.
    // False records the error; unknown ids and extensions pass.
    [[nodiscard]] bool checkStructSize(UInt32 typeId, Size size, Size at, bool block);

    // ---- typed-array convenience support (io/reader.cpp). One validated view feeds every
    // element conversion; no format check is duplicated.

    // Where a validated typed array's element bytes are. `start` is its tag; the position is
    // after the data when the plan succeeds.
    struct TypedArrayPlan final {
        ElementType elementType = ElementType::Bool;
        Size count = 0;
        Size start = 0;
        Size dataStart = 0;
        Size end = 0;
    };

    // Consumes the tag (already known to be 0E) and validates the array; the position ends after
    // the data. A wrong element type is the caller's to report (typedArrayPlan(expected) does it).
    [[nodiscard]] Result<TypedArrayPlan> typedArrayPlan();
    // The same, checking the element type first (the C# TypedData); a mismatch resets to the tag
    // and fails TypeMismatch at the value start.
    [[nodiscard]] Result<TypedArrayPlan> typedArrayPlan(ElementType expected);
    // Validates the typed array at the position and restores it (the C# PeekTypedCount).
    [[nodiscard]] Result<Size> peekTypedArrayCount();
    // The element count of an array tag without consuming it (the C# PeekArrayCount).
    [[nodiscard]] Result<Size> peekArrayCount(Byte tag);

    // Decodes the already-validated element bytes. The destination has exactly plan.count
    // elements. Integer decode mirrors the C# DecodeInt32 range check and position; the numeric
    // decoders implement the C# Float32/Float64/Int conversions.
    [[nodiscard]] Status decodeInt32Elements(const TypedArrayPlan& plan,
                                             std::span<Int32> destination);
    [[nodiscard]] Status decodeInt64Elements(const TypedArrayPlan& plan,
                                             std::span<Int64> destination);
    [[nodiscard]] Status decodeSingleElements(const TypedArrayPlan& plan,
                                              std::span<Float32> destination);
    [[nodiscard]] Status decodeDoubleElements(const TypedArrayPlan& plan,
                                              std::span<Float64> destination);
    [[nodiscard]] Status decodeBoolElements(const TypedArrayPlan& plan,
                                            std::vector<bool>& destination);
    // A normal-array integer with the C# ReadInt32 (ReadRanged) check: range-check before the
    // value is counted, so a failure restores the position to the value start.
    [[nodiscard]] bool readInt32Element(Int32& value);
    // The caller-buffer condition of the typed-array Into readers (ErrorCode::None).
    [[nodiscard]] Error arrayDestinationTooSmall(Size count, Size room) const;

    // One value: opens a container (the caller walks it) or consumes a whole scalar.
    [[nodiscard]] bool skipOne();
    [[nodiscard]] bool skipScalar(Byte tag, Size start);

    // ---- typed read support (io/reader_types.hpp). The format checks live here; the header
    // templates only copy T out of the record. Nothing here duplicates a field rule:
    // readFieldInto builds a FieldValue and StructLayout::setField owns the type and range
    // checks, exactly like the DOM value -> record conversion.

    // Where a validated block's records are. planBlock leaves the position at the block's tag
    // (the C# BlockOf), so a caller that cannot take the records consumes nothing.
    struct BlockPlan final {
        UInt32 recordSize = 0;
        Size count = 0;
        Size start = 0;
        Size dataStart = 0;
        Size total = 0;
    };

    // Where a validated extension's payload is.
    struct ExtensionPlan final {
        Bytes payload{};
        Size start = 0;
        Size payloadStart = 0;
        Size end = 0;
    };

    [[nodiscard]] Status readStructInto(const RegisteredType& type, MutableBytes record);
    [[nodiscard]] Status readRecordInto(const StructLayout& layout, MutableBytes record,
                                        bool isArray, Size start);
    [[nodiscard]] bool readFieldInto(const StructLayout& layout, MutableBytes record, Size index);
    [[nodiscard]] Result<BlockPlan> planBlock(const RegisteredType& type);
    [[nodiscard]] Status copyBlockRecords(const BlockPlan& plan, MutableBytes destination);
    [[nodiscard]] Result<ExtensionPlan> planExtension(const RegisteredType& type);
    [[nodiscard]] Status finishExtension(const ExtensionPlan& plan);
    // The caller-buffer condition of readBlockInto (ErrorCode::None, no sticky reader error).
    [[nodiscard]] Error destinationTooSmall(Size count, Size room) const;

    // C# ReadSingle/ReadDouble: any number as a float32/float64 (a wider value is rounded).
    [[nodiscard]] bool readNumberAsSingle(Float32& value);
    [[nodiscard]] bool readNumberAsDouble(Float64& value);

    // Values still expected at the current level, the root counting as one (the C# Read<T>
    // check of readWithConverter).
    [[nodiscard]] Size remainingValues() const noexcept
    {
        if (_frames.empty())
        {
            return _rootRead ? Size{0} : Size{1};
        }
        return _frames.back().remaining;
    }

    // Non-owning. The caller keeps the buffer alive while a view is used.
    Bytes _input{};
    Size _position = 0;
    // Added to _position in position() and every Error offset (Document section readers).
    Int64 _baseOffset = 0;
    // Optional registered types for the raw struct/block size check. Not owned.
    const TypeRegistry* _types = nullptr;
    ReadLimits _limits{};
    // The first data failure; every later call returns it (ADR 0005).
    std::optional<Error> _error{};

    std::vector<Frame> _frames{};
    // One key-index set per open object, to reject a duplicate key in the same object.
    detail::KeySetStack _keySets{};

    // Root-local key and string tables. Insertion order is the encoded index; the slot index
    // is a private lookup detail (ADR 0006, section 7). Views point into _input.
    std::vector<StringView> _keys{};
    std::vector<Size> _keySlots{};
    std::vector<StringView> _strings{};

    UInt64 _nodes = 0;
    bool _rootRead = false;
};

} // namespace binjson2

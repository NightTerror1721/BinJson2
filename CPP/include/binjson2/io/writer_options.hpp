#pragma once

// How a Writer encodes (spec/FORMAT.md, sections 3.2 and 5).
//
// The options are immutable: build one and keep it. An invalid option combination is a
// caller bug, not a data error (ADR 0005, section 8): the constructor asserts in debug builds
// and isValid() is available for code that validates untrusted configuration first.
//
// C++ difference from the C# reference: initialCapacity and maxDepth are Size, so a negative
// value cannot be represented. The only invalid states left are the interning range and a
// zero depth, and both are checked.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>

namespace binjson2 {

class TypeRegistry;

class WriterOptions final {
public:
    // Defaults of the reference writer (BJWriterOptions).
    static constexpr bool DefaultInternStrings = false;
    static constexpr Int32 DefaultInternMinBytes = 4;
    static constexpr Int32 DefaultInternMaxBytes = 64;
    static constexpr bool DefaultCompactIntegralFloats = true;
    static constexpr Size DefaultInitialCapacity = 4096;
    static constexpr Size DefaultMaxDepth = 128;
    // First buffer of an extension payload writer (the C# ForPayload initialCapacity).
    static constexpr Size PayloadInitialCapacity = 256;

    // Preconditions, asserted in debug builds: internMinBytes >= 0,
    // internMaxBytes >= internMinBytes, maxDepth > 0.
    explicit WriterOptions(bool internStrings = DefaultInternStrings,
                           Int32 internMinBytes = DefaultInternMinBytes,
                           Int32 internMaxBytes = DefaultInternMaxBytes,
                           bool compactIntegralFloats = DefaultCompactIntegralFloats,
                           Size initialCapacity = DefaultInitialCapacity,
                           Size maxDepth = DefaultMaxDepth,
                           const TypeRegistry* types = nullptr) noexcept
        : _internStrings{internStrings}, _internMinBytes{internMinBytes},
          _internMaxBytes{internMaxBytes}, _compactIntegralFloats{compactIntegralFloats},
          _initialCapacity{initialCapacity}, _maxDepth{maxDepth}, _types{types}
    {
        BINJSON2_ASSERT(isValid());
    }

    WriterOptions(const WriterOptions&) = default;
    WriterOptions& operator=(const WriterOptions&) = default;
    WriterOptions(WriterOptions&&) noexcept = default;
    WriterOptions& operator=(WriterOptions&&) noexcept = default;
    ~WriterOptions() = default;

    // True when the option combination is usable. Never false for a value that was accepted
    // by the constructor in a debug build.
    [[nodiscard]] bool isValid() const noexcept
    {
        return _internMinBytes >= 0 && _internMaxBytes >= _internMinBytes && _maxDepth > 0;
    }

    // Write repeated value strings once as StringDef and refer to them with StringRef.
    [[nodiscard]] bool internStrings() const noexcept { return _internStrings; }
    // Shortest string, in UTF-8 bytes, that is interned.
    [[nodiscard]] Int32 internMinBytes() const noexcept { return _internMinBytes; }
    // Longest string, in UTF-8 bytes, that is interned.
    [[nodiscard]] Int32 internMaxBytes() const noexcept { return _internMaxBytes; }
    // Write integral 32-bit floats as the compact tag 07 (canonical).
    [[nodiscard]] bool compactIntegralFloats() const noexcept { return _compactIntegralFloats; }
    // First output buffer size in bytes.
    [[nodiscard]] Size initialCapacity() const noexcept { return _initialCapacity; }
    // Most nested arrays and objects the writer accepts.
    [[nodiscard]] Size maxDepth() const noexcept { return _maxDepth; }
    // Registered types the writer checks raw struct/block record sizes against; nullptr means
    // every raw id is written unchanged. Not owned: it must outlive the Writer.
    [[nodiscard]] const TypeRegistry* types() const noexcept { return _types; }

    // The same options with a different registry.
    [[nodiscard]] WriterOptions withTypes(const TypeRegistry* types) const noexcept
    {
        WriterOptions copy{*this};
        copy._types = types;
        return copy;
    }

    // Options of the nested writer of an extension payload (the C# BJWriterOptions.ForPayload):
    // canonical, never interned, a small first buffer, the registry that owns the type. The
    // payload is an independent root with its own key and string tables (spec/FORMAT.md,
    // section 7.3).
    [[nodiscard]] static WriterOptions forPayload(const TypeRegistry* types) noexcept
    {
        return WriterOptions{DefaultInternStrings,
                             DefaultInternMinBytes,
                             DefaultInternMaxBytes,
                             DefaultCompactIntegralFloats,
                             PayloadInitialCapacity,
                             DefaultMaxDepth,
                             types};
    }

private:
    bool _internStrings = DefaultInternStrings;
    Int32 _internMinBytes = DefaultInternMinBytes;
    Int32 _internMaxBytes = DefaultInternMaxBytes;
    bool _compactIntegralFloats = DefaultCompactIntegralFloats;
    Size _initialCapacity = DefaultInitialCapacity;
    Size _maxDepth = DefaultMaxDepth;
    const TypeRegistry* _types = nullptr;
};

} // namespace binjson2

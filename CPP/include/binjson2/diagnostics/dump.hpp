#pragma once

// Diagnostics over one bare BinJson 2 value: a commented hex dump and a byte/value breakdown. The
// C# reference is BJDump plus BJStats.
//
// Both read with the normal reader, so bad data reports exactly the code, limit, offset and detail
// a game read would get. `annotate` never fails: a data error becomes a final ERROR line, so a
// tool can always print the text. `measure` returns the error as a Result (ADR 0005).
//
// The dump text is diagnostics/tooling output, not a format: nothing in the library parses it and
// it changes no byte, no validation rule and no error code.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/io/read_limits.hpp>

#include <array>

namespace binjson2 {

class Reader;
class TypeRegistry;

// Byte counts and value counts of one value (the C# BJStats), to see where the bytes go.
//
// The byte counters are public because they are a passive measurement result; the per-kind
// counters stay private behind count(), exactly like the C# BJStats._counts array.
struct Stats final {
    // The logical types of spec/FORMAT.md section 3.1, in Value::Kind order.
    static constexpr Size KindCount = static_cast<Size>(Value::Kind::Timestamp) + 1;

    // Bytes of the whole input (the C# BJStats.TotalBytes).
    Int64 totalBytes = 0;
    // Values of every type, containers included.
    Int64 values = 0;
    // Deepest nesting; a root scalar is 1.
    Int64 maxDepth = 0;

    // Bytes of object keys (definitions and references).
    Int64 keyBytes = 0;
    Int64 keyDefinitions = 0;
    Int64 keyReferences = 0;

    // Bytes of string values, tags included.
    Int64 stringBytes = 0;
    // String values written as interned definitions (tag 0A) and references (tag 09).
    Int64 stringDefinitions = 0;
    Int64 stringReferences = 0;

    // Bytes of integers and floats.
    Int64 numberBytes = 0;
    // Bytes of array and object headers (tag and count).
    Int64 containerBytes = 0;
    // Bytes of binary values.
    Int64 binaryBytes = 0;
    // Bytes of typed arrays.
    Int64 typedArrayBytes = 0;
    // Bytes of structs, blocks and extensions.
    Int64 registeredBytes = 0;
    // Bytes of null, bools, guids and timestamps.
    Int64 otherBytes = 0;

    Stats() = default;
    Stats(const Stats&) = default;
    Stats& operator=(const Stats&) = default;
    Stats(Stats&&) noexcept = default;
    Stats& operator=(Stats&&) noexcept = default;
    ~Stats() = default;

    // Values of one logical type.
    [[nodiscard]] Int64 count(Value::Kind kind) const noexcept;

    // The fixed-width summary of the C# BJStats.ToString(): one line per category, the share of
    // the total with one fraction digit, no trailing newline.
    [[nodiscard]] String to_string() const;

private:
    friend Result<Stats> measure(Bytes data, ReadLimits limits, const TypeRegistry* types);

    void add(Value::Kind kind) noexcept;
    // One value and the containers below it, depth being the C# depth (the root is 1).
    static Status measureValue(Reader& reader, Bytes data, Stats& stats, Size depth);

    std::array<Int64, KindCount> _counts{};
};

// A commented dump of one value: one line per value and key with the offset, the bytes (cut after
// 16), what it is and its JSON path. Stops after `maxBytes` bytes of data; a data error ends the
// dump with an ERROR line instead of failing the call.
[[nodiscard]] String annotate(Bytes data, Size maxBytes = 65536, ReadLimits limits = {},
                              const TypeRegistry* types = nullptr);

// The statistics of one value, with TrailingBytes after it reported as an error. `types` only
// tightens the raw struct/block size checks and is not owned.
[[nodiscard]] Result<Stats> measure(Bytes data, ReadLimits limits = {},
                                    const TypeRegistry* types = nullptr);

} // namespace binjson2

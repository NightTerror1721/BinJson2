#pragma once

// The legacy BinJson v1 format, read directly from its bytes with every BinJson 2 limit, and
// written for the transition period (spec/FORMAT.md, section 14; ADR 0015). The C# reference is
// BJLegacyV1.
//
// v1: one type byte (00 null, 01 false, 02 true, 03-06 Int8-Int64, 07-0A UInt8-UInt64,
// 0B Float32, 0C Float64, 0D String, 0E Array, 0F Object, 10 Binary), little-endian fixed-size
// numbers, and Int32 lengths and counts; object keys are written in full every time. A length or
// count of 0 or less means empty, as in v1.
//
// Detection: any non-empty byte sequence whose first byte is 00..10. A BinJson 2 file always
// starts with "BJ2\0" (0x42) and a bare v2 value is never stored in a file, so the rule is
// unambiguous for files (the C# BJContainer.Detect).
//
// Errors are Result values (ADR 0005) carrying the C# code, limit, offset and message. Caller
// misuse (exporting a tree deeper than 1000 containers, or a cyclic extension chain) is a
// documented precondition asserted in debug builds; exportValue has no limits parameter, like
// the reference exporter.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/io/read_limits.hpp>

namespace binjson2::legacy {

// True when the bytes look like a v1 document: non-empty and the first byte is 00..10 (the C#
// BJLegacyV1.IsLegacy). Never fails.
[[nodiscard]] bool isLegacy(Bytes data) noexcept;

// Reads one v1 document into the DOM (spec/FORMAT.md, section 14). Every read limit applies:
// MaxDecodedBytes to the whole input, MaxDepth to nesting, MaxNodes to the value count,
// MaxStringBytes to strings and object keys, MaxBinaryBytes to binary payloads and
// MaxContainerCount to array/object counts. Integers of any width become integers (Int8..Int64
// and UInt8..UInt32 widen to the Int64 kind, UInt64 uses Value::uint64), Float32 and Float64
// keep their precision, and Binary becomes binary. Duplicate object keys keep the last value at
// the position of the first, as v1 did, and are counted in *duplicateKeys when it is not null
// (the C# out parameter); the count is written only on success. The root must consume the input
// exactly (TrailingBytes). Precondition, asserted in debug builds: limits.isValid().
[[nodiscard]] Result<Value> import(Bytes data, ReadLimits limits = {},
                                   Int32* duplicateKeys = nullptr);

// Writes a value in v1 format for the transition period. v1 has no guid, timestamp, typed array,
// struct, block or extension type, so the mapping is lossy (section 14): integers use Int32 when
// they fit, then Int64, then UInt64; a guid becomes its .NET "D" string and a timestamp an Int64
// of milliseconds; a typed array becomes a normal array; a known struct an object and a known
// block an array of objects; an opaque struct or block its binary payload. An extension whose
// type has a converter writes its payload value (or its binary payload when the payload is not a
// valid value, like the C# catch); every other extension writes its binary payload.
//
// Precondition, asserted in debug builds: the tree is no deeper than 1000 containers and does
// not contain itself, and each nested extension payload costs 31 levels (the C# CheckDepth and
// ExtensionDepthCost). The only failure is a registered struct or block whose type cannot be
// expanded (the reference throws a format error there); a well-formed DOM always exports.
[[nodiscard]] Result<ByteVector> exportValue(const Value& value);

} // namespace binjson2::legacy

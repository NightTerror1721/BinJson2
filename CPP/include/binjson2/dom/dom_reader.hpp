#pragma once

// Reads a value from the streaming Reader into the owning DOM (the C# BJReader.ReadValue and
// BJDomReader). The reader stays the single implementation of every format rule: this layer
// only dispatches on the peeked tag, calls the matching reader entry point and copies the
// returned views into owned DOM payloads.
//
// Limits, error codes and offsets are exactly the reader's: the DOM adds no check and no
// allocation before the reader has validated the value. Arrays and objects preserve their
// encoded order; the reader rejects duplicate object keys, so the DOM never sees one. Strings
// and binary are copied into the DOM (a streaming caller uses the zero-copy reader instead).
// Structs, blocks and extensions keep their raw bytes; when the reader was given a
// TypeRegistry, the registered type is attached and its size was already checked.
//
// The consuming reader (`Reader`) remains the hot path; this is the allocation-friendly tree
// layer (ADR 0008).

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/io/read_limits.hpp>

namespace binjson2 {

class Reader;
class TypeRegistry;

// Reads one complete value at the current position. On failure the reader is dead, like any
// failed read (ADR 0005).
[[nodiscard]] Result<Value> readValue(Reader& reader);

// Decodes one bare value (no container) with the given limits and optional registry, and
// rejects trailing bytes. The C# equivalent is BJValue.Decode(data, limits, types).
[[nodiscard]] Result<Value> decodeValue(Bytes data, ReadLimits limits = {},
                                        const TypeRegistry* types = nullptr);

} // namespace binjson2

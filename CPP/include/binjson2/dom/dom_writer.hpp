#pragma once

// Writes a DOM value through the canonical Writer (the C# BJDomWriter). Key order, array order,
// integer/float width and every payload are preserved, so a value read from a canonical
// document is written back byte for byte.
//
// Nothing here duplicates an encoding rule: scalars and registered-type payloads go through
// the Writer entry points, and a typed array's element stream is packed here because
// Writer::writeTypedArrayRaw takes the already-encoded element data by contract.
//
// Writer misuse (an exceeded maxDepth, a struct size that disagrees with the registry, an
// invalid writer option) is a programmer error, asserted in debug builds (ADR 0005).

#include <binjson2/core/types.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/io/writer_options.hpp>

namespace binjson2 {

class Writer;

// Writes `value` as one bare value at the current position of `writer`.
void writeValue(Writer& writer, const Value& value);

// Encodes `value` as one bare value with the given writer options.
[[nodiscard]] ByteVector encodeValue(const Value& value, WriterOptions options = WriterOptions{});

} // namespace binjson2

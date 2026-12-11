#pragma once

// Diagnostics over one bare BinJson 2 value: the canonical text and a value-by-value copy from a
// reader to a writer. The C# reference is BJCanonical.
//
// The canonical text is the notation of tools/gen_selftest.py, so a decoder and an encoder can be
// compared without depending on either one:
//
//   null | true | false | i:<int|uint> | f:<8 hex of the 4 f32 bits LE> |
//   d:<16 hex of the 8 f64 bits LE> | s:<hex utf8> | b:<hex> | g:<guid D lowercase> |
//   t:<ms> | [v,...] | {<hex key>=v,...} | ta:<element>[e,...] |
//   st:<id>:<hex> | bl:<id>:<size>:<count>:<hex> | ex:<id>:<hex>
//
// Typed arrays and registered types are raw: the text of a value does not depend on whether a
// registry knows its type. Strings are resolved through the string table, so an interned and a
// plain encoding of the same value have the same text.
//
// This is a read-only view: it adds no byte, no validation rule, no limit and no error code. A
// data error is the reader's own (code, limit, offset) as a Result (ADR 0005); nothing here
// throws for bad data.
//
// The text is not a format and the library never parses it. It is diagnostics/tooling output;
// the parser and the writer are unaffected.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/io/read_limits.hpp>

namespace binjson2 {

class Reader;
class TypeRegistry;
class Writer;

// The canonical text of the single root value in `data`, with `TrailingBytes` after it reported
// as an error like the C# BJCanonical.Dump. `types` only tightens the raw struct/block size
// checks (it is not owned and must outlive the call); it never changes the text.
[[nodiscard]] Result<String> canonicalDump(Bytes data, ReadLimits limits = {},
                                           const TypeRegistry* types = nullptr);

// Copies the next value from `reader` to `writer` through the public entry points. With
// `unknownCounts`, arrays and objects are opened with the unknown-count header (spec/FORMAT.md
// section 12.1); the bytes are otherwise the canonical ones.
//
// Scalars, strings (definitions and references resolved), binary, guid and timestamp are read
// and written one by one; typed arrays, structs, blocks and extensions go through readValue and
// writeValue, which keeps their payload exactly. The reader's first error is returned; the
// writer never reports a data error (ADR 0005 section 8). `finish()` remains the caller's step.
[[nodiscard]] Status transcode(Reader& reader, Writer& writer, bool unknownCounts = false);

} // namespace binjson2

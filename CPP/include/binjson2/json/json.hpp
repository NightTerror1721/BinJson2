#pragma once

// Text JSON for BinJson 2 values (spec/FORMAT.md, section 13). The C# reference is BJJson.
//
// `serializeJson` writes a DOM value; `parseJson` reads one back. The mapping is the one of
// section 13: integers stay integers, floats keep their precision, and binary, guids,
// timestamps and ambiguous 64-bit floats use the {"$...":...} forms, so a value converted to
// JSON and back is the same value (except NaN and infinities, which JSON cannot represent;
// see NonFinite).
//
// Input is UTF-8. JSON strings are Unicode, so an invalid UTF-8 sequence is JsonSyntax at
// the offending code point. Output is UTF-8 with non-ASCII characters written raw.
//
// Errors are values (ADR 0005): no exception crosses the boundary for a data error. A text
// error carries ErrorCode::JsonSyntax or LimitExceeded (or DuplicateKey, NumberOutOfRange,
// TypeMismatch, StructSizeMismatch for the forms that report them), a 0-based UTF-16
// code-unit offset into the text, and 1-based line and column. The offset, line and column
// count UTF-16 code units like the C# parser, so an astral character counts two. See
// docs/decisions/0009-text-json-api.md.
//
// `serializeJson` preconditions, asserted in debug builds (the C# InvalidOperationException
// family, ADR 0005 section 7): no NaN or infinity under NonFinite::Throw, and a tree no
// deeper than 1000 containers. There is no new ErrorCode for them.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/io/read_limits.hpp>
#include <binjson2/json/json_options.hpp>

namespace binjson2 {

// Writes `value` as JSON text.
[[nodiscard]] String serializeJson(const Value& value, const JsonOptions& options = {});

// Parses one JSON document (exactly one root value, optionally surrounded by whitespace).
[[nodiscard]] Result<Value> parseJson(StringView utf8, const ReadLimits& limits = {},
                                      const JsonOptions& options = {});

// The non-throwing form: true on success (and `error` is a default Error), false on failure
// (and `value` is null). `error` is only meaningful when the result is false.
[[nodiscard]] bool tryParseJson(StringView utf8, Value& value, Error& error,
                                const ReadLimits& limits = {},
                                const JsonOptions& options = {});

} // namespace binjson2

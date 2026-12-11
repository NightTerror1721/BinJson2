#pragma once

// Test-only bridge from the typed-notation vector model (typed_value.hpp) to the C++ writer.
//
// It turns the typed model into writer calls; it does not decide any canonical byte. Tags,
// varints and the canonical choices live inside binjson2::Writer. The one thing it builds
// itself is the data payload of a typed array and the packed record of a struct/block
// (spec/FORMAT.md, sections 6 and 7.1), because the vector model has no C++ struct type to bind
// the typed registry wrappers (PORT-012c) to.
//
// A malformed model (a typed-array element of the wrong kind, a struct record that does not
// match its registry layout, an integer outside the field's signed range) throws
// std::runtime_error: this is a test-support contract violation, not a format error.

#include <binjson2/io/writer.hpp>

#include "typed_value.hpp"
#include "vectors.hpp"

namespace test_support {

void writeTypedValue(binjson2::Writer& writer, const TypedValue& value, const VectorSet& set);

} // namespace test_support

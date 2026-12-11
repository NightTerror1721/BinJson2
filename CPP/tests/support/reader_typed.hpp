#pragma once

// Test-only bridge from the C++ reader to the typed-notation vector model (typed_value.hpp).
//
// It mirrors writer_typed.* in reverse: it peeks the tag of the next value and calls the
// matching reader entry point, building the TypedValue model the vectors compare against. Tags,
// varints and every format rule live inside binjson2::Reader; the one thing this file decodes
// itself is the *content* of a typed array's data and the fields of a struct/block record
// (spec/FORMAT.md, sections 6 and 7.1), because the vector model has no C++ struct type to bind
// the typed registry wrappers (PORT-012c) to.
//
// A reader failure is propagated as ReaderTypedError carrying binjson2::Error, so a conformance
// test can assert the code, limit and offset. A malformed vector or a record that does not
// match its registry layout throws std::runtime_error: that is a test-support error, never a
// format error, and nothing is normalized silently.

#include <binjson2/core/errors.hpp>
#include <binjson2/io/reader.hpp>

#include <stdexcept>
#include <utility>

#include "typed_value.hpp"
#include "vectors.hpp"

namespace test_support {

// The reader rejected the input. The stored Error is the value the reader returned, unchanged.
class ReaderTypedError final : public std::runtime_error {
public:
    explicit ReaderTypedError(binjson2::Error error);
    ReaderTypedError(const ReaderTypedError&) = default;
    ReaderTypedError& operator=(const ReaderTypedError&) = default;
    ReaderTypedError(ReaderTypedError&&) noexcept = default;
    ReaderTypedError& operator=(ReaderTypedError&&) noexcept = default;
    ~ReaderTypedError() override = default;

    [[nodiscard]] const binjson2::Error& error() const noexcept { return _error; }

private:
    binjson2::Error _error;
};

// Reads one whole value into the typed model. Throws ReaderTypedError on the first reader
// error, or std::runtime_error when the vector and its registry disagree.
[[nodiscard]] TypedValue readTypedValue(binjson2::Reader& reader, const VectorSet& set);

// Reads and validates one whole value through the public reader API without building a model.
// It follows the same tag dispatch as readTypedValue, so the invalid-input vectors exercise the
// same checks. Throws ReaderTypedError on the first reader error.
void consumeTypedValue(binjson2::Reader& reader);

} // namespace test_support

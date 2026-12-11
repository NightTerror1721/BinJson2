#pragma once

// Fills one packed struct record from a DOM value: the C# BJStructLayout.FromValue. An object
// with exactly the layout fields (in any order) or an array with one value per field in order
// is accepted; anything else is CustomTypeMismatch, and a field that cannot hold its value is
// TypeMismatch or NumberOutOfRange.
//
// This is the one implementation of the value -> record rule. StructLayout::setField owns the
// per-field type and range checks, and both this function and the streaming reader's tolerant
// struct read go through it; text JSON and Value::asStruct<T> call this function.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/types/struct_layout.hpp>

namespace binjson2 {

class Value;

// Precondition: record.size() >= layout.size() (asserted in debug builds).
[[nodiscard]] Status fillRecord(const StructLayout& layout, const Value& value,
                                MutableBytes record);

} // namespace binjson2

#pragma once

// Layout -> DOM conversion shared by StructValue::toObject and Block::toObjects, so the
// record-to-object rule exists once (spec/FORMAT.md, section 7.1). Internal to the DOM.

#include <binjson2/core/types.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/types/struct_layout.hpp>

namespace binjson2::detail {

// One field value as a DOM value, preserving the field type (bool, integer, float width and
// bits) exactly like the C# BJStructLayout.GetField result.
[[nodiscard]] Value fieldToValue(const FieldValue& field);

// One packed record as an object with one field per layout field, in layout order.
[[nodiscard]] Object recordToObject(const StructLayout& layout, Bytes record);

} // namespace binjson2::detail

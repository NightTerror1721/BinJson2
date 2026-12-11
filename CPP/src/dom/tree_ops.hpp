#pragma once

// Depth-limited tree operations shared by Value, Array and Object. This is an internal header:
// the recursion needs the complete payload classes, but the public headers only declare the
// user-facing entry points.
//
// MaxTreeDepth mirrors the C# BJValueComparer.MaxTreeDepth. A tree deeper than that (or one
// that contains itself) is a programmer error for deepClone/equals/hash/encode: it asserts in
// debug builds. The streaming reader cannot produce such a tree because its read limits cap
// the depth at ReadLimits::MaxDepthCap, and the C# InvalidOperationException maps to the
// documented precondition (ADR 0005).

#include <binjson2/dom/value.hpp>

#include <memory>

namespace binjson2 {
class Array;
class Object;
} // namespace binjson2

namespace binjson2::detail {

inline constexpr Size MaxTreeDepth = 1000;

[[nodiscard]] bool valuesEqual(const Value& left, const Value& right, Size depth);
[[nodiscard]] bool arraysEqual(const Array& left, const Array& right, Size depth);
[[nodiscard]] bool objectsEqual(const Object& left, const Object& right, Size depth);
[[nodiscard]] UInt64 valueHash(const Value& value, Size depth);
[[nodiscard]] Value cloneValue(const Value& value, Size depth);
[[nodiscard]] std::shared_ptr<Array> cloneArray(const Array& value, Size depth);
[[nodiscard]] std::shared_ptr<Object> cloneObject(const Object& value, Size depth);

} // namespace binjson2::detail

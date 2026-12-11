#pragma once

// An ordered list of DOM values (spec/FORMAT.md, section 3): element order is part of the
// value. The C# reference is BJArray.
//
// Mutable and shared. A Value that holds an array shares it, so a copy of the Value sees the
// same elements; `freeze()` makes the array and every reachable container read-only, and any
// later mutation is a programmer error (asserted in debug builds, ADR 0005). `deepClone()`
// returns a mutable copy.
//
// Preconditions, asserted in debug builds: every index is < size(), and no mutation happens
// on a frozen array.

#include <binjson2/dom/value.hpp>

#include <memory>
#include <span>
#include <vector>

namespace binjson2 {

class Array final {
public:
    Array() = default;
    explicit Array(Size capacity);
    Array(const Array&) = default;
    Array& operator=(const Array&) = default;
    Array(Array&&) noexcept = default;
    Array& operator=(Array&&) noexcept = default;
    ~Array() = default;

    [[nodiscard]] Size size() const noexcept { return _items.size(); }
    [[nodiscard]] bool empty() const noexcept { return _items.empty(); }
    [[nodiscard]] bool isFrozen() const noexcept { return _frozen; }

    // Element `index`. Precondition: index < size(). The reference is valid until the array is
    // mutated or destroyed.
    [[nodiscard]] const Value& at(Size index) const;
    // A read-only view of every element, in order. Invalidated by mutation.
    [[nodiscard]] std::span<const Value> items() const noexcept
    {
        return std::span<const Value>{_items.data(), _items.size()};
    }

    // Reserve room for `capacity` elements (never shrinks).
    void reserve(Size capacity);
    // Replaces element `index`. Precondition: index < size() and the array is mutable.
    void set(Size index, Value value);
    void add(Value value);
    // Inserts before `index`; index == size() appends. Precondition: index <= size().
    void insert(Size index, Value value);
    void removeAt(Size index);
    void clear();

    // Makes this array and every reachable container read-only.
    void freeze();
    [[nodiscard]] std::shared_ptr<Array> deepClone() const;
    [[nodiscard]] bool equals(const Array& other) const;

private:
    void ensureMutable() const noexcept { BINJSON2_ASSERT(!_frozen); }

    std::vector<Value> _items{};
    bool _frozen = false;
};

} // namespace binjson2

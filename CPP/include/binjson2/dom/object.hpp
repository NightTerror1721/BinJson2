#pragma once

// An insertion-ordered object with unique keys (spec/FORMAT.md, section 4). The C# reference
// is BJObject.
//
// Mutable and shared. Field order is part of the encoding and is preserved by readers, but two
// objects with the same fields in a different order are equal values. Lookups are linear; the
// C# reference builds a hash index from nine fields on, which is a private optimization the
// C++ port does not need to preserve (the streaming reader stays the hot path, ADR 0008).
//
// The getter `at(key)` returns the null value for a missing key, like the C# indexer.
// Preconditions, asserted in debug builds: index arguments are < size(), `add` is not called
// with an existing key, `append` is not called with an existing key, and no mutation happens
// on a frozen object.

#include <binjson2/dom/value.hpp>

#include <memory>
#include <span>
#include <vector>

namespace binjson2 {

class TypeRegistry;

class Object final {
public:
    // One field: the key and its value, in encoding order.
    struct Field final {
        String key{};
        Value value{};
    };

    // indexOf result for a key the object does not have (the C# -1).
    static constexpr Size Npos = static_cast<Size>(-1);

    Object() = default;
    explicit Object(Size capacity);
    Object(const Object&) = default;
    Object& operator=(const Object&) = default;
    Object(Object&&) noexcept = default;
    Object& operator=(Object&&) noexcept = default;
    ~Object() = default;

    [[nodiscard]] Size size() const noexcept { return _fields.size(); }
    [[nodiscard]] bool empty() const noexcept { return _fields.empty(); }
    [[nodiscard]] bool isFrozen() const noexcept { return _frozen; }

    // Precondition: index < size().
    [[nodiscard]] StringView keyAt(Size index) const;
    // Precondition: index < size(). The reference is valid until the object is mutated or
    // destroyed.
    [[nodiscard]] const Value& valueAt(Size index) const;
    // Every field in encoding order. Invalidated by mutation.
    [[nodiscard]] std::span<const Field> fields() const noexcept
    {
        return std::span<const Field>{_fields.data(), _fields.size()};
    }

    // The value of `key`, or the null value when it is missing. The reference is valid until
    // the object is mutated or destroyed.
    [[nodiscard]] const Value& at(StringView key) const;
    // Position of `key` in encoding order, or Npos.
    [[nodiscard]] Size indexOf(StringView key) const noexcept;
    [[nodiscard]] bool contains(StringView key) const noexcept { return indexOf(key) != Npos; }

    void reserve(Size capacity);
    // Adds a field. Precondition: the key is not present (asserted). Use `tryAdd` when the
    // presence is not known, or `set` to add or replace.
    void add(StringView key, Value value);
    // Adds a field and returns false, without changing the object, when the key exists.
    bool tryAdd(StringView key, Value value);
    // Replaces the value of an existing key in place, or appends a new field.
    void set(StringView key, Value value);
    // Removes a field and returns whether it existed.
    bool remove(StringView key);
    void clear();

    // Appends a field without checking for a duplicate. Precondition: the key is not present
    // and the object is mutable. This is the DOM-reader path: the reader has already rejected
    // duplicate keys, so a check would make building an object quadratic.
    void append(StringView key, Value value);

    // ------------------------------------------------------------------ typed struct access (defined in dom/typed_dom.hpp)

    // The field `key` as T (see Value::asStruct<T>), equal to at(key).asStruct<T>(types). A
    // missing key reads as null and fails the same way. This getter is a C++ convenience: the
    // C# BJObject offers only TryGetStruct<T>. Precondition, asserted: T is registered as a
    // struct.
    template <class T>
    [[nodiscard]] Result<T> getStruct(StringView key, const TypeRegistry& types) const;
    // getStruct<T>, or false with `value` set to T{} (the C# BJObject.TryGetStruct<T>).
    template <class T>
    [[nodiscard]] bool tryGetStruct(StringView key, const TypeRegistry& types, T& value) const;

    // Makes this object and every reachable container read-only.
    void freeze();
    [[nodiscard]] std::shared_ptr<Object> deepClone() const;
    [[nodiscard]] bool equals(const Object& other) const;

private:
    void ensureMutable() const noexcept { BINJSON2_ASSERT(!_frozen); }

    std::vector<Field> _fields{};
    bool _frozen = false;
};

} // namespace binjson2

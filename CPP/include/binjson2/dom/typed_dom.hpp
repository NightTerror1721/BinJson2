#pragma once

// Typed DOM access (the C# BJValue.FromStruct<T>/FromBlock<T>/FromExtension<T> and
// AsStruct<T>/TryGetStruct<T>, plus BJObject.TryGetStruct<T>). Object::getStruct<T> is a C++
// convenience equal to obj[key].asStruct<T>; the C# BJObject has no GetStruct<T>.
//
// These definitions live here rather than in value.hpp/object.hpp because they need the complete
// registered-type layer, while types/registry.hpp includes conversion/converter.hpp, which
// includes the DOM; splitting the definitions keeps the core headers acyclic. Include this
// header to use registered types from the DOM.
//
// A struct value resolves T through its own registered type (StructValue::as<T>(types)); any
// other value (an object with exactly the layout fields or an array with one value per field, as
// hand-written JSON gives) is converted through the layout by the one shared value -> record
// implementation, so there is no second copy of the field rules.

#include <binjson2/dom/block.hpp>
#include <binjson2/dom/extension.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_conversion.hpp>
#include <binjson2/dom/struct_value.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/types/registry.hpp>

#include <array>
#include <bit>
#include <memory>
#include <span>
#include <type_traits>
#include <utility>

namespace binjson2 {

namespace detail {

// A record buffer as T: sizeof(T) equals the layout size (a registration precondition), so the
// array holds the record exactly and bit_cast reads it without a default constructor.
template <class T>
[[nodiscard]] T recordBufferToValue(const std::array<Byte, sizeof(T)>& record) noexcept
{
    static_assert(std::is_trivially_copyable_v<T>,
                  "A typed struct must be trivially copyable (the C# unmanaged rule).");
    static_assert(sizeof(std::array<Byte, sizeof(T)>) == sizeof(T),
                  "The record buffer must have exactly sizeof(T) bytes.");
    return std::bit_cast<T>(record);
}

} // namespace detail

// ---------------------------------------------------------------------------- Value factories

template <class T>
Value Value::fromStruct(const T& value, const TypeRegistry& types)
{
    static_assert(std::is_trivially_copyable_v<T>,
                  "A typed struct must be trivially copyable (the C# unmanaged rule).");
    return structValue(
        std::make_shared<StructValue>(StructValue::fromTyped(types.getStruct<T>(), value)));
}

template <class T>
Value Value::fromBlock(std::span<const T> records, const TypeRegistry& types)
{
    static_assert(std::is_trivially_copyable_v<T>,
                  "A typed struct must be trivially copyable (the C# unmanaged rule).");
    return block(std::make_shared<Block>(Block::fromTyped(types.getStruct<T>(), records)));
}

template <class T>
Value Value::fromExtension(const T& value, const TypeRegistry& types)
{
    return extension(
        std::make_shared<Extension>(Extension::fromTyped(types.getExtension<T>(), value)));
}

// ---------------------------------------------------------------------------- Value accessors

template <class T>
Result<T> Value::asStruct(const TypeRegistry& types) const
{
    static_assert(std::is_trivially_copyable_v<T>,
                  "A typed struct must be trivially copyable (the C# unmanaged rule).");

    if (kind() == Kind::Struct)
    {
        const Result<const StructValue*> record = asStruct();
        if (!record)
        {
            return std::unexpected(record.error());
        }
        return (*record)->as<T>(types);
    }

    const RegisteredType& type = types.getStruct<T>();
    BINJSON2_ASSERT(type.size() == sizeof(T));
    std::array<Byte, sizeof(T)> record{};
    const Status status =
        fillRecord(type.layout(), *this, MutableBytes{record.data(), record.size()});
    if (!status)
    {
        return std::unexpected(status.error());
    }
    return detail::recordBufferToValue<T>(record);
}

template <class T>
bool Value::tryGetStruct(const TypeRegistry& types, T& value) const
{
    const Result<T> converted = asStruct<T>(types);
    if (!converted)
    {
        value = T{};
        return false;
    }
    value = *converted;
    return true;
}

// ---------------------------------------------------------------------------- Object accessors

template <class T>
Result<T> Object::getStruct(StringView key, const TypeRegistry& types) const
{
    return at(key).asStruct<T>(types);
}

template <class T>
bool Object::tryGetStruct(StringView key, const TypeRegistry& types, T& value) const
{
    return at(key).tryGetStruct(types, value);
}

} // namespace binjson2

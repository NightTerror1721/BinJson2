#pragma once

// The registered types an application teaches BinJson 2 (spec/FORMAT.md, section 7): structs
// with a layout and extensions whose payload an optional converter writes and reads. The C#
// reference is BJTypeRegistry plus BJRegisteredType, BJStructType<T> and BJExtensionType<T>.
//
// There is no global registry. Build one at start-up, register everything, seal it, and pass it
// to the writers (WriterOptions::withTypes) and readers (Reader's fourth argument, Document and
// decodeContainer). Without a registry, structs, blocks and extensions are opaque values and
// are written back unchanged.
//
// A registry is immutable after seal() and is shared by pointer. It is neither copyable nor
// movable: find() returns a pointer that stays valid for the lifetime of the registry, which a
// copy or move could silently invalidate. Registering after seal, a duplicate id/name/C++ type,
// or an id outside 1..2^31-1 is a caller error and asserts in debug builds (ADR 0005, section
// 7). Use canRegister()/canRegisterStruct<T>()/canRegisterExtension<T>() to validate
// configuration without triggering the precondition.
//
// Typed registration binds an entry to a C++ type without RTTI: each T has one token, the
// address of a function-local static in a function template (ADR 0010). The registry stores no
// converter by value; it stores the address of the caller's Converter<T>, which must outlive
// the registry (ADR 0010). The typed Writer/Reader wrappers are in io/writer_types.hpp and
// io/reader_types.hpp (ADR 0012); the typed DOM access is in dom/struct_value.hpp,
// dom/block.hpp and dom/extension.hpp.

#include <binjson2/conversion/converter.hpp>
#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/types/struct_layout.hpp>

#include <bit>
#include <deque>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace binjson2 {

namespace detail {

// One token per C++ type: the address of a function-local static in a function template is the
// same object in every translation unit (the linker merges the COMDAT), so it is a stable,
// cheap type key without RTTI. Never dereferenced; only compared.
template <class T>
[[nodiscard]] const void* typeToken() noexcept
{
    static const char Token = 0;
    return &Token;
}

} // namespace detail

enum class RegisteredKind : UInt8 {
    Struct = 1,
    Extension = 2,
};

// "Struct" or "Extension", the C# spelling used in diagnostics; empty for an invalid value.
[[nodiscard]] constexpr StringView registeredKindName(RegisteredKind kind) noexcept
{
    switch (kind)
    {
        case RegisteredKind::Struct: return "Struct";
        case RegisteredKind::Extension: return "Extension";
    }
    return {};
}

class TypeRegistry;

// One registry entry: an id, a name, a kind, for a struct its layout, and for a typed entry the
// C++ type token and the converter. Immutable after construction; only TypeRegistry creates and
// owns them.
class RegisteredType final {
public:
    RegisteredType(UInt32 id, String name, RegisteredKind kind, StructLayout layout = {},
                   const TypeRegistry* registry = nullptr, const void* typeKey = nullptr,
                   const void* converter = nullptr)
        : _id{id}, _name{std::move(name)}, _kind{kind}, _layout{std::move(layout)},
          _registry{registry}, _typeKey{typeKey}, _converter{converter}
    {
    }

    RegisteredType(const RegisteredType&) = default;
    RegisteredType& operator=(const RegisteredType&) = default;
    RegisteredType(RegisteredType&&) noexcept = default;
    RegisteredType& operator=(RegisteredType&&) noexcept = default;
    ~RegisteredType() = default;

    [[nodiscard]] UInt32 id() const noexcept { return _id; }
    [[nodiscard]] StringView name() const noexcept { return _name; }
    [[nodiscard]] RegisteredKind kind() const noexcept { return _kind; }
    // The layout of a struct; the empty layout for an extension.
    [[nodiscard]] const StructLayout& layout() const noexcept { return _layout; }
    // Record size of a struct; 0 for an extension.
    [[nodiscard]] Size size() const noexcept { return _layout.size(); }

    // The registry that owns this entry. Nested payloads of extensions are written and read with
    // it (the C# BJRegisteredType.Registry). Null only for an entry built by hand.
    [[nodiscard]] const TypeRegistry* registry() const noexcept { return _registry; }

    // The C++ type token of a typed registration, or nullptr for a raw one (ADR 0010).
    [[nodiscard]] const void* typeKey() const noexcept { return _typeKey; }
    // The type-erased address of the registered Converter<T>, or nullptr. Not owned.
    [[nodiscard]] const void* converter() const noexcept { return _converter; }
    // True when the payload is a bare value written by a converter (the C# PayloadIsValue).
    [[nodiscard]] bool payloadIsValue() const noexcept { return _converter != nullptr; }

    // True when this entry is bound to the C++ type T.
    template <class T>
    [[nodiscard]] bool isType() const noexcept
    {
        return _typeKey != nullptr && _typeKey == detail::typeToken<T>();
    }

    // The converter of this entry when it is bound to T, otherwise nullptr. Precondition: the
    // entry is an extension registered with that converter.
    template <class T>
    [[nodiscard]] const Converter<T>* converterAs() const noexcept
    {
        return isType<T>() ? static_cast<const Converter<T>*>(_converter) : nullptr;
    }

    // `Struct 1 "pt3"`, the C# BJRegisteredType.ToString() shape.
    [[nodiscard]] String toString() const;

private:
    UInt32 _id = 0;
    String _name{};
    RegisteredKind _kind = RegisteredKind::Struct;
    StructLayout _layout{};
    const TypeRegistry* _registry = nullptr;
    const void* _typeKey = nullptr;
    const void* _converter = nullptr;
};

class TypeRegistry final {
public:
    // Longest type name and the largest id, mirroring the C# limits.
    static constexpr Size MaxNameLength = 32;
    static constexpr UInt32 MaxId = 0x7FFFFFFFU;

    TypeRegistry() = default;
    TypeRegistry(const TypeRegistry&) = delete;
    TypeRegistry& operator=(const TypeRegistry&) = delete;
    TypeRegistry(TypeRegistry&&) = delete;
    TypeRegistry& operator=(TypeRegistry&&) = delete;
    ~TypeRegistry() = default;

    // [a-z0-9_]{1,32} and not a name of the format's own JSON tagged forms.
    [[nodiscard]] static bool isValidName(StringView name) noexcept;

    // True when registerStruct/registerExtension accept this id and name now: 1..MaxId, a valid
    // unused name and not sealed.
    [[nodiscard]] bool canRegister(UInt32 id, StringView name) const noexcept;

    // The whole precondition of registerStruct<T> without asserting: canRegister(id, name), T is
    // not registered yet, and isStructCompatible<T>(layout).
    template <class T>
    [[nodiscard]] bool canRegisterStruct(UInt32 id, StringView name,
                                         const StructLayout& layout) const noexcept
    {
        return canRegister(id, name) && isStructCompatible<T>(layout) && findByType<T>() == nullptr;
    }

    // The whole precondition of registerExtension<T> without asserting.
    template <class T>
    [[nodiscard]] bool canRegisterExtension(UInt32 id, StringView name) const noexcept
    {
        return canRegister(id, name) && findByType<T>() == nullptr;
    }

    // True when T can be a typed struct of `layout`: trivially copyable, sizeof(T) equals the
    // layout size, and the host is little-endian (the C# BJStructType<T> check plus the platform
    // rule). A caller can test configuration without triggering the precondition.
    template <class T>
    [[nodiscard]] static bool isStructCompatible(const StructLayout& layout) noexcept
    {
        if constexpr (!std::is_trivially_copyable_v<T>)
        {
            return false;
        }
        else
        {
            return sizeof(T) == layout.size() &&
                   std::endian::native == std::endian::little;
        }
    }

    // Preconditions, asserted: canRegister(id, name); a struct layout has at least one field.
    // The returned reference stays valid while the registry lives.
    const RegisteredType& registerStruct(UInt32 id, StringView name, StructLayout layout);
    const RegisteredType& registerExtension(UInt32 id, StringView name);

    // Registers a struct bound to T, whose memory layout is exactly the record: same fields, same
    // order, no padding (use a packed C++ struct). Preconditions, asserted: canRegisterStruct<T>
    // and a layout with at least one field. The caller promises the field order and padding, as
    // with the C# BJStructType<T>; a wrong size or a padding gap fails here, at start-up.
    template <class T>
    const RegisteredType& registerStruct(UInt32 id, StringView name, StructLayout layout)
    {
        static_assert(std::is_trivially_copyable_v<T>,
                      "A typed struct must be trivially copyable (the C# unmanaged rule).");
        BINJSON2_ASSERT(canRegisterStruct<T>(id, name, layout));
        BINJSON2_ASSERT(layout.fieldCount() > 0);
        return add(id, name, RegisteredKind::Struct, std::move(layout), detail::typeToken<T>(),
                   nullptr);
    }

    // Registers an extension bound to T whose payload `converter` writes and reads. Precondition,
    // asserted: canRegisterExtension<T>. The converter is not owned and must outlive the
    // registry (ADR 0010).
    template <class T>
    const RegisteredType& registerExtension(UInt32 id, StringView name,
                                            const Converter<T>& converter)
    {
        BINJSON2_ASSERT(canRegisterExtension<T>(id, name));
        return add(id, name, RegisteredKind::Extension, StructLayout{}, detail::typeToken<T>(),
                   &converter);
    }

    // Makes the registry immutable. Calling it again is harmless.
    void seal() noexcept { _sealed = true; }
    [[nodiscard]] bool isSealed() const noexcept { return _sealed; }

    // Number of registered types.
    [[nodiscard]] Size size() const noexcept { return _all.size(); }
    // Registered type `index` in registration order. Precondition: index < size().
    [[nodiscard]] const RegisteredType& at(Size index) const noexcept;

    // The type with `id`, or nullptr. Structs and extensions share the id space.
    [[nodiscard]] const RegisteredType* find(UInt32 id) const noexcept;
    // The struct with `id`, or nullptr (also when the id is an extension or unknown).
    [[nodiscard]] const RegisteredType* findStruct(UInt32 id) const noexcept;
    // The extension with `id`, or nullptr.
    [[nodiscard]] const RegisteredType* findExtension(UInt32 id) const noexcept;
    // The type named `name`, or nullptr.
    [[nodiscard]] const RegisteredType* findByName(StringView name) const noexcept;

    // The struct bound to T, or nullptr (also when T is registered as an extension).
    template <class T>
    [[nodiscard]] const RegisteredType* findStruct() const noexcept
    {
        const RegisteredType* type = findByType<T>();
        return type != nullptr && type->kind() == RegisteredKind::Struct ? type : nullptr;
    }

    // The extension bound to T, or nullptr.
    template <class T>
    [[nodiscard]] const RegisteredType* findExtension() const noexcept
    {
        const RegisteredType* type = findByType<T>();
        return type != nullptr && type->kind() == RegisteredKind::Extension ? type : nullptr;
    }

    // The struct bound to T. Precondition, asserted: it is registered as a struct (the C#
    // InvalidOperationException family); use findStruct<T>/tryGetStruct<T> to test instead.
    template <class T>
    [[nodiscard]] const RegisteredType& getStruct() const
    {
        const RegisteredType* type = findStruct<T>();
        BINJSON2_ASSERT(type != nullptr);
        return *type;
    }

    // The extension bound to T. Precondition, asserted: it is registered as an extension.
    template <class T>
    [[nodiscard]] const RegisteredType& getExtension() const
    {
        const RegisteredType* type = findExtension<T>();
        BINJSON2_ASSERT(type != nullptr);
        return *type;
    }

    // The struct bound to T, or nullptr; the non-asserting form of getStruct<T>.
    template <class T>
    [[nodiscard]] const RegisteredType* tryGetStruct() const noexcept
    {
        return findStruct<T>();
    }

    // The extension bound to T, or nullptr; the non-asserting form of getExtension<T>.
    template <class T>
    [[nodiscard]] const RegisteredType* tryGetExtension() const noexcept
    {
        return findExtension<T>();
    }

    // True when a raw struct or block record of `size` bytes may be written for `id`: an
    // unknown id, an extension id, or a matching struct layout. A known struct of another size
    // is a caller error; the writer asserts this predicate.
    [[nodiscard]] bool acceptsRecordSize(UInt32 id, Size size) const noexcept;

private:
    // Transparent hash so findByName can take a StringView without allocating a key.
    struct TextHash final {
        using is_transparent = void;

        [[nodiscard]] Size operator()(StringView text) const noexcept
        {
            return std::hash<StringView>{}(text);
        }
        [[nodiscard]] Size operator()(const String& text) const noexcept
        {
            return std::hash<StringView>{}(StringView{text});
        }
    };

    const RegisteredType& add(UInt32 id, StringView name, RegisteredKind kind, StructLayout layout,
                              const void* typeKey = nullptr, const void* converter = nullptr);

    // The entry bound to T in either kind, or nullptr.
    template <class T>
    [[nodiscard]] const RegisteredType* findByType() const noexcept
    {
        const auto entry = _byType.find(detail::typeToken<T>());
        return entry == _byType.end() ? nullptr : &_all[entry->second];
    }

    // Stable references: a deque never relocates its elements, so a pointer from find() stays
    // valid until the registry is destroyed. Insertion order is the diagnostic order.
    std::deque<RegisteredType> _all{};
    std::unordered_map<UInt32, Size> _byId{};
    std::unordered_map<String, Size, TextHash, std::equal_to<>> _byName{};
    // C++ type token -> index, for typed lookup and duplicate detection (ADR 0010).
    std::unordered_map<const void*, Size> _byType{};
    bool _sealed = false;
};

} // namespace binjson2

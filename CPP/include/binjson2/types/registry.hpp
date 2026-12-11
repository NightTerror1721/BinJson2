#pragma once

// The registered types an application teaches BinJson 2 (spec/FORMAT.md, section 7): structs
// with a layout and extensions with an opaque payload. The C# reference is BJTypeRegistry plus
// BJRegisteredType.
//
// There is no global registry. Build one at start-up, register everything, seal it, and pass it
// to the writers (WriterOptions::withTypes) and readers (Reader's fourth argument, Document and
// decodeContainer). Without a registry, structs, blocks and extensions are opaque values and
// are written back unchanged.
//
// A registry is immutable after seal() and is shared by pointer. It is neither copyable nor
// movable: find() returns a pointer that stays valid for the lifetime of the registry, which a
// copy or move could silently invalidate. Registering after seal, a duplicate id/name, or an id
// outside 1..2^31-1 is a caller error and asserts in debug builds (ADR 0005, section 7). Use
// canRegister() to validate configuration without triggering the precondition.
//
// Converter registration and the typed wrappers are PORT-012b; here an extension is an id and a
// name, and its payload is kept raw.

#include <binjson2/core/types.hpp>
#include <binjson2/types/struct_layout.hpp>

#include <deque>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace binjson2 {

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

// One registry entry: an id, a name, a kind and, for a struct, its layout. Immutable after
// construction; only TypeRegistry creates them.
class RegisteredType final {
public:
    RegisteredType(UInt32 id, String name, RegisteredKind kind, StructLayout layout = {})
        : _id{id}, _name{std::move(name)}, _kind{kind}, _layout{std::move(layout)}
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

    // `Struct 1 "pt3"`, the C# BJRegisteredType.ToString() shape.
    [[nodiscard]] String toString() const;

private:
    UInt32 _id = 0;
    String _name{};
    RegisteredKind _kind = RegisteredKind::Struct;
    StructLayout _layout{};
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

    // Preconditions, asserted: canRegister(id, name); a struct layout has at least one field.
    // The returned reference stays valid while the registry lives.
    const RegisteredType& registerStruct(UInt32 id, StringView name, StructLayout layout);
    const RegisteredType& registerExtension(UInt32 id, StringView name);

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

    const RegisteredType& add(UInt32 id, StringView name, RegisteredKind kind,
                              StructLayout layout);

    // Stable references: a deque never relocates its elements, so a pointer from find() stays
    // valid until the registry is destroyed. Insertion order is the diagnostic order.
    std::deque<RegisteredType> _all{};
    std::unordered_map<UInt32, Size> _byId{};
    std::unordered_map<String, Size, TextHash, std::equal_to<>> _byName{};
    bool _sealed = false;
};

} // namespace binjson2

#pragma once

// A registered extension (tag 11, spec/FORMAT.md, section 7.3): a type id and an opaque payload.
// The C# reference is BJExtension.
//
// Immutable. When the reader knew the type, `type()` returns the registered extension;
// otherwise the extension is opaque and is written back unchanged. The typed converters are
// PORT-012b; this layer keeps the payload raw.
//
// The registered type is not owned: the TypeRegistry must outlive every DOM value that
// references it.

#include <binjson2/core/types.hpp>

#include <memory>
#include <vector>

namespace binjson2 {

class RegisteredType;

class Extension final {
public:
    Extension() = delete;
    Extension(const Extension&) = default;
    Extension& operator=(const Extension&) = default;
    Extension(Extension&&) noexcept = default;
    Extension& operator=(Extension&&) noexcept = default;
    ~Extension() = default;

    // Copies the payload. Preconditions, asserted in debug builds: typeId is 1..2^31-1; when
    // `type` is given it is an extension with the same id.
    [[nodiscard]] static Extension fromRaw(UInt32 typeId, Bytes payload,
                                           const RegisteredType* type = nullptr);

    [[nodiscard]] UInt32 typeId() const noexcept { return _typeId; }
    // The registered type, or nullptr when the extension is opaque.
    [[nodiscard]] const RegisteredType* type() const noexcept { return _type; }
    [[nodiscard]] Bytes payload() const noexcept
    {
        return Bytes{_payload.data(), _payload.size()};
    }

    [[nodiscard]] bool equals(const Extension& other) const noexcept;
    [[nodiscard]] UInt64 hash() const noexcept;

    friend bool operator==(const Extension& left, const Extension& right) noexcept
    {
        return left.equals(right);
    }

private:
    Extension(UInt32 typeId, ByteVector payload, const RegisteredType* type) noexcept;

    UInt32 _typeId = 0;
    ByteVector _payload{};
    const RegisteredType* _type = nullptr;
};

} // namespace binjson2

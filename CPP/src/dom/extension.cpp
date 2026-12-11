#include <binjson2/dom/extension.hpp>

#include <binjson2/types/registry.hpp>

#include <algorithm>

namespace binjson2 {

namespace {

[[nodiscard]] UInt64 hashBytes(UInt32 typeId, Bytes data) noexcept
{
    UInt64 hash = static_cast<UInt64>(typeId) * 397 ^ data.size();
    for (const Byte byte : data)
    {
        hash = hash * 31 + byte;
    }
    return hash;
}

} // namespace

Extension::Extension(UInt32 typeId, ByteVector payload, const RegisteredType* type) noexcept
    : _typeId{typeId}, _payload{std::move(payload)}, _type{type}
{
}

Extension Extension::fromRaw(UInt32 typeId, Bytes payload, const RegisteredType* type)
{
    BINJSON2_ASSERT(typeId != 0 && typeId <= TypeRegistry::MaxId);
    if (type != nullptr)
    {
        BINJSON2_ASSERT(type->kind() == RegisteredKind::Extension);
        BINJSON2_ASSERT(type->id() == typeId);
    }

    ByteVector copy;
    if (!payload.empty())
    {
        copy.assign(payload.begin(), payload.end());
    }
    return Extension{typeId, std::move(copy), type};
}

bool Extension::equals(const Extension& other) const noexcept
{
    return this == &other ||
           (other._typeId == _typeId && other._payload.size() == _payload.size() &&
            std::equal(_payload.begin(), _payload.end(), other._payload.begin()));
}

UInt64 Extension::hash() const noexcept
{
    return hashBytes(_typeId, payload());
}

} // namespace binjson2

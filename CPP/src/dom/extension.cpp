#include <binjson2/dom/extension.hpp>

#include <binjson2/dom/dom_reader.hpp>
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

Result<Value> Extension::payloadAsValue(ReadLimits limits) const
{
    // The C# BJExtension.PayloadAsValue: a raw decode with the registry of the known type, so a
    // nested registered value resolves. An opaque extension decodes without one.
    const TypeRegistry* registry =
        _type != nullptr && _type->kind() == RegisteredKind::Extension ? _type->registry()
                                                                      : nullptr;
    return decodeValue(payload(), limits, registry);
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

// ---------------------------------------------------------------------------- typed errors

Error Extension::unknownTypeError() const
{
    return Error{ErrorCode::UnknownType,
                 "Extension " + std::to_string(_typeId) +
                     " was read without its type registered; use as<T>(registry)."};
}

Error Extension::typeMismatchError() const
{
    return Error{ErrorCode::CustomTypeMismatch,
                 "Extension " + std::to_string(_typeId) + " is " + _type->toString() +
                     ", not the requested C++ type."};
}

Error Extension::registryMismatchError(const RegisteredType& type) const
{
    return Error{ErrorCode::CustomTypeMismatch,
                 "Extension " + std::to_string(_typeId) + " is not " + type.toString() + "."};
}

} // namespace binjson2

#pragma once

// A registered extension (tag 11, spec/FORMAT.md, section 7.3): a type id and a payload. The C#
// reference is BJExtension (with BJExtensionType<T> and BJConverter<T> for the typed view).
//
// Immutable. When the reader knew the type, `type()` returns the registered extension;
// otherwise the extension is opaque and is written back unchanged. An extension with a
// converter keeps the encoded bare value as its payload and decodes it on demand (ADR 0010); an
// extension without one keeps raw bytes and JSON shows them as binary.
//
// The registered type is not owned: the TypeRegistry (and the converter it points at) must
// outlive every DOM value that references it.
//
// Typed access: fromTyped<T> encodes T through the type's converter into an independent,
// canonical, registry-aware payload root; as<T>()/as<T>(registry) decode it with a reader that
// carries the registry, including finish(); payloadAsValue() decodes the payload as a bare DOM
// value.

#include <binjson2/conversion/converter.hpp>
#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/io/read_limits.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/io/writer.hpp>
#include <binjson2/types/registry.hpp>

#include <utility>

namespace binjson2 {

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

    // Encodes `value` with the converter of `type`. Preconditions, asserted in debug builds:
    // `type` is an extension bound to T with a converter in a registry, and the converter writes
    // exactly one complete value (the C# BJExtension.Create<T>).
    template <class T>
    [[nodiscard]] static Extension fromTyped(const RegisteredType& type, const T& value)
    {
        BINJSON2_ASSERT(type.kind() == RegisteredKind::Extension);
        BINJSON2_ASSERT(type.isType<T>());
        BINJSON2_ASSERT(type.converter() != nullptr);
        BINJSON2_ASSERT(type.registry() != nullptr);

        Writer writer{WriterOptions::forPayload(type.registry())};
        static_cast<const Converter<T>*>(type.converter())->write(writer, value);
        BINJSON2_ASSERT(writer.isComplete());
        return Extension{type.id(), writer.takeBytes(), &type};
    }

    [[nodiscard]] UInt32 typeId() const noexcept { return _typeId; }
    // The registered type, or nullptr when the extension is opaque.
    [[nodiscard]] const RegisteredType* type() const noexcept { return _type; }
    [[nodiscard]] Bytes payload() const noexcept
    {
        return Bytes{_payload.data(), _payload.size()};
    }

    // Decodes the payload with the converter of its type. UnknownType when this value was read
    // without a registry; CustomTypeMismatch when the registered type is bound to another C++
    // type. The payload is decoded with the type's registry and `finish()` is applied.
    template <class T>
    [[nodiscard]] Result<T> as(ReadLimits limits = {}) const
    {
        if (_type == nullptr)
        {
            return std::unexpected(unknownTypeError());
        }
        if (!_type->isType<T>() || _type->converter() == nullptr)
        {
            return std::unexpected(typeMismatchError());
        }
        return decodeAs<T>(*_type, limits);
    }

    // Decodes the payload with the converter `types` has for T. Precondition, asserted in debug
    // builds: T is registered as an extension. CustomTypeMismatch for another id (the C#
    // BJExtension.As<T>(registry)).
    template <class T>
    [[nodiscard]] Result<T> as(const TypeRegistry& types, ReadLimits limits = {}) const
    {
        const RegisteredType& type = types.getExtension<T>();
        if (type.id() != _typeId)
        {
            return std::unexpected(registryMismatchError(type));
        }
        return decodeAs<T>(type, limits);
    }

    // The payload read as a bare BinJson 2 value, with the registry of the known type (for
    // extensions written by a converter). The C# BJExtension.PayloadAsValue.
    [[nodiscard]] Result<Value> payloadAsValue(ReadLimits limits = {}) const;

    [[nodiscard]] bool equals(const Extension& other) const noexcept;
    [[nodiscard]] UInt64 hash() const noexcept;

    friend bool operator==(const Extension& left, const Extension& right) noexcept
    {
        return left.equals(right);
    }

private:
    Extension(UInt32 typeId, ByteVector payload, const RegisteredType* type) noexcept;

    [[nodiscard]] Error unknownTypeError() const;
    [[nodiscard]] Error typeMismatchError() const;
    [[nodiscard]] Error registryMismatchError(const RegisteredType& type) const;

    // Precondition, asserted: `type` is bound to T and has a converter.
    template <class T>
    [[nodiscard]] Result<T> decodeAs(const RegisteredType& type, ReadLimits limits) const
    {
        const Converter<T>* converter = type.converterAs<T>();
        BINJSON2_ASSERT(converter != nullptr);

        Reader reader{payload(), limits, 0, type.registry()};
        Result<T> decoded = converter->read(reader);
        if (!decoded)
        {
            return std::unexpected(decoded.error());
        }
        if (const Status status = reader.finish(); !status)
        {
            return std::unexpected(status.error());
        }
        return std::move(*decoded);
    }

    UInt32 _typeId = 0;
    ByteVector _payload{};
    const RegisteredType* _type = nullptr;
};

} // namespace binjson2

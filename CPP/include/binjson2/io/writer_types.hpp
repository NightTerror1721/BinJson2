#pragma once

// Typed Writer overloads for registered types (the C# BJWriter.Types.cs): structs, blocks,
// extensions, converters and the Writable concepts of io/writer.hpp.
//
// The typed-array convenience overloads (the `writeArray(span<T>)` family and
// `writeTypedArray(const TypedArray&)`) are declared in io/writer.hpp and defined in
// src/io/writer.cpp next to the raw typed-array encoder; they are not registered-type
// operations, so they do not need this header's registry/converter includes.
//
// These definitions live here rather than in writer.hpp because they need the complete
// RegisteredType and Converter<T>, while conversion/converter.hpp needs a complete Writer (it
// builds one in toValue/fromValue). Splitting the definitions is what keeps the core headers
// acyclic; include this header to use registered types from a Writer.
//
// Every overload writes through the raw Writer entry points, so there is one encoding
// implementation and no second copy of the format. The preconditions are the C#
// ArgumentNullException/InvalidOperationException/ArgumentException family (ADR 0005): a type
// of the wrong kind, a record size that disagrees with T, a converter that writes zero or two
// values, or a lookup without a registry assert in debug builds and are undefined in release
// builds.

#include <binjson2/conversion/converter.hpp>
#include <binjson2/io/writer.hpp>
#include <binjson2/io/writer_options.hpp>
#include <binjson2/types/registry.hpp>

#include <cstddef>
#include <span>
#include <type_traits>

namespace binjson2 {

namespace detail {

// The bytes of a trivially copyable value, for the raw record entry points. A record is packed
// little-endian without padding, so the host must be little-endian (ADR 0010) and the caller
// promised that T is exactly the record.
template <class T>
[[nodiscard]] Bytes recordBytes(const T& value) noexcept
{
    return Bytes{reinterpret_cast<const Byte*>(&value), sizeof(T)};
}

} // namespace detail

template <class T>
void Writer::writeWithConverter(const T& value, const Converter<T>& converter)
{
    [[maybe_unused]] const Size depthBefore = depth();
    [[maybe_unused]] const Size markBefore = valueMark();
    converter.write(*this, value);
    BINJSON2_ASSERT(depth() == depthBefore && valueMark() == markBefore + 1);
}

template <class T>
void Writer::writeStruct(const RegisteredType& type, const T& value)
{
    static_assert(std::is_trivially_copyable_v<T>,
                  "A typed struct must be trivially copyable (the C# unmanaged rule).");
    BINJSON2_ASSERT(type.kind() == RegisteredKind::Struct);
    BINJSON2_ASSERT(type.isType<T>());
    BINJSON2_ASSERT(type.size() == sizeof(T));
    writeStructRaw(type.id(), detail::recordBytes(value));
}

template <class T>
void Writer::writeStruct(const T& value)
{
    BINJSON2_ASSERT(_options.types() != nullptr);
    writeStruct(_options.types()->getStruct<T>(), value);
}

template <class T>
void Writer::writeBlock(const RegisteredType& type, std::span<const T> records)
{
    static_assert(std::is_trivially_copyable_v<T>,
                  "A typed struct must be trivially copyable (the C# unmanaged rule).");
    BINJSON2_ASSERT(type.kind() == RegisteredKind::Struct);
    BINJSON2_ASSERT(type.isType<T>());
    BINJSON2_ASSERT(type.size() == sizeof(T));
    writeBlockRaw(
        type.id(), static_cast<UInt32>(type.size()), records.size(),
        Bytes{reinterpret_cast<const Byte*>(records.data()), records.size() * sizeof(T)});
}

template <class T>
void Writer::writeBlock(std::span<const T> records)
{
    BINJSON2_ASSERT(_options.types() != nullptr);
    writeBlock(_options.types()->getStruct<T>(), records);
}

template <class T>
void Writer::writeExtension(const RegisteredType& type, const T& value)
{
    BINJSON2_ASSERT(type.kind() == RegisteredKind::Extension);
    BINJSON2_ASSERT(type.isType<T>());
    const Converter<T>* converter = type.converterAs<T>();
    BINJSON2_ASSERT(converter != nullptr);
    BINJSON2_ASSERT(type.registry() != nullptr);

    // The C# BJWriter.WriteExtension<T> payload writer: an independent, canonical, non-interned
    // root that carries the registry so nested registered values resolve (section 7.3).
    Writer payload{WriterOptions::forPayload(type.registry())};
    converter->write(payload, value);
    BINJSON2_ASSERT(payload.isComplete());
    writeExtensionRaw(type.id(), payload.writtenBytes());
}

template <class T>
void Writer::writeExtension(const T& value)
{
    BINJSON2_ASSERT(_options.types() != nullptr);
    writeExtension(_options.types()->getExtension<T>(), value);
}

template <class T>
void Writer::writeField(StringView keyText, const T& value, const Converter<T>& converter)
{
    key(keyText);
    writeWithConverter(value, converter);
}

} // namespace binjson2

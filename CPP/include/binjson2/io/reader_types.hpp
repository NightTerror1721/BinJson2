#pragma once

// Typed Reader overloads for registered types (the C# BJReader.Types.cs): structs (including the
// tolerant object/array forms), blocks, block-into, extensions and converters.
//
// The C# typed-array convenience overloads (`ReadInt32Array`, `ReadSingleArrayInto`,
// `ReadDoubleArray`, ...) are not here: they are `PORT-012d`. `readTypedArray` and the DOM
// `TypedArray` already cover the format; the typed layer in this header is the registered-type
// surface only.
//
// These definitions live here rather than in reader.hpp because they need the complete
// RegisteredType and Converter<T>, while conversion/converter.hpp needs a complete Reader.
// Splitting the definitions keeps the core headers acyclic; include this header to use
// registered types from a Reader.
//
// The format checks are the reader's own (io/reader.cpp): these templates only resolve T, size
// the destination and copy the record. A missing registry lookup or a type registered as
// another kind is the C# InvalidOperationException family and a precondition (ADR 0005):
// asserted in debug builds, undefined in release builds. A too-small readBlockInto destination
// is the one caller-buffer condition reported as a value (ErrorCode::None, position unchanged).

#include <binjson2/conversion/converter.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/types/registry.hpp>

#include <array>
#include <bit>
#include <cstddef>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace binjson2 {

namespace detail {

// A record as a value. sizeof(T) must equal the layout size (a registration precondition), so
// the array has the record's exact bytes; bit_cast reads them without a default constructor or
// an aliasing cast.
template <class T>
[[nodiscard]] T recordToValue(const std::array<Byte, sizeof(T)>& record) noexcept
{
    static_assert(std::is_trivially_copyable_v<T>,
                  "A typed struct must be trivially copyable (the C# unmanaged rule).");
    static_assert(sizeof(std::array<Byte, sizeof(T)>) == sizeof(T),
                  "The record buffer must have exactly sizeof(T) bytes.");
    return std::bit_cast<T>(record);
}

} // namespace detail

template <class T>
Result<T> Reader::readStruct()
{
    static_assert(std::is_trivially_copyable_v<T>,
                  "A typed struct must be trivially copyable (the C# unmanaged rule).");
    BINJSON2_ASSERT(_types != nullptr);
    return readStruct<T>(_types->getStruct<T>());
}

template <class T>
Result<T> Reader::readStruct(const RegisteredType& type)
{
    static_assert(std::is_trivially_copyable_v<T>,
                  "A typed struct must be trivially copyable (the C# unmanaged rule).");
    BINJSON2_ASSERT(type.kind() == RegisteredKind::Struct);
    BINJSON2_ASSERT(type.isType<T>());
    BINJSON2_ASSERT(type.size() == sizeof(T));

    std::array<Byte, sizeof(T)> record{};
    const Status status = readStructInto(type, MutableBytes{record.data(), record.size()});
    if (!status)
    {
        return std::unexpected(status.error());
    }
    return detail::recordToValue<T>(record);
}

template <class T>
Result<std::vector<T>> Reader::readBlock()
{
    static_assert(std::is_trivially_copyable_v<T>,
                  "A typed struct must be trivially copyable (the C# unmanaged rule).");
    BINJSON2_ASSERT(_types != nullptr);
    return readBlock<T>(_types->getStruct<T>());
}

template <class T>
Result<std::vector<T>> Reader::readBlock(const RegisteredType& type)
{
    static_assert(std::is_trivially_copyable_v<T>,
                  "A typed struct must be trivially copyable (the C# unmanaged rule).");
    BINJSON2_ASSERT(type.kind() == RegisteredKind::Struct);
    BINJSON2_ASSERT(type.isType<T>());
    BINJSON2_ASSERT(type.size() == sizeof(T));

    const Result<BlockPlan> plan = planBlock(type);
    if (!plan)
    {
        return std::unexpected(plan.error());
    }

    // The header already bounded count by ContainerCount and the records by BinaryBytes, so the
    // allocation below is bounded before it happens.
    std::vector<T> records(plan->count);
    const Status status = copyBlockRecords(
        *plan, MutableBytes{reinterpret_cast<Byte*>(records.data()),
                            records.size() * sizeof(T)});
    if (!status)
    {
        return std::unexpected(status.error());
    }
    return records;
}

template <class T>
Result<Size> Reader::readBlockInto(std::span<T> destination)
{
    static_assert(std::is_trivially_copyable_v<T>,
                  "A typed struct must be trivially copyable (the C# unmanaged rule).");
    BINJSON2_ASSERT(_types != nullptr);
    return readBlockInto<T>(_types->getStruct<T>(), destination);
}

template <class T>
Result<Size> Reader::readBlockInto(const RegisteredType& type, std::span<T> destination)
{
    static_assert(std::is_trivially_copyable_v<T>,
                  "A typed struct must be trivially copyable (the C# unmanaged rule).");
    BINJSON2_ASSERT(type.kind() == RegisteredKind::Struct);
    BINJSON2_ASSERT(type.isType<T>());
    BINJSON2_ASSERT(type.size() == sizeof(T));

    const Result<BlockPlan> plan = planBlock(type);
    if (!plan)
    {
        return std::unexpected(plan.error());
    }
    if (plan->count > destination.size())
    {
        // planBlock left the position at the block's tag: nothing was consumed.
        return std::unexpected(destinationTooSmall(plan->count, destination.size()));
    }

    const Status status = copyBlockRecords(
        *plan, MutableBytes{reinterpret_cast<Byte*>(destination.data()), plan->total});
    if (!status)
    {
        return std::unexpected(status.error());
    }
    return plan->count;
}

template <class T>
Result<T> Reader::readExtension()
{
    BINJSON2_ASSERT(_types != nullptr);
    return readExtension<T>(_types->getExtension<T>());
}

template <class T>
Result<T> Reader::readExtension(const RegisteredType& type)
{
    BINJSON2_ASSERT(type.kind() == RegisteredKind::Extension);
    BINJSON2_ASSERT(type.isType<T>());
    const Converter<T>* converter = type.converterAs<T>();
    BINJSON2_ASSERT(converter != nullptr);

    const Result<ExtensionPlan> plan = planExtension(type);
    if (!plan)
    {
        return failed<T>();
    }

    // The C# nested reader: the payload's own bytes, the same limits, an absolute payload
    // offset, and the type's registry so nested registered values resolve.
    Reader nested{plan->payload, _limits,
                  _baseOffset + static_cast<Int64>(plan->payloadStart), type.registry()};
    const Result<T> decoded = converter->read(nested);
    if (!decoded)
    {
        // The nested reader's error already carries the absolute offset and its own path; the
        // outer reader becomes dead too, like a failed read of any value.
        _error = decoded.error();
        return std::unexpected(decoded.error());
    }
    if (const Status status = nested.finish(); !status)
    {
        _error = status.error();
        return std::unexpected(status.error());
    }
    if (const Status status = finishExtension(*plan); !status)
    {
        return std::unexpected(status.error());
    }
    return decoded;
}

template <class T>
Result<T> Reader::readWithConverter(const Converter<T>& converter)
{
    [[maybe_unused]] const Size depthBefore = depth();
    [[maybe_unused]] const Size remainingBefore = remainingValues();
    Result<T> value = converter.read(*this);
    if (!value)
    {
        return value;
    }
    BINJSON2_ASSERT(depth() == depthBefore && remainingBefore > 0 &&
                    remainingValues() == remainingBefore - 1);
    return value;
}

} // namespace binjson2

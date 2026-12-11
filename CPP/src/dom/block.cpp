#include <binjson2/dom/block.hpp>

#include <binjson2/dom/object.hpp>
#include <binjson2/types/registry.hpp>

#include <dom/struct_fields.hpp>

#include <algorithm>
#include <memory>

namespace binjson2 {

namespace {

[[nodiscard]] UInt64 hashBytes(UInt32 typeId, Size count, Bytes data) noexcept
{
    UInt64 hash = static_cast<UInt64>(typeId) * 397 ^ data.size();
    for (const Byte byte : data)
    {
        hash = hash * 31 + byte;
    }
    return hash * 31 + count;
}

} // namespace

Block::Block(UInt32 typeId, UInt32 recordSize, Size count, ByteVector data,
             const RegisteredType* type) noexcept
    : _typeId{typeId}, _recordSize{recordSize}, _count{count}, _data{std::move(data)},
      _type{type}
{
}

Block Block::fromRaw(UInt32 typeId, UInt32 recordSize, Size count, Bytes data,
                     const RegisteredType* type)
{
    BINJSON2_ASSERT(typeId != 0 && typeId <= TypeRegistry::MaxId);
    // Overflow-safe: a zero record size allows any count but holds no bytes.
    BINJSON2_ASSERT(recordSize == 0 ? data.empty()
                                    : (data.size() % recordSize == 0 &&
                                       data.size() / recordSize == count));
    if (type != nullptr)
    {
        BINJSON2_ASSERT(type->kind() == RegisteredKind::Struct);
        BINJSON2_ASSERT(type->id() == typeId);
        BINJSON2_ASSERT(type->size() == recordSize);
    }

    ByteVector copy;
    if (!data.empty())
    {
        copy.assign(data.begin(), data.end());
    }
    return Block{typeId, recordSize, count, std::move(copy), type};
}

Bytes Block::record(Size index) const noexcept
{
    BINJSON2_ASSERT(index < _count);
    if (_recordSize == 0)
    {
        // A zero record size is legal for an opaque block; never form a pointer from an empty
        // buffer.
        return Bytes{};
    }
    const Size offset = index * static_cast<Size>(_recordSize);
    return Bytes{_data.data() + offset, static_cast<Size>(_recordSize)};
}

Result<Array> Block::toObjects() const
{
    if (_type == nullptr)
    {
        return std::unexpected(unknownTypeError());
    }

    const StructLayout& layout = _type->layout();
    Array array{_count};
    for (Size index = 0; index < _count; ++index)
    {
        Object object = detail::recordToObject(layout, record(index));
        array.add(Value::object(std::make_shared<Object>(std::move(object))));
    }
    return array;
}

bool Block::equals(const Block& other) const noexcept
{
    return this == &other ||
           (other._typeId == _typeId && other._recordSize == _recordSize &&
            other._count == _count && other._data.size() == _data.size() &&
            std::equal(_data.begin(), _data.end(), other._data.begin()));
}

UInt64 Block::hash() const noexcept
{
    return hashBytes(_typeId, _count, data());
}

// ---------------------------------------------------------------------------- typed errors

Error Block::unknownTypeError() const
{
    return Error{ErrorCode::UnknownType,
                 "Block of " + std::to_string(_typeId) +
                     " was read without its type registered; use toArray<T>(registry)."};
}

Error Block::typeMismatchError() const
{
    return Error{ErrorCode::CustomTypeMismatch,
                 "Block of " + _type->toString() + ", not the requested C++ type."};
}

Error Block::registryMismatchError(const RegisteredType& type) const
{
    return Error{ErrorCode::CustomTypeMismatch,
                 "Block of " + std::to_string(_typeId) + " is not " + type.toString() + "."};
}

Error Block::recordSizeMismatchError(const RegisteredType& type) const
{
    return Error{ErrorCode::StructSizeMismatch,
                 "Block of " + std::to_string(_typeId) + " has records of " +
                     std::to_string(_recordSize) + " bytes, " + type.toString() + " " +
                     std::to_string(type.size()) + "."};
}

} // namespace binjson2

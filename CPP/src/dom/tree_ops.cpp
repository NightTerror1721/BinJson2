#include <dom/tree_ops.hpp>

#include <binjson2/dom/array.hpp>
#include <binjson2/dom/block.hpp>
#include <binjson2/dom/extension.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/struct_value.hpp>
#include <binjson2/dom/typed_array.hpp>

#include <algorithm>
#include <memory>

namespace binjson2::detail {

namespace {

void checkDepth([[maybe_unused]] Size depth) noexcept
{
    // The C# CheckDepth throws InvalidOperationException; misuse is a documented precondition
    // here (ADR 0005), asserted in debug builds.
    BINJSON2_ASSERT(depth <= MaxTreeDepth);
}

[[nodiscard]] UInt64 hashBytes(Bytes data) noexcept
{
    UInt64 hash = data.size();
    for (const Byte byte : data)
    {
        hash = hash * 31 + byte;
    }
    return hash;
}

[[nodiscard]] UInt64 hashText(StringView text) noexcept
{
    UInt64 hash = text.size();
    for (const char character : text)
    {
        hash = hash * 31 + static_cast<UInt64>(static_cast<Byte>(character));
    }
    return hash;
}

} // namespace

bool valuesEqual(const Value& left, const Value& right, Size depth)
{
    if (left.kind() != right.kind())
    {
        return false;
    }

    switch (left.kind())
    {
        case Value::Kind::Null:
            return true;
        case Value::Kind::Bool:
        case Value::Kind::Timestamp:
            return left.bits() == right.bits();
        case Value::Kind::Integer:
        case Value::Kind::Float:
            return left.numberKind() == right.numberKind() && left.bits() == right.bits();
        case Value::Kind::String:
            return *left.asString() == *right.asString();
        case Value::Kind::Binary:
        {
            const Bytes a = *left.asBinary();
            const Bytes b = *right.asBinary();
            return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin());
        }
        case Value::Kind::Guid:
            return *left.asGuid() == *right.asGuid();
        case Value::Kind::Array:
        {
            Array* a = *left.asArray();
            Array* b = *right.asArray();
            return arraysEqual(*a, *b, depth + 1);
        }
        case Value::Kind::Object:
        {
            Object* a = *left.asObject();
            Object* b = *right.asObject();
            return objectsEqual(*a, *b, depth + 1);
        }
        case Value::Kind::TypedArray:
            return (*left.asTypedArray())->equals(**right.asTypedArray());
        case Value::Kind::Struct:
            return (*left.asStruct())->equals(**right.asStruct());
        case Value::Kind::Block:
            return (*left.asBlock())->equals(**right.asBlock());
        case Value::Kind::Extension:
            return (*left.asExtension())->equals(**right.asExtension());
    }
    return false;
}

bool arraysEqual(const Array& left, const Array& right, Size depth)
{
    if (&left == &right)
    {
        return true;
    }
    checkDepth(depth);
    if (left.size() != right.size())
    {
        return false;
    }
    for (Size index = 0; index < left.size(); ++index)
    {
        if (!valuesEqual(left.at(index), right.at(index), depth))
        {
            return false;
        }
    }
    return true;
}

bool objectsEqual(const Object& left, const Object& right, Size depth)
{
    if (&left == &right)
    {
        return true;
    }
    checkDepth(depth);
    if (left.size() != right.size())
    {
        return false;
    }
    for (const Object::Field& field : left.fields())
    {
        const Size index = right.indexOf(field.key);
        if (index == Object::Npos || !valuesEqual(field.value, right.valueAt(index), depth))
        {
            return false;
        }
    }
    return true;
}

UInt64 valueHash(const Value& value, Size depth)
{
    checkDepth(depth);
    UInt64 hash = static_cast<UInt64>(value.kind()) * 397;

    switch (value.kind())
    {
        case Value::Kind::Null:
            return hash;
        case Value::Kind::Bool:
        case Value::Kind::Timestamp:
        case Value::Kind::Integer:
        case Value::Kind::Float:
            return hash ^ (static_cast<UInt64>(value.numberKind()) * 31) ^ value.bits();
        case Value::Kind::String:
            return hash ^ hashText(*value.asString());
        case Value::Kind::Binary:
            return hash ^ hashBytes(*value.asBinary());
        case Value::Kind::Guid:
            return hash ^ (*value.asGuid()).hash();
        case Value::Kind::Array:
        {
            const Array* array = *value.asArray();
            UInt64 fields = array->size();
            for (const Value& item : array->items())
            {
                fields = fields * 31 + valueHash(item, depth + 1);
            }
            return hash ^ fields;
        }
        case Value::Kind::Object:
        {
            // Order-independent: a sum of per-field hashes.
            const Object* object = *value.asObject();
            UInt64 fields = object->size();
            for (const Object::Field& field : object->fields())
            {
                fields += hashText(field.key) * 31 ^ valueHash(field.value, depth + 1);
            }
            return hash ^ fields;
        }
        case Value::Kind::TypedArray:
            return hash ^ (*value.asTypedArray())->hash();
        case Value::Kind::Struct:
            return hash ^ (*value.asStruct())->hash();
        case Value::Kind::Block:
            return hash ^ (*value.asBlock())->hash();
        case Value::Kind::Extension:
            return hash ^ (*value.asExtension())->hash();
    }
    return hash;
}

Value cloneValue(const Value& value, Size depth)
{
    switch (value.kind())
    {
        case Value::Kind::Array:
        {
            const Array* array = *value.asArray();
            return Value::array(cloneArray(*array, depth + 1));
        }
        case Value::Kind::Object:
        {
            const Object* object = *value.asObject();
            return Value::object(cloneObject(*object, depth + 1));
        }
        default:
            // Immutable payload: sharing it is observationally identical to a copy.
            return value;
    }
}

std::shared_ptr<Array> cloneArray(const Array& value, Size depth)
{
    checkDepth(depth);
    auto copy = std::make_shared<Array>(value.size());
    for (const Value& item : value.items())
    {
        copy->add(cloneValue(item, depth));
    }
    return copy;
}

std::shared_ptr<Object> cloneObject(const Object& value, Size depth)
{
    checkDepth(depth);
    auto copy = std::make_shared<Object>(value.size());
    for (const Object::Field& field : value.fields())
    {
        copy->append(field.key, cloneValue(field.value, depth));
    }
    return copy;
}

} // namespace binjson2::detail

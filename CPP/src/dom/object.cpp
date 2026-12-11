#include <binjson2/dom/object.hpp>

#include <dom/tree_ops.hpp>

#include <cstddef>
#include <utility>

namespace binjson2 {

Object::Object(Size capacity)
{
    _fields.reserve(capacity);
}

StringView Object::keyAt(Size index) const
{
    BINJSON2_ASSERT(index < _fields.size());
    return StringView{_fields[index].key};
}

const Value& Object::valueAt(Size index) const
{
    BINJSON2_ASSERT(index < _fields.size());
    return _fields[index].value;
}

const Value& Object::at(StringView key) const
{
    const Size index = indexOf(key);
    if (index != Npos)
    {
        return _fields[index].value;
    }
    // The C# getter returns BJValue.Null for a missing key. A shared immutable null keeps the
    // getter allocation- and refcount-free.
    static const Value MissingValue{};
    return MissingValue;
}

Size Object::indexOf(StringView key) const noexcept
{
    for (Size index = 0; index < _fields.size(); ++index)
    {
        if (StringView{_fields[index].key} == key)
        {
            return index;
        }
    }
    return Npos;
}

void Object::reserve(Size capacity)
{
    _fields.reserve(capacity);
}

void Object::add(StringView key, Value value)
{
    ensureMutable();
    BINJSON2_ASSERT(indexOf(key) == Npos);
    append(key, std::move(value));
}

bool Object::tryAdd(StringView key, Value value)
{
    ensureMutable();
    if (indexOf(key) != Npos)
    {
        return false;
    }
    append(key, std::move(value));
    return true;
}

void Object::set(StringView key, Value value)
{
    ensureMutable();
    const Size index = indexOf(key);
    if (index != Npos)
    {
        _fields[index].value = std::move(value);
        return;
    }
    append(key, std::move(value));
}

bool Object::remove(StringView key)
{
    ensureMutable();
    const Size index = indexOf(key);
    if (index == Npos)
    {
        return false;
    }
    _fields.erase(_fields.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

void Object::clear()
{
    ensureMutable();
    _fields.clear();
}

void Object::append(StringView key, Value value)
{
    ensureMutable();
    _fields.push_back(Field{String{key}, std::move(value)});
}

void Object::freeze()
{
    if (_frozen)
    {
        return;
    }
    // Mark before visiting the children so a cycle terminates (the C# BJObject.Freeze order).
    _frozen = true;
    for (Field& field : _fields)
    {
        field.value.freeze();
    }
}

std::shared_ptr<Object> Object::deepClone() const
{
    return detail::cloneObject(*this, 0);
}

bool Object::equals(const Object& other) const
{
    return detail::objectsEqual(*this, other, 0);
}

} // namespace binjson2

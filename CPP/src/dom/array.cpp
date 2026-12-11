#include <binjson2/dom/array.hpp>

#include <dom/tree_ops.hpp>

#include <cstddef>
#include <utility>

namespace binjson2 {

Array::Array(Size capacity)
{
    _items.reserve(capacity);
}

const Value& Array::at(Size index) const
{
    BINJSON2_ASSERT(index < _items.size());
    return _items[index];
}

void Array::reserve(Size capacity)
{
    _items.reserve(capacity);
}

void Array::set(Size index, Value value)
{
    ensureMutable();
    BINJSON2_ASSERT(index < _items.size());
    _items[index] = std::move(value);
}

void Array::add(Value value)
{
    ensureMutable();
    _items.push_back(std::move(value));
}

void Array::insert(Size index, Value value)
{
    ensureMutable();
    BINJSON2_ASSERT(index <= _items.size());
    _items.insert(_items.begin() + static_cast<std::ptrdiff_t>(index), std::move(value));
}

void Array::removeAt(Size index)
{
    ensureMutable();
    BINJSON2_ASSERT(index < _items.size());
    _items.erase(_items.begin() + static_cast<std::ptrdiff_t>(index));
}

void Array::clear()
{
    ensureMutable();
    _items.clear();
}

void Array::freeze()
{
    if (_frozen)
    {
        return;
    }
    // Mark before visiting the children so a cycle terminates (the C# BJArray.Freeze order).
    _frozen = true;
    for (Value& item : _items)
    {
        item.freeze();
    }
}

std::shared_ptr<Array> Array::deepClone() const
{
    return detail::cloneArray(*this, 0);
}

bool Array::equals(const Array& other) const
{
    return detail::arraysEqual(*this, other, 0);
}

} // namespace binjson2

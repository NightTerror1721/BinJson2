#include <binjson2/types/registry.hpp>

#include <array>
#include <utility>

namespace binjson2 {

namespace {

// Names of the JSON tagged forms of the format itself (spec/FORMAT.md, section 6).
constexpr std::array<StringView, 8> ReservedNames{
    "bin", "guid", "time", "f64", "arr", "struct", "block", "ext",
};

} // namespace

// ---------------------------------------------------------------------------- RegisteredType

String RegisteredType::toString() const
{
    return String{registeredKindName(_kind)} + " " + std::to_string(_id) + " \"" + _name + "\"";
}

// ---------------------------------------------------------------------------- TypeRegistry

bool TypeRegistry::isValidName(StringView name) noexcept
{
    if (name.empty() || name.size() > MaxNameLength)
    {
        return false;
    }
    for (const char character : name)
    {
        if (!((character >= 'a' && character <= 'z') ||
              (character >= '0' && character <= '9') || character == '_'))
        {
            return false;
        }
    }
    for (const StringView reserved : ReservedNames)
    {
        if (reserved == name)
        {
            return false;
        }
    }
    return true;
}

bool TypeRegistry::canRegister(UInt32 id, StringView name) const noexcept
{
    return !_sealed && id >= 1 && id <= MaxId && isValidName(name) &&
           _byId.find(id) == _byId.end() && _byName.find(name) == _byName.end();
}

const RegisteredType& TypeRegistry::registerStruct(UInt32 id, StringView name, StructLayout layout)
{
    BINJSON2_ASSERT(canRegister(id, name));
    BINJSON2_ASSERT(layout.fieldCount() > 0);
    return add(id, name, RegisteredKind::Struct, std::move(layout));
}

const RegisteredType& TypeRegistry::registerExtension(UInt32 id, StringView name)
{
    BINJSON2_ASSERT(canRegister(id, name));
    return add(id, name, RegisteredKind::Extension, StructLayout{});
}

const RegisteredType& TypeRegistry::at(Size index) const noexcept
{
    BINJSON2_ASSERT(index < _all.size());
    return _all[index];
}

const RegisteredType* TypeRegistry::find(UInt32 id) const noexcept
{
    const auto entry = _byId.find(id);
    return entry == _byId.end() ? nullptr : &_all[entry->second];
}

const RegisteredType* TypeRegistry::findStruct(UInt32 id) const noexcept
{
    const RegisteredType* type = find(id);
    return type != nullptr && type->kind() == RegisteredKind::Struct ? type : nullptr;
}

const RegisteredType* TypeRegistry::findExtension(UInt32 id) const noexcept
{
    const RegisteredType* type = find(id);
    return type != nullptr && type->kind() == RegisteredKind::Extension ? type : nullptr;
}

const RegisteredType* TypeRegistry::findByName(StringView name) const noexcept
{
    const auto entry = _byName.find(name);
    return entry == _byName.end() ? nullptr : &_all[entry->second];
}

bool TypeRegistry::acceptsRecordSize(UInt32 id, Size size) const noexcept
{
    const RegisteredType* type = find(id);
    return type == nullptr || type->kind() != RegisteredKind::Struct || type->size() == size;
}

const RegisteredType& TypeRegistry::add(UInt32 id, StringView name, RegisteredKind kind,
                                        StructLayout layout, const void* typeKey,
                                        const void* converter)
{
    _all.emplace_back(id, String{name}, kind, std::move(layout), this, typeKey, converter);
    const Size index = _all.size() - 1;
    _byId.emplace(id, index);
    _byName.emplace(String{name}, index);
    if (typeKey != nullptr)
    {
        _byType.emplace(typeKey, index);
    }
    return _all.back();
}

} // namespace binjson2

#include <binjson2/json/json_options.hpp>

#include <binjson2/types/registry.hpp>

namespace binjson2 {

JsonOptions::JsonOptions(UInt8 indent, bool taggedExtendedTypes, NonFinite nonFinite,
                         bool allowComments, bool allowTrailingCommas,
                         const TypeRegistry* types) noexcept
    : _indent{indent},
      _taggedExtendedTypes{taggedExtendedTypes},
      _nonFinite{nonFinite},
      _allowComments{allowComments},
      _allowTrailingCommas{allowTrailingCommas},
      _types{types}
{
    BINJSON2_ASSERT(isValid());
    BINJSON2_ASSERT(_types == nullptr || _types->isSealed());
}

JsonOptions JsonOptions::withTypes(const TypeRegistry* types) const noexcept
{
    BINJSON2_ASSERT(types == nullptr || types->isSealed());
    JsonOptions copy{*this};
    copy._types = types;
    return copy;
}

} // namespace binjson2

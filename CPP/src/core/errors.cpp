#include <binjson2/core/errors.hpp>

#include <charconv>

namespace binjson2 {

String Error::to_string() const
{
    String text;
    text.reserve(_path.size() + _detail.size() + 48);

    text += codeName(_code);
    if (_limit != LimitKind::None)
    {
        text += '/';
        text += limitName(_limit);
    }

    if (hasOffset())
    {
        text += " at offset ";
        std::array<char, 20> buffer{};
        const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), _offset);
        text.append(buffer.data(), result.ptr);
    }

    if (hasPath())
    {
        text += " (";
        text += _path;
        text += ')';
    }

    text += ": ";
    text += _detail;
    return text;
}

} // namespace binjson2

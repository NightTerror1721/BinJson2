#include <binjson2/files/file_error.hpp>

#include <string>
#include <utility>

namespace binjson2 {

StringView kindName(FileError::Kind kind) noexcept
{
    switch (kind)
    {
        case FileError::Kind::NotFound:
            return "NotFound";
        case FileError::Kind::AccessDenied:
            return "AccessDenied";
        case FileError::Kind::Io:
            return "Io";
        case FileError::Kind::TooLarge:
            return "TooLarge";
        case FileError::Kind::VerifyFailed:
            return "VerifyFailed";
        case FileError::Kind::Unsupported:
            return "Unsupported";
        case FileError::Kind::Other:
            return "Other";
    }
    return StringView{};
}

String FileError::to_string() const
{
    String text{kindName(kind)};
    if (nativeCode != 0)
    {
        text += " (";
        text += std::to_string(nativeCode);
        text += ')';
    }
    text += ": ";
    text += message;
    return text;
}

} // namespace binjson2

#include <binjson2/files/file_types.hpp>
#include <files/path_text.hpp>

#include <string>
#include <utility>

namespace binjson2 {

const BackupPolicy BackupPolicy::Default{};
const BackupPolicy BackupPolicy::Fast{0, false, false};

namespace {

[[nodiscard]] StringView sourceName(FileSource source) noexcept
{
    switch (source)
    {
        case FileSource::None:
            return "None";
        case FileSource::Main:
            return "Main";
        case FileSource::Backup1:
            return "Backup1";
        case FileSource::Backup2:
            return "Backup2";
        case FileSource::Temp:
            return "Temp";
    }
    return StringView{};
}

// path + suffix, exactly like the C# string concatenation `path + ".tmp"`: the suffix follows
// the whole path, so a path without an extension keeps its name and gains the suffix.
[[nodiscard]] std::filesystem::path withSuffix(const std::filesystem::path& path,
                                               const char* suffix)
{
    std::filesystem::path result = path;
    result += suffix;
    return result;
}

} // namespace

String FileAttempt::to_string() const
{
    String text{sourceName(source)};
    text += ' ';
    text += detail::pathText(path);
    text += ": ";
    if (!exists)
    {
        text += "missing";
    }
    else if (succeeded())
    {
        text += "ok";
    }
    else
    {
        if (dataCode.has_value())
        {
            text += codeName(*dataCode);
            text += ": ";
        }
        text += message;
    }
    return text;
}

FileDocument::FileDocument(ByteVector file, Document document)
    : _file{std::move(file)}, _document{std::move(document)}
{
}

FileReadResult::FileReadResult(std::optional<FileDocument> document, FileSource source,
                               std::vector<FileAttempt> attempts)
    : _document{std::move(document)}, _source{source}, _attempts{std::move(attempts)}
{
}

bool FileReadResult::noneExists() const noexcept
{
    for (const FileAttempt& attempt : _attempts)
    {
        if (attempt.exists)
        {
            return false;
        }
    }
    return true;
}

std::filesystem::path tempPath(const std::filesystem::path& path)
{
    return withSuffix(path, ".tmp");
}

std::filesystem::path backup1Path(const std::filesystem::path& path)
{
    return withSuffix(path, ".bak1");
}

std::filesystem::path backup2Path(const std::filesystem::path& path)
{
    return withSuffix(path, ".bak2");
}

} // namespace binjson2

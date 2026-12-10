#include "vectors.hpp"

#include <charconv>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace test_support {

namespace {

namespace fs = std::filesystem;

[[nodiscard]] bool containsVectors(const fs::path& directory)
{
    std::error_code error;
    return fs::is_regular_file(directory / "values.json", error) &&
           fs::is_regular_file(directory / "containers.json", error) &&
           fs::is_regular_file(directory / "invalid.json", error);
}

// Accepts either .../spec/vectors or a repository root that contains it.
[[nodiscard]] bool looksLikeVectorsDirectory(const fs::path& directory)
{
    if (containsVectors(directory))
    {
        return true;
    }
    return containsVectors(directory / "spec" / "vectors");
}

[[nodiscard]] fs::path normalizeVectorsDirectory(const fs::path& directory)
{
    if (containsVectors(directory))
    {
        return directory;
    }
    return directory / "spec" / "vectors";
}

[[nodiscard]] std::string expandDirectory(const fs::path& directory)
{
    std::error_code error;
    const fs::path canonical = fs::weakly_canonical(directory, error);
    if (error)
    {
        return directory.string();
    }
    return canonical.string();
}

[[nodiscard]] std::string readFile(const fs::path& path)
{
    std::ifstream stream{path, std::ios::binary};
    if (!stream)
    {
        throw std::runtime_error{"cannot open vector file: " + path.string()};
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    return std::move(buffer).str();
}

// std::getenv triggers MSVC's C4996 deprecation warning; use the secure CRT on MSVC instead
// of disabling the warning.
[[nodiscard]] std::optional<std::string> environmentVariable(const char* name)
{
#ifdef _MSC_VER
    char* value = nullptr;
    std::size_t length = 0;
    if (::_dupenv_s(&value, &length, name) != 0 || value == nullptr)
    {
        return std::nullopt;
    }
    std::string copy{value};
    std::free(value);
    return copy;
#else
    const char* value = std::getenv(name);
    if (value == nullptr)
    {
        return std::nullopt;
    }
    return std::string{value};
#endif
}

[[nodiscard]] std::string_view requiredString(const JsonValue& object, std::string_view key, std::string_view context)
{
    const JsonValue* value = object.find(key);
    if (value == nullptr || !value->isString())
    {
        throw std::runtime_error{std::string{context} + ": missing string \"" + std::string{key} + "\""};
    }
    return value->asString();
}

[[nodiscard]] std::int64_t requiredInt64(const JsonValue& object, std::string_view key, std::string_view context)
{
    const JsonValue* value = object.find(key);
    if (value == nullptr || !value->isInteger())
    {
        throw std::runtime_error{std::string{context} + ": missing integer \"" + std::string{key} + "\""};
    }
    return value->asInt64();
}

[[nodiscard]] std::uint32_t parseId(std::string_view text, std::string_view context)
{
    std::uint32_t id = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), id);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
    {
        throw std::runtime_error{std::string{context} + ": invalid numeric key \"" + std::string{text} + "\""};
    }
    return id;
}

void loadRegistry(const JsonValue& document, VectorSet& set)
{
    const JsonValue* registry = document.find("registry");
    if (registry == nullptr || !registry->isObject())
    {
        throw std::runtime_error{set.path + ": missing object \"registry\""};
    }
    for (const auto& [key, entry] : registry->fields())
    {
        if (!entry.isObject())
        {
            throw std::runtime_error{set.path + ": registry entry " + key + " is not an object"};
        }
        VectorType type;
        type.id = parseId(key, set.path + " registry");
        type.name = std::string{requiredString(entry, "name", set.path + " registry " + key)};
        const JsonValue* fields = entry.find("fields");
        if (fields == nullptr || !fields->isArray())
        {
            throw std::runtime_error{set.path + ": registry entry " + key + " has no fields array"};
        }
        for (const JsonValue& field : fields->items())
        {
            if (!field.isObject())
            {
                throw std::runtime_error{set.path + ": registry field of " + key + " is not an object"};
            }
            VectorField parsed;
            parsed.name = std::string{requiredString(field, "name", set.path + " registry " + key)};
            parsed.type = std::string{requiredString(field, "type", set.path + " registry " + key)};
            type.fields.push_back(std::move(parsed));
        }
        set.registry.push_back(std::move(type));
    }
}

void loadExtensions(const JsonValue& document, VectorSet& set)
{
    const JsonValue* extensions = document.find("extensions");
    if (extensions == nullptr || !extensions->isObject())
    {
        throw std::runtime_error{set.path + ": missing object \"extensions\""};
    }
    for (const auto& [key, entry] : extensions->fields())
    {
        if (!entry.isString())
        {
            throw std::runtime_error{set.path + ": extension " + key + " is not a string"};
        }
        set.extensions.emplace_back(parseId(key, set.path + " extensions"), std::string{entry.asString()});
    }
}

} // namespace

std::string findVectorsDirectory()
{
    if (const auto configured = environmentVariable("BINJSON2_VECTORS"); configured && !configured->empty())
    {
        const fs::path directory{*configured};
        if (looksLikeVectorsDirectory(directory))
        {
            return expandDirectory(normalizeVectorsDirectory(directory));
        }
        throw std::runtime_error{"BINJSON2_VECTORS=" + *configured +
                                 " does not contain values.json, containers.json and invalid.json"};
    }

#ifdef BINJSON2_REPO_ROOT
    fs::path directory{BINJSON2_REPO_ROOT};
    for (int level = 0; level < 12 && !directory.empty(); ++level)
    {
        if (looksLikeVectorsDirectory(directory))
        {
            return expandDirectory(normalizeVectorsDirectory(directory));
        }
        if (!directory.has_parent_path() || directory.parent_path() == directory)
        {
            break;
        }
        directory = directory.parent_path();
    }
#endif

    throw std::runtime_error{"spec/vectors not found: set BINJSON2_VECTORS or configure with BINJSON2_REPO_ROOT"};
}

VectorSet loadVectorSet(std::string_view fileName)
{
    VectorSet set;
    const fs::path path = fs::path{findVectorsDirectory()} / std::string{fileName};
    set.path = path.string();

    const std::string text = readFile(path);
    const JsonValue document = parseJson(text, set.path);

    if (!document.isObject())
    {
        throw std::runtime_error{set.path + ": the vector file is not a JSON object"};
    }

    set.format = std::string{requiredString(document, "format", set.path)};
    set.formatVersion = requiredInt64(document, "formatVersion", set.path);
    set.generator = std::string{requiredString(document, "generator", set.path)};

    loadRegistry(document, set);
    loadExtensions(document, set);

    const JsonValue* vectors = document.find("vectors");
    if (vectors == nullptr || !vectors->isArray())
    {
        throw std::runtime_error{set.path + ": missing array \"vectors\""};
    }
    set.vectors = vectors->items();
    return set;
}

} // namespace test_support

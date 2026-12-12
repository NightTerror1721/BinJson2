#include "corpus.hpp"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <ios>
#include <string>
#include <system_error>
#include <utility>

#include "mini_json.hpp"

namespace binjson2::bench {

namespace {

constexpr UInt32 MaxTypeId = 0x7FFFFFFFU;

constexpr UInt64 FnvOffsetBasis = 14695981039346656037ULL;
constexpr UInt64 FnvPrime = 1099511628211ULL;

[[nodiscard]] UInt64 fnv1a(Bytes data) noexcept
{
    UInt64 hash = FnvOffsetBasis;
    for (const Byte byte : data)
    {
        hash ^= static_cast<UInt64>(byte);
        hash *= FnvPrime;
    }
    return hash;
}

[[nodiscard]] ByteVector readFile(const String& pathText)
{
    const std::filesystem::path path{pathText};
    std::ifstream stream{path, std::ios::binary};
    if (!stream)
    {
        throw BenchError("cannot open corpus '" + pathText + "'");
    }

    stream.seekg(0, std::ios::end);
    const std::streamoff end = stream.tellg();
    if (end < 0)
    {
        throw BenchError("cannot size corpus '" + pathText + "'");
    }
    stream.seekg(0, std::ios::beg);
    if (!stream)
    {
        throw BenchError("cannot seek corpus '" + pathText + "'");
    }

    ByteVector bytes(static_cast<Size>(end));
    if (!bytes.empty())
    {
        stream.read(reinterpret_cast<char*>(bytes.data()),
                    static_cast<std::streamsize>(bytes.size()));
        if (!stream)
        {
            throw BenchError("cannot read corpus '" + pathText + "'");
        }
    }
    return bytes;
}

[[nodiscard]] int hexDigit(char character) noexcept
{
    if (character >= '0' && character <= '9')
    {
        return character - '0';
    }
    if (character >= 'a' && character <= 'f')
    {
        return character - 'a' + 10;
    }
    if (character >= 'A' && character <= 'F')
    {
        return character - 'A' + 10;
    }
    return -1;
}

[[nodiscard]] ByteVector decodeHex(StringView hex, StringView what)
{
    if (hex.size() % 2 != 0)
    {
        throw BenchError("corpus " + String{what} + ": odd hex length");
    }

    ByteVector bytes(hex.size() / 2);
    for (Size index = 0; index < hex.size(); index += 2)
    {
        const int high = hexDigit(hex[index]);
        const int low = hexDigit(hex[index + 1]);
        if (high < 0 || low < 0)
        {
            throw BenchError("corpus " + String{what} + ": invalid hex at character " +
                             std::to_string(index));
        }
        bytes[index / 2] = static_cast<Byte>((high << 4) | low);
    }
    return bytes;
}

[[nodiscard]] UInt32 parseId(StringView text, StringView what)
{
    UInt32 value = 0;
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    const auto result = std::from_chars(begin, end, value);
    if (result.ec != std::errc{} || result.ptr != end || value == 0 || value > MaxTypeId)
    {
        throw BenchError("corpus " + String{what} + ": invalid type id '" + String{text} + "'");
    }
    return value;
}

[[nodiscard]] UInt32 parseVersion(StringView text, StringView what)
{
    UInt32 value = 0;
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    const auto result = std::from_chars(begin, end, value);
    if (result.ec != std::errc{} || result.ptr != end)
    {
        throw BenchError("corpus " + String{what} + ": invalid number '" + String{text} + "'");
    }
    return value;
}

[[nodiscard]] std::vector<RegistryStruct> parseStructs(const JsonValue& root)
{
    const JsonValue* registry = root.find("registry");
    if (registry == nullptr)
    {
        return {};
    }
    if (!registry->isObject())
    {
        throw BenchError("corpus registry is not an object");
    }

    std::vector<RegistryStruct> structs;
    for (const auto& field : registry->fields())
    {
        RegistryStruct entry;
        entry.id = parseId(field.first, "registry id");
        if (!field.second.isObject())
        {
            throw BenchError("corpus registry entry " + std::to_string(entry.id) +
                             " is not an object");
        }

        entry.name = String{field.second.at("name").asString()};
        if (entry.name.empty())
        {
            throw BenchError("corpus registry entry " + std::to_string(entry.id) +
                             " has an empty name");
        }

        const JsonValue& fields = field.second.at("fields");
        for (const JsonValue& item : fields.items())
        {
            RegistryField parsed;
            parsed.name = String{item.at("name").asString()};
            parsed.type = String{item.at("type").asString()};
            if (parsed.name.empty() || parsed.type.empty())
            {
                throw BenchError("corpus registry struct '" + entry.name +
                                 "' has an empty field name or type");
            }
            entry.fields.push_back(std::move(parsed));
        }
        if (entry.fields.empty())
        {
            throw BenchError("corpus registry struct '" + entry.name + "' has no fields");
        }
        structs.push_back(std::move(entry));
    }

    std::sort(structs.begin(), structs.end(),
              [](const RegistryStruct& left, const RegistryStruct& right)
              { return left.id < right.id; });
    for (Size index = 1; index < structs.size(); ++index)
    {
        if (structs[index].id == structs[index - 1].id)
        {
            throw BenchError("corpus registry repeats type id " +
                             std::to_string(structs[index].id));
        }
    }
    for (Size index = 0; index < structs.size(); ++index)
    {
        for (Size other = index + 1; other < structs.size(); ++other)
        {
            if (structs[index].name == structs[other].name)
            {
                throw BenchError("corpus registry repeats type name '" + structs[index].name +
                                 "'");
            }
        }
    }
    return structs;
}

[[nodiscard]] std::vector<RegistryExtension> parseExtensions(const JsonValue& root)
{
    const JsonValue* extensions = root.find("extensions");
    if (extensions == nullptr)
    {
        return {};
    }
    if (!extensions->isObject())
    {
        throw BenchError("corpus extensions is not an object");
    }

    std::vector<RegistryExtension> result;
    for (const auto& field : extensions->fields())
    {
        RegistryExtension entry;
        entry.id = parseId(field.first, "extension id");
        entry.name = String{field.second.asString()};
        if (entry.name.empty())
        {
            throw BenchError("corpus extension " + std::to_string(entry.id) +
                             " has an empty name");
        }
        result.push_back(std::move(entry));
    }

    std::sort(result.begin(), result.end(),
              [](const RegistryExtension& left, const RegistryExtension& right)
              { return left.id < right.id; });
    for (Size index = 1; index < result.size(); ++index)
    {
        if (result[index].id == result[index - 1].id)
        {
            throw BenchError("corpus extensions repeat type id " +
                             std::to_string(result[index].id));
        }
    }
    return result;
}

[[nodiscard]] ByteVector parseHmacKey(const JsonValue& root)
{
    const JsonValue* key = root.find("hmacKey");
    if (key == nullptr)
    {
        ByteVector fallback(32);
        for (Size index = 0; index < fallback.size(); ++index)
        {
            fallback[index] = static_cast<Byte>(index);
        }
        return fallback;
    }

    ByteVector bytes = decodeHex(key->asString(), "hmacKey");
    if (bytes.size() != 32)
    {
        throw BenchError("corpus hmacKey must be 32 bytes, got " +
                         std::to_string(bytes.size()));
    }
    return bytes;
}

[[nodiscard]] std::vector<CorpusDocument> parseDocuments(const JsonValue& root)
{
    const JsonValue& documents = root.at("documents");
    std::vector<CorpusDocument> result;
    for (const JsonValue& item : documents.items())
    {
        if (!item.isObject())
        {
            throw BenchError("corpus document is not an object");
        }

        CorpusDocument document;
        document.name = String{item.at("name").asString()};
        if (document.name.empty())
        {
            throw BenchError("corpus document has an empty name");
        }

        if (const JsonValue* description = item.find("description"))
        {
            document.description = String{description->asString()};
        }
        if (const JsonValue* registry = item.find("registry"))
        {
            document.usesRegistry = registry->asBool();
        }
        if (const JsonValue* kind = item.find("kind"))
        {
            document.kind = String{kind->asString()};
        }
        if (const JsonValue* version = item.find("contentVersion"))
        {
            document.contentVersion =
                parseVersion(version->asNumber(), "contentVersion of " + String{document.name});
        }
        if (const JsonValue* key = item.find("hmacKey"))
        {
            ByteVector bytes = decodeHex(key->asString(), "hmacKey of " + String{document.name});
            if (bytes.size() != 32)
            {
                throw BenchError("corpus hmacKey of '" + document.name + "' must be 32 bytes");
            }
            document.hmacKey = std::move(bytes);
        }
        if (const JsonValue* sections = item.find("sections"))
        {
            for (const JsonValue& section : sections->items())
            {
                CorpusSection parsed;
                parsed.name = String{section.at("name").asString()};
                parsed.version = parseVersion(
                    section.at("version").asNumber(),
                    "section version of " + String{document.name});
                for (const CorpusSection& existing : document.sections)
                {
                    if (existing.name == parsed.name)
                    {
                        throw BenchError("corpus document '" + document.name +
                                         "' repeats section '" + parsed.name + "'");
                    }
                }
                document.sections.push_back(std::move(parsed));
            }
        }

        const JsonValue& hex = item.at("hex");
        document.bytes = decodeHex(hex.asString(), "hex of " + String{document.name});
        if (document.bytes.empty())
        {
            throw BenchError("corpus document '" + document.name + "' is empty");
        }

        for (const CorpusDocument& existing : result)
        {
            if (existing.name == document.name)
            {
                throw BenchError("corpus repeats document '" + document.name + "'");
            }
        }
        result.push_back(std::move(document));
    }
    return result;
}

} // namespace

Corpus::Corpus(String pathText, UInt64 hash, std::vector<RegistryStruct> structs,
               std::vector<RegistryExtension> extensions, ByteVector hmacKey,
               std::vector<CorpusDocument> documents)
    : _pathText{std::move(pathText)}, _hash{hash}, _structs{std::move(structs)},
      _extensions{std::move(extensions)}, _hmacKey{std::move(hmacKey)},
      _documents{std::move(documents)}
{
}

Corpus Corpus::load(String pathText)
{
    ByteVector file = readFile(pathText);
    const UInt64 hash = fnv1a(Bytes{file.data(), file.size()});
    const StringView text{reinterpret_cast<const char*>(file.data()), file.size()};
    const JsonValue root = parseJsonDocument(text);
    if (!root.isObject())
    {
        throw BenchError("corpus root is not an object");
    }

    std::vector<RegistryStruct> structs = parseStructs(root);
    std::vector<RegistryExtension> extensions = parseExtensions(root);
    ByteVector hmacKey = parseHmacKey(root);
    std::vector<CorpusDocument> documents = parseDocuments(root);
    return Corpus{std::move(pathText), hash, std::move(structs), std::move(extensions),
                  std::move(hmacKey), std::move(documents)};
}

bool Corpus::hasDocument(StringView name) const noexcept
{
    for (const CorpusDocument& document : _documents)
    {
        if (document.name == name)
        {
            return true;
        }
    }
    return false;
}

const CorpusDocument& Corpus::document(StringView name) const
{
    for (const CorpusDocument& document : _documents)
    {
        if (document.name == name)
        {
            return document;
        }
    }
    throw BenchError("corpus is missing document '" + String{name} + "'");
}

} // namespace binjson2::bench

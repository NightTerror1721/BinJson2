#include "corpus.hpp"
#include "mini_json.hpp"

#include <binjson2/container/container.hpp>
#include <binjson2/container/encode_options.hpp>
#include <binjson2/container/integrity_key.hpp>
#include <binjson2/core/fourcc.hpp>
#include <binjson2/dom/dom_reader.hpp>
#include <binjson2/dom/dom_writer.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/files/file.hpp>
#include <binjson2/files/file_types.hpp>
#include <binjson2/io/read_limits.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/io/writer.hpp>
#include <binjson2/io/writer_options.hpp>
#include <binjson2/json/json.hpp>
#include <binjson2/json/json_options.hpp>
#include <binjson2/types/field_type.hpp>
#include <binjson2/types/registry.hpp>
#include <binjson2/types/struct_layout.hpp>
#include <binjson2/version.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <iostream>
#include <locale>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

// The default corpus path is fixed at configure time so a run in any working directory finds
// the tracked fixture (PERF-001, ADR 0017).
#ifndef BINJSON2_REPO_ROOT
#define BINJSON2_REPO_ROOT "."
#endif

#ifndef BINJSON2_BENCH_BUILD_TYPE
#define BINJSON2_BENCH_BUILD_TYPE ""
#endif

namespace {

using binjson2::BackupPolicy;
using binjson2::Byte;
using binjson2::Bytes;
using binjson2::ByteVector;
using binjson2::Compression;
using binjson2::Document;
using binjson2::EncodeOptions;
using binjson2::Error;
using binjson2::FieldSpec;
using binjson2::FieldType;
using binjson2::FileError;
using binjson2::FileReadError;
using binjson2::FileStatus;
using binjson2::FourCC;
using binjson2::IntegrityKey;
using binjson2::JsonOptions;
using binjson2::LibraryVersion;
using binjson2::NonFinite;
using binjson2::ReadLimits;
using binjson2::Reader;
using binjson2::RegisteredType;
using binjson2::Result;
using binjson2::Section;
using binjson2::Size;
using binjson2::Status;
using binjson2::String;
using binjson2::StringView;
using binjson2::StructLayout;
using binjson2::TypeRegistry;
using binjson2::UInt32;
using binjson2::UInt64;
using binjson2::Value;
using binjson2::WriterOptions;
using binjson2::bench::BenchError;
using binjson2::bench::Corpus;
using binjson2::bench::CorpusDocument;
using binjson2::bench::CorpusSection;
using binjson2::bench::RegistryExtension;
using binjson2::bench::RegistryField;
using binjson2::bench::RegistryStruct;
using binjson2::decodeValue;

constexpr StringView DefaultCorpusPath =
    BINJSON2_REPO_ROOT "/spec/benchmarks/corpus.json";

constexpr StringView BenchKind = "BENC";
constexpr UInt32 BenchContentVersion = 1;

constexpr std::array<StringView, 5> BareDocumentNames{
    "values", "numbers", "strings", "save_small", "save_large"};

// The five measured bare documents, in the corpus order that drives the reports.

struct Options final {
    String corpusPath{DefaultCorpusPath};
    int iterations = 7;
    int warmup = 3;
    String filter{};
    bool help = false;
};

struct Timings final {
    double medianMs = 0.0;
    double minMs = 0.0;
    double maxMs = 0.0;
};

struct Row final {
    String metric{};
    String document{};
    double medianMs = 0.0;
    double minMs = 0.0;
    double maxMs = 0.0;
    UInt64 bytes = 0;
};

struct PreparedDocument final {
    const CorpusDocument* source = nullptr;
    Value value{};
    String jsonText{};
};

struct ExpectedField final {
    StringView name{};
    StringView type{};
};

struct ExpectedStruct final {
    UInt32 id = 0;
    StringView name{};
    Size size = 0;
    std::span<const ExpectedField> fields{};
};

constexpr ExpectedField Pt3Fields[]{
    {"x", "float32"}, {"y", "float32"}, {"z", "float32"}};
constexpr ExpectedField RecFields[]{
    {"flags", "uint8"},
    {"kind", "int8"},
    {"level", "uint16"},
    {"score", "int32"},
    {"time_ms", "uint32"}};
constexpr ExpectedField AllfFields[]{
    {"a", "int8"},    {"b", "uint8"},   {"c", "int16"}, {"d", "uint16"},
    {"e", "int32"},   {"f", "uint32"},  {"g", "int64"}, {"h", "uint64"},
    {"i", "float32"}, {"j", "float64"}, {"k", "bool8"}};

constexpr std::array<ExpectedStruct, 3> ExpectedStructs{{
    {1, "pt3", 12, Pt3Fields},
    {2, "rec", 12, RecFields},
    {3, "allf", 43, AllfFields},
}};

// Keeps a measured result observable without charging a checksum to the operation itself.
volatile UInt64 g_sink = 0;

void consume(UInt64 value) noexcept
{
    g_sink = g_sink + value;
}

[[nodiscard]] Bytes asBytes(const ByteVector& data) noexcept
{
    return Bytes{data.data(), data.size()};
}

[[nodiscard]] bool matchesFilter(const Options& options, StringView metric,
                                 StringView document) noexcept
{
    if (options.filter.empty())
    {
        return true;
    }
    return metric.find(options.filter) != StringView::npos ||
           document.find(options.filter) != StringView::npos;
}

[[nodiscard]] String compilerName()
{
#if defined(__clang__)
    return String{"clang "} + __clang_version__;
#elif defined(_MSC_VER)
    return "MSVC " + std::to_string(_MSC_FULL_VER);
#elif defined(__GNUC__)
    return String{"gcc "} + __VERSION__;
#else
    return "unknown";
#endif
}

[[nodiscard]] String buildTypeName()
{
    const String configured{BINJSON2_BENCH_BUILD_TYPE};
    if (!configured.empty())
    {
        return configured;
    }
#ifdef NDEBUG
    return "Release";
#else
    return "Debug";
#endif
}

// The corpus contains NaN; JSON cannot represent it. AsString is the documented text spelling
// (spec section 13) and keeps both harnesses' text identical.
[[nodiscard]] JsonOptions benchJsonOptions(const TypeRegistry* types)
{
    return JsonOptions{}.withNonFinite(NonFinite::AsString).withTypes(types);
}

[[nodiscard]] std::unique_ptr<TypeRegistry> buildRegistry(const Corpus& corpus)
{
    auto registry = std::make_unique<TypeRegistry>();

    for (const RegistryStruct& entry : corpus.structs())
    {
        if (!TypeRegistry::isValidName(entry.name))
        {
            throw BenchError("corpus registry struct has an invalid name '" + entry.name + "'");
        }

        std::vector<FieldSpec> fields;
        fields.reserve(entry.fields.size());
        for (const RegistryField& field : entry.fields)
        {
            if (!StructLayout::isValidFieldName(field.name))
            {
                throw BenchError("corpus registry struct '" + entry.name +
                                 "' has an invalid field name '" + field.name + "'");
            }
            FieldType type = FieldType::Int8;
            if (!binjson2::tryParseFieldType(field.type, type))
            {
                throw BenchError("corpus registry struct '" + entry.name + "' field '" +
                                 field.name + "' has an unknown type '" + field.type + "'");
            }
            fields.push_back(FieldSpec{field.name, type});
        }
        if (!StructLayout::isValid(fields))
        {
            throw BenchError("corpus registry struct '" + entry.name + "' has an invalid layout");
        }
        if (!registry->canRegister(entry.id, entry.name))
        {
            throw BenchError("corpus registry struct '" + entry.name +
                             "' conflicts with an earlier type id or name");
        }

        StructLayout layout = StructLayout::create(fields);
        registry->registerStruct(entry.id, entry.name, std::move(layout));
    }

    for (const RegistryExtension& entry : corpus.extensions())
    {
        if (!TypeRegistry::isValidName(entry.name))
        {
            throw BenchError("corpus registry extension has an invalid name '" + entry.name +
                             "'");
        }
        if (!registry->canRegister(entry.id, entry.name))
        {
            throw BenchError("corpus registry extension '" + entry.name +
                             "' conflicts with an earlier type id or name");
        }
        registry->registerExtension(entry.id, entry.name);
    }
    registry->seal();

    // The corpus is a fixture for the README layouts: a drift must stop the run, not silently
    // measure a different schema.
    for (const ExpectedStruct& expected : ExpectedStructs)
    {
        const RegistryStruct* actual = nullptr;
        for (const RegistryStruct& candidate : corpus.structs())
        {
            if (candidate.id == expected.id)
            {
                actual = &candidate;
            }
        }
        if (actual == nullptr)
        {
            throw BenchError("corpus registry is missing struct " + std::to_string(expected.id) +
                             " '" + String{expected.name} + "'");
        }
        if (actual->name != expected.name)
        {
            throw BenchError("corpus registry struct " + std::to_string(expected.id) +
                             " is named '" + actual->name + "', expected '" +
                             String{expected.name} + "'");
        }
        if (actual->fields.size() != expected.fields.size())
        {
            throw BenchError("corpus registry struct '" + String{expected.name} + "' has " +
                             std::to_string(actual->fields.size()) + " fields, expected " +
                             std::to_string(expected.fields.size()));
        }
        for (Size index = 0; index < expected.fields.size(); ++index)
        {
            if (actual->fields[index].name != expected.fields[index].name ||
                actual->fields[index].type != expected.fields[index].type)
            {
                throw BenchError("corpus registry struct '" + String{expected.name} +
                                 "' field " + std::to_string(index) + " is '" +
                                 actual->fields[index].name + " " + actual->fields[index].type +
                                 "', expected '" + String{expected.fields[index].name} + " " +
                                 String{expected.fields[index].type} + "'");
            }
        }

        const RegisteredType* registered = registry->findStruct(expected.id);
        if (registered == nullptr || registered->name() != expected.name ||
            registered->size() != expected.size)
        {
            throw BenchError("corpus registry struct '" + String{expected.name} +
                             "' does not match the README layout (size " +
                             std::to_string(expected.size) + ")");
        }
    }

    const RegisteredType* blob = registry->findExtension(40);
    if (blob == nullptr || blob->name() != "blob")
    {
        throw BenchError("corpus registry is missing extension 40 'blob'");
    }
    return registry;
}

[[nodiscard]] std::vector<PreparedDocument> prepareDocuments(const Corpus& corpus,
                                                             const TypeRegistry& registry)
{
    std::vector<PreparedDocument> prepared;
    prepared.reserve(BareDocumentNames.size());
    const JsonOptions jsonOptions = benchJsonOptions(&registry);

    for (StringView name : BareDocumentNames)
    {
        const CorpusDocument& source = corpus.document(name);
        Result<Value> decoded = decodeValue(asBytes(source.bytes), ReadLimits{}, &registry);
        if (!decoded)
        {
            throw BenchError("cannot decode corpus document '" + String{name} + "': " +
                             decoded.error().to_string());
        }

        PreparedDocument document;
        document.source = &source;
        document.value = std::move(*decoded);
        document.jsonText = binjson2::serializeJson(document.value, jsonOptions);
        prepared.push_back(std::move(document));
    }
    return prepared;
}

[[nodiscard]] Timings summarizeSamples(std::vector<double> samples)
{
    std::sort(samples.begin(), samples.end());
    Timings timings;
    timings.minMs = samples.front();
    timings.maxMs = samples.back();
    const Size count = samples.size();
    timings.medianMs =
        count % 2 == 1 ? samples[count / 2]
                       : (samples[count / 2 - 1] + samples[count / 2]) / 2.0;
    return timings;
}

[[nodiscard]] Timings timeOperation(const std::function<void()>& operation, int warmup,
                                    int iterations)
{
    for (int index = 0; index < warmup; ++index)
    {
        operation();
    }

    std::vector<double> samples;
    samples.reserve(static_cast<Size>(iterations));
    for (int index = 0; index < iterations; ++index)
    {
        const auto start = std::chrono::steady_clock::now();
        operation();
        const auto stop = std::chrono::steady_clock::now();
        samples.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
    }
    return summarizeSamples(std::move(samples));
}

// Times a DOM decode whose result is kept alive after the timer stops, so the teardown is not
// charged to the measurement. ADR 0017 section 2: the timer wraps only the operation, and the
// C# GC does not destroy the decoded DOM inside the timed loop either. The previous tree is
// released after the stop and before the next start.
template <class Producer>
[[nodiscard]] Timings timeConstruction(Producer&& producer, int warmup, int iterations,
                                       const String& context)
{
    Result<Value> held;
    for (int index = 0; index < warmup; ++index)
    {
        held = producer();
        if (!held)
        {
            throw BenchError("dom_decode " + context + ": " + held.error().to_string());
        }
        held = Result<Value>{};
    }

    std::vector<double> samples;
    samples.reserve(static_cast<Size>(iterations));
    for (int index = 0; index < iterations; ++index)
    {
        const auto start = std::chrono::steady_clock::now();
        held = producer();
        const auto stop = std::chrono::steady_clock::now();
        if (!held)
        {
            throw BenchError("dom_decode " + context + ": " + held.error().to_string());
        }
        consume(static_cast<UInt64>(held->kind()));
        samples.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
        // Teardown outside the timer: a separate cost, not part of the decode metric.
        held = Result<Value>{};
    }
    return summarizeSamples(std::move(samples));
}

void requireStatus(Status status, StringView what)
{
    if (!status)
    {
        throw BenchError(String{what} + ": " + status.error().to_string());
    }
}

void requireFileStatus(FileStatus status, StringView what)
{
    if (!status)
    {
        throw BenchError(String{what} + ": " + status.error().to_string());
    }
}

[[nodiscard]] String describeReadError(const FileReadError& error)
{
    if (const auto* data = std::get_if<Error>(&error))
    {
        return data->to_string();
    }
    if (const auto* file = std::get_if<FileError>(&error))
    {
        return file->to_string();
    }
    return "unknown error";
}

void addRow(std::vector<Row>& rows, const Options& options, StringView metric,
            StringView document, const Timings& timings, UInt64 bytes)
{
    if (!matchesFilter(options, metric, document))
    {
        return;
    }
    rows.push_back(Row{String{metric}, String{document}, timings.medianMs, timings.minMs,
                       timings.maxMs, bytes});
}

void runBareMetrics(const std::vector<PreparedDocument>& documents, const TypeRegistry& registry,
                    const Options& options, std::vector<Row>& rows)
{
    const ReadLimits limits{};
    const WriterOptions canonical = WriterOptions{}.withTypes(&registry);
    const WriterOptions interned = WriterOptions{true}.withTypes(&registry);
    const JsonOptions jsonOptions = benchJsonOptions(&registry);

    for (const PreparedDocument& document : documents)
    {
        const String& name = document.source->name;
        const Bytes input = asBytes(document.source->bytes);
        const UInt64 inputBytes = static_cast<UInt64>(input.size());
        const UInt64 textBytes = static_cast<UInt64>(document.jsonText.size());
        const String context = "document '" + name + "'";

        if (matchesFilter(options, "stream_decode", name))
        {
            addRow(rows, options, "stream_decode", name,
                   timeOperation(
                       [&]
                       {
                           Reader reader{input, limits, 0, &registry};
                           requireStatus(reader.skipValue(), "stream_decode " + context);
                           requireStatus(reader.finish(), "stream_decode " + context);
                           consume(static_cast<UInt64>(reader.position()));
                       },
                       options.warmup, options.iterations),
                   inputBytes);
        }

        if (matchesFilter(options, "dom_decode", name))
        {
            // Construction only: the decoded tree stays alive past the stop and is destroyed
            // before the next iteration (ADR 0017 section 2).
            addRow(rows, options, "dom_decode", name,
                   timeConstruction(
                       [&] { return decodeValue(input, limits, &registry); }, options.warmup,
                       options.iterations, context),
                   inputBytes);
        }

        if (matchesFilter(options, "encode", name))
        {
            const UInt64 outputBytes =
                static_cast<UInt64>(binjson2::encodeValue(document.value, canonical).size());
            addRow(rows, options, "encode", name,
                   timeOperation(
                       [&]
                       {
                           consume(static_cast<UInt64>(
                               binjson2::encodeValue(document.value, canonical).size()));
                       },
                       options.warmup, options.iterations),
                   outputBytes);
        }

        if (matchesFilter(options, "encode_interned", name))
        {
            const UInt64 outputBytes =
                static_cast<UInt64>(binjson2::encodeValue(document.value, interned).size());
            addRow(rows, options, "encode_interned", name,
                   timeOperation(
                       [&]
                       {
                           consume(static_cast<UInt64>(
                               binjson2::encodeValue(document.value, interned).size()));
                       },
                       options.warmup, options.iterations),
                   outputBytes);
        }

        if (matchesFilter(options, "json_serialize", name))
        {
            addRow(rows, options, "json_serialize", name,
                   timeOperation(
                       [&]
                       {
                           consume(static_cast<UInt64>(
                               binjson2::serializeJson(document.value, jsonOptions).size()));
                       },
                       options.warmup, options.iterations),
                   textBytes);
        }

        if (matchesFilter(options, "json_parse", name))
        {
            addRow(rows, options, "json_parse", name,
                   timeOperation(
                       [&]
                       {
                           const Result<Value> parsed = binjson2::parseJson(
                               document.jsonText, ReadLimits{}, jsonOptions);
                           if (!parsed)
                           {
                               throw BenchError("json_parse " + context + ": " +
                                                parsed.error().to_string());
                           }
                           consume(static_cast<UInt64>(parsed->kind()));
                       },
                       options.warmup, options.iterations),
                   textBytes);
        }
    }
}

void runContainerMetrics(const Corpus& corpus, const TypeRegistry& registry,
                         const Options& options, std::vector<Row>& rows)
{
    constexpr std::array<StringView, 3> ContainerNames{
        "container_plain", "container_deflate", "container_hmac_sections"};
    const ReadLimits limits{};
    const FourCC kind = FourCC::fromString(BenchKind);

    for (StringView name : ContainerNames)
    {
        const CorpusDocument& document = corpus.document(name);
        const Bytes input = asBytes(document.bytes);
        const UInt64 inputBytes = static_cast<UInt64>(input.size());

        std::optional<IntegrityKey> key;
        if (document.hmacKey)
        {
            key = IntegrityKey::fromBytes(asBytes(*document.hmacKey));
        }

        if (matchesFilter(options, "container_decode", name))
        {
            addRow(rows, options, "container_decode", name,
                   timeOperation(
                       [&]
                       {
                           const Result<Document> decoded = binjson2::decodeContainer(
                               input, limits, key ? &*key : nullptr, &kind, true, &registry);
                           if (!decoded)
                           {
                               throw BenchError("container_decode '" + String{name} + "': " +
                                                decoded.error().to_string());
                           }
                           consume(static_cast<UInt64>(decoded->body().size()));
                       },
                       options.warmup, options.iterations),
                   inputBytes);
        }
    }

    const CorpusDocument& saveLarge = corpus.document("save_large");
    const Bytes body = asBytes(saveLarge.bytes);

    EncodeOptions plain;
    plain.kind = kind;
    plain.contentVersion = BenchContentVersion;
    plain.compression = Compression::None;

    if (matchesFilter(options, "container_encode_plain", "save_large"))
    {
        const UInt64 outputBytes =
            static_cast<UInt64>(binjson2::encodeRaw(body, plain).size());
        addRow(rows, options, "container_encode_plain", "save_large",
               timeOperation(
                   [&] { consume(static_cast<UInt64>(binjson2::encodeRaw(body, plain).size())); },
                   options.warmup, options.iterations),
               outputBytes);
    }

    EncodeOptions deflate = plain;
    deflate.compression = Compression::Deflate;
    if (matchesFilter(options, "container_encode_deflate", "save_large"))
    {
        const UInt64 outputBytes =
            static_cast<UInt64>(binjson2::encodeRaw(body, deflate).size());
        addRow(rows, options, "container_encode_deflate", "save_large",
               timeOperation(
                   [&]
                   { consume(static_cast<UInt64>(binjson2::encodeRaw(body, deflate).size())); },
                   options.warmup, options.iterations),
               outputBytes);
    }

    const CorpusDocument& sectioned = corpus.document("container_hmac_sections");
    if (sectioned.sections.size() != 2 || sectioned.sections[0].name != "save_small" ||
        sectioned.sections[0].version != BenchContentVersion ||
        sectioned.sections[1].name != "numbers" ||
        sectioned.sections[1].version != BenchContentVersion)
    {
        throw BenchError("corpus document 'container_hmac_sections' must have the sections "
                         "'save_small' and 'numbers' at content version 1");
    }

    std::vector<Section> sections;
    sections.reserve(sectioned.sections.size());
    for (const CorpusSection& section : sectioned.sections)
    {
        const CorpusDocument& sectionDocument = corpus.document(section.name);
        sections.push_back(
            Section{section.name, section.version, asBytes(sectionDocument.bytes)});
    }

    if (matchesFilter(options, "container_encode_sections", "container_hmac_sections"))
    {
        const UInt64 outputBytes = static_cast<UInt64>(
            binjson2::encodeSections(sections, plain).size());
        addRow(rows, options, "container_encode_sections", "container_hmac_sections",
               timeOperation(
                   [&]
                   {
                       consume(static_cast<UInt64>(
                           binjson2::encodeSections(sections, plain).size()));
                   },
                   options.warmup, options.iterations),
               outputBytes);
    }
}

class TempFile final {
public:
    explicit TempFile(std::filesystem::path path) : _path{std::move(path)} {}

    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;
    TempFile(TempFile&&) = delete;
    TempFile& operator=(TempFile&&) = delete;

    ~TempFile()
    {
        std::error_code ignored;
        std::filesystem::remove(_path, ignored);
        std::filesystem::remove(binjson2::tempPath(_path), ignored);
        std::filesystem::remove(binjson2::backup1Path(_path), ignored);
        std::filesystem::remove(binjson2::backup2Path(_path), ignored);
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return _path; }

private:
    std::filesystem::path _path{};
};

[[nodiscard]] std::filesystem::path makeTempPath()
{
    std::random_device random;
    std::ostringstream token;
    token << std::hex
          << static_cast<UInt64>(std::chrono::steady_clock::now().time_since_epoch().count())
          << '_' << static_cast<UInt64>(random());
    return std::filesystem::temp_directory_path() /
           ("binjson2_bench_" + token.str() + ".bj2");
}

void runFileMetrics(const Corpus& corpus, const TypeRegistry& registry, const Options& options,
                    std::vector<Row>& rows)
{
    const CorpusDocument& document = corpus.document("container_deflate");
    const Bytes input = asBytes(document.bytes);
    const UInt64 inputBytes = static_cast<UInt64>(input.size());
    const FourCC kind = FourCC::fromString(BenchKind);
    const ReadLimits limits{};

    TempFile temp{makeTempPath()};
    // One untimed write guarantees the read has a file even when file_write is filtered out.
    requireFileStatus(binjson2::writeAtomic(temp.path(), input, BackupPolicy::Fast),
                      "file setup");

    if (matchesFilter(options, "file_write", "container_deflate"))
    {
        addRow(rows, options, "file_write", "container_deflate",
               timeOperation(
                   [&]
                   {
                       requireFileStatus(
                           binjson2::writeAtomic(temp.path(), input, BackupPolicy::Fast),
                           "file_write");
                       consume(inputBytes);
                   },
                   options.warmup, options.iterations),
               inputBytes);
    }

    if (matchesFilter(options, "file_read", "container_deflate"))
    {
        addRow(rows, options, "file_read", "container_deflate",
               timeOperation(
                   [&]
                   {
                       const auto file = binjson2::read(temp.path(), limits, nullptr, &kind,
                                                        true, &registry);
                       if (!file)
                       {
                           throw BenchError("file_read: " + describeReadError(file.error()));
                       }
                       consume(static_cast<UInt64>(file->fileBytes().size()));
                   },
                   options.warmup, options.iterations),
               inputBytes);
    }
}

void writeHeader(std::ostream& out, const Corpus& corpus, const Options& options)
{
    out.imbue(std::locale::classic());
    out << "# binjson2_bench " << LibraryVersion << '\n';
    out << "# compiler: " << compilerName() << '\n';
    out << "# build: " << buildTypeName() << '\n';
    out << "# corpus: " << corpus.pathText() << '\n';
    out << "# corpus_fnv1a64: " << std::hex << std::setw(16) << std::setfill('0')
        << corpus.hash() << std::dec << std::setfill(' ') << '\n';
    out << "# warmup: " << options.warmup << ", iterations: " << options.iterations << '\n';
}

void writeCsv(std::ostream& out, std::vector<Row> rows)
{
    std::sort(rows.begin(), rows.end(),
              [](const Row& left, const Row& right)
              { return std::tie(left.metric, left.document) <
                       std::tie(right.metric, right.document); });

    out.imbue(std::locale::classic());
    out << "metric,document,median_ms,min_ms,max_ms,mb_per_s\n";
    out << std::fixed << std::setprecision(6);
    for (const Row& row : rows)
    {
        const double megabytesPerSecond =
            row.medianMs > 0.0
                ? (static_cast<double>(row.bytes) * 1000.0) / (row.medianMs * 1'000'000.0)
                : 0.0;
        out << row.metric << ',' << row.document << ',' << row.medianMs << ',' << row.minMs
            << ',' << row.maxMs << ',' << megabytesPerSecond << '\n';
    }
}

[[nodiscard]] String nextArgument(int argc, char** argv, int& index, StringView option)
{
    ++index;
    if (index >= argc)
    {
        throw BenchError("option '" + String{option} + "' needs a value");
    }
    return String{argv[index]};
}

[[nodiscard]] int parseCount(StringView text, StringView option, int minimum)
{
    int value = 0;
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    const auto result = std::from_chars(begin, end, value);
    if (result.ec != std::errc{} || result.ptr != end || value < minimum)
    {
        throw BenchError("option '" + String{option} + "' needs an integer >= " +
                         std::to_string(minimum));
    }
    return value;
}

[[nodiscard]] Options parseArguments(int argc, char** argv)
{
    Options options;
    for (int index = 1; index < argc; ++index)
    {
        const StringView argument{argv[index]};
        if (argument == "--help" || argument == "-h")
        {
            options.help = true;
        }
        else if (argument == "--corpus")
        {
            options.corpusPath = nextArgument(argc, argv, index, argument);
        }
        else if (argument == "--iterations")
        {
            options.iterations =
                parseCount(nextArgument(argc, argv, index, argument), argument, 1);
        }
        else if (argument == "--warmup")
        {
            options.warmup = parseCount(nextArgument(argc, argv, index, argument), argument, 0);
        }
        else if (argument == "--filter")
        {
            options.filter = nextArgument(argc, argv, index, argument);
        }
        else
        {
            throw BenchError("unknown argument '" + String{argument} + "' (use --help)");
        }
    }
    return options;
}

void printUsage(std::ostream& out)
{
    out << "usage: binjson2_bench [--corpus <path>] [--iterations N] [--warmup N]"
           " [--filter <substr>]\n"
           "\n"
           "Measures the BinJson 2 benchmark corpus (ADR 0017) and writes CSV to stdout.\n"
           "  --corpus <path>    corpus file (default: "
        << DefaultCorpusPath
        << ")\n"
           "  --iterations N     measured iterations (default 7)\n"
           "  --warmup N         warm-up iterations (default 3)\n"
           "  --filter <substr>  only rows whose metric or document contains substr\n"
           "  --help, -h         show this help\n";
}

void run(const Options& options)
{
    const Corpus corpus = Corpus::load(options.corpusPath);
    const std::unique_ptr<TypeRegistry> registry = buildRegistry(corpus);
    writeHeader(std::cerr, corpus, options);

    const std::vector<PreparedDocument> documents = prepareDocuments(corpus, *registry);
    std::vector<Row> rows;
    runBareMetrics(documents, *registry, options, rows);
    runContainerMetrics(corpus, *registry, options, rows);
    runFileMetrics(corpus, *registry, options, rows);
    writeCsv(std::cout, std::move(rows));
}

} // namespace

int main(int argc, char** argv)
{
    try
    {
        const Options options = parseArguments(argc, argv);
        if (options.help)
        {
            printUsage(std::cout);
            return 0;
        }
        run(options);
    }
    catch (const BenchError& error)
    {
        std::cerr << "binjson2_bench: error: " << error.what() << '\n';
        return 2;
    }
    catch (const std::exception& error)
    {
        std::cerr << "binjson2_bench: error: " << error.what() << '\n';
        return 2;
    }
    return 0;
}

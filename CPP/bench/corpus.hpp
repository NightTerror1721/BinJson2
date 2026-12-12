#pragma once

// The shared benchmark corpus of ADR 0017 / PERF-001: the tracked JSON of
// spec/benchmarks/corpus.json, parsed into the documents and the vector-registry metadata the
// harnesses use. Benchmark-only support code; it adds no dependency to the binjson2 library.

#include <binjson2/core/types.hpp>

#include <optional>
#include <utility>
#include <vector>

namespace binjson2::bench {

// One field of a corpus registry struct, still as the corpus spells it ("float32", ...).
struct RegistryField final {
    String name{};
    String type{};
};

// One struct of the corpus registry. Ids are unique and sorted in the loaded corpus.
struct RegistryStruct final {
    UInt32 id = 0;
    String name{};
    std::vector<RegistryField> fields{};
};

// One extension of the corpus registry.
struct RegistryExtension final {
    UInt32 id = 0;
    String name{};
};

// One section of a sectioned container document.
struct CorpusSection final {
    String name{};
    UInt32 version = 0;
};

// One named corpus document: the complete bytes of a bare value or of a whole file.
struct CorpusDocument final {
    String name{};
    String description{};
    // True when the document uses the vector registry (structs 1/2/3, extension 40).
    bool usesRegistry = false;
    // Container metadata when the document is a whole file; empty/0 for a bare value.
    String kind{};
    UInt32 contentVersion = 0;
    // The document's own HMAC key, when it is signed.
    std::optional<ByteVector> hmacKey{};
    std::vector<CorpusSection> sections{};
    ByteVector bytes{};
};

// The loaded corpus: metadata plus the eight documents. Owns every byte; documents view their
// own `bytes`.
class Corpus final {
public:
    Corpus() = default;
    Corpus(const Corpus&) = delete;
    Corpus& operator=(const Corpus&) = delete;
    Corpus(Corpus&&) noexcept = default;
    Corpus& operator=(Corpus&&) noexcept = default;
    ~Corpus() = default;

    // Reads and parses the corpus. Throws BenchError with a clear message when the file is
    // missing, unreadable, not the corpus shape, or carries an invalid document.
    [[nodiscard]] static Corpus load(String pathText);

    // The path exactly as it was passed to load(), for messages and the machine header.
    [[nodiscard]] const String& pathText() const noexcept { return _pathText; }
    // FNV-1a 64 of the corpus file bytes: changes when the fixture changes.
    [[nodiscard]] UInt64 hash() const noexcept { return _hash; }

    [[nodiscard]] const std::vector<RegistryStruct>& structs() const noexcept { return _structs; }
    [[nodiscard]] const std::vector<RegistryExtension>& extensions() const noexcept
    {
        return _extensions;
    }
    // The 32-byte corpus HMAC key (root `hmacKey`, or 00..1F when the field is absent).
    [[nodiscard]] const ByteVector& hmacKey() const noexcept { return _hmacKey; }

    [[nodiscard]] const std::vector<CorpusDocument>& documents() const noexcept
    {
        return _documents;
    }
    [[nodiscard]] bool hasDocument(StringView name) const noexcept;
    // Throws BenchError naming the document when it is absent.
    [[nodiscard]] const CorpusDocument& document(StringView name) const;

private:
    Corpus(String pathText, UInt64 hash, std::vector<RegistryStruct> structs,
           std::vector<RegistryExtension> extensions, ByteVector hmacKey,
           std::vector<CorpusDocument> documents);

    String _pathText{};
    UInt64 _hash = 0;
    std::vector<RegistryStruct> _structs{};
    std::vector<RegistryExtension> _extensions{};
    ByteVector _hmacKey{};
    std::vector<CorpusDocument> _documents{};
};

} // namespace binjson2::bench

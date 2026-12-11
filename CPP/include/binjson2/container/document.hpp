#pragma once

// An opened, verified BinJson 2 file (spec/FORMAT.md, section 9). The C# reference is
// BJDocument.
//
// A verbatim body is a view into the caller's file, which must stay alive; a decompressed body
// is owned by the Document. `body()` is derived on every call from the owned buffer or the
// caller's span, so moving a Document cannot leave a stale pointer (the default move is
// correct by construction).
//
// Out-of-order use is caller error, not a data error (ADR 0005, section 7): reader() on a file
// with sections and sectionValue()/sectionReader() for a missing name assert in debug builds.

#include <binjson2/container/header.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/io/read_limits.hpp>
#include <binjson2/io/reader.hpp>

#include <span>
#include <vector>

namespace binjson2 {

class TypeRegistry;

// Index of one section inside the decoded body of a Document (spec/FORMAT.md, section 9.3).
struct SectionInfo final {
    String name{};
    // Version of the section's own content, chosen by the application.
    UInt32 version = 0;
    // Offset of the section value in the decoded body.
    Size offset = 0;
    // Bytes of the section value.
    Size length = 0;
};

class Document final {
public:
    // Constructed by decodeContainer after the envelope checks, decompression, section index
    // and optional value validation. `fileBody` is the stored body view when the body is not
    // compressed; `decodedBody` owns the decompressed bytes otherwise. `types`, when set, is
    // given to every reader from this Document and must outlive it (like the file).
    Document(Header header, Bytes fileBody, ByteVector decodedBody, ReadLimits limits,
             std::vector<SectionInfo> sections, const TypeRegistry* types = nullptr);

    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;
    // body() derives from _decodedBody and _fileBody, so the member-wise move is correct.
    Document(Document&&) noexcept = default;
    Document& operator=(Document&&) noexcept = default;
    ~Document() = default;

    [[nodiscard]] const Header& header() const noexcept { return _header; }

    // The decoded body: one bare value, or the section list when hasSections().
    [[nodiscard]] Bytes body() const noexcept
    {
        return _header.isCompressed() ? Bytes{_decodedBody.data(), _decodedBody.size()}
                                      : _fileBody;
    }

    [[nodiscard]] bool hasSections() const noexcept { return _header.hasSections(); }

    // Sections in file order.
    [[nodiscard]] std::span<const SectionInfo> sections() const noexcept
    {
        return std::span<const SectionInfo>{_sections.data(), _sections.size()};
    }

    // The named section, or nullptr when the file has none with that name.
    [[nodiscard]] const SectionInfo* section(StringView name) const noexcept;

    // The bytes of section `name` (one bare value), valid while the Document is alive. Used to
    // copy a section verbatim. Precondition: the section exists (asserted).
    [[nodiscard]] Bytes sectionValue(StringView name) const noexcept;

    [[nodiscard]] const ReadLimits& limits() const noexcept { return _limits; }

    // The registry given to decodeContainer, or nullptr. Its readers (and the DOM they build)
    // attach types from it, so a root read here has typed struct/block/extension access.
    [[nodiscard]] const TypeRegistry* types() const noexcept { return _types; }

    // A reader over the root value. Precondition: the file has no sections (asserted). The
    // Document (and, for a verbatim body, the caller's file) must outlive the reader.
    [[nodiscard]] Reader reader() const;

    // A reader over section `name`, with absolute body offsets. Precondition: the section
    // exists (asserted). The Document must outlive the reader.
    [[nodiscard]] Reader sectionReader(StringView name) const;

    // The root value as an owning DOM tree. Precondition: the file has no sections (asserted).
    [[nodiscard]] Result<Value> readRoot() const;
    // Section `name` as an owning DOM tree. Precondition: the section exists (asserted).
    [[nodiscard]] Result<Value> readSection(StringView name) const;

private:
    [[nodiscard]] const SectionInfo* find(StringView name) const noexcept;

    Header _header{};
    // View into the caller's file, used only when the body is not compressed.
    Bytes _fileBody{};
    // Owned decompressed body, used only when the body is compressed.
    ByteVector _decodedBody{};
    ReadLimits _limits{};
    std::vector<SectionInfo> _sections{};
    // Optional registered types for value readers; not owned.
    const TypeRegistry* _types = nullptr;
};

} // namespace binjson2

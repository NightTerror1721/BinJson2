#pragma once

// Implementation-only helpers of the container layer: parse the section list of a decoded body
// (spec/FORMAT.md, section 9.3) and validate every root value. Declared privately so
// container.cpp can call them without putting them on the public Document API.

#include <binjson2/container/document.hpp>
#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/io/read_limits.hpp>

#include <span>
#include <vector>

namespace binjson2 {

class TypeRegistry;

namespace detail {

// The section list of `body`, or the first C# BJDocument.IndexSections error: count limit at
// 0, count-fits check at the position after the count, name/version errors at their section
// offsets, length errors at the length varint, duplicates at the section start, trailing bytes
// at the first byte after the last section.
[[nodiscard]] Result<std::vector<SectionInfo>> indexSections(Bytes body,
                                                             const ReadLimits& limits);

// Reads every root once with Reader::skipValue + finish: one root for a body without sections,
// one root per section otherwise (with the section offset as the reader base offset). `types`
// is optional and only tightens raw struct/block size checks.
[[nodiscard]] Status validateSectionValues(Bytes body, bool hasSections,
                                           std::span<const SectionInfo> sections,
                                           const ReadLimits& limits,
                                           const TypeRegistry* types = nullptr);

} // namespace detail

} // namespace binjson2

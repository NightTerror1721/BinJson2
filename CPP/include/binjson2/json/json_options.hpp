#pragma once

// Options of the text-JSON mapping (spec/FORMAT.md, section 13). The C# reference is
// BJJsonOptions plus BJNonFinite. See docs/decisions/0009-text-json-api.md.
//
// `JsonOptions{}` is the reference default: compact output, tagged extended types, NaN and
// infinities are a programmer error, comments and trailing commas accepted when reading.
//
// Preconditions, asserted in debug builds (ADR 0005, section 7):
//   * indent is 0..MaxIndent (the C# ArgumentOutOfRangeException family);
//   * a TypeRegistry passed in is already sealed. It is not owned and must outlive the call.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>

namespace binjson2 {

class TypeRegistry;

// What to do with NaN and infinities, which JSON cannot represent (section 13).
enum class NonFinite : UInt8 {
    // Serializing is a programmer error (the C# InvalidOperationException).
    Throw = 0,
    // The strings "NaN", "Infinity" and "-Infinity", which read back as strings.
    AsString,
    // null, which reads back as null.
    AsNull,
};

// How serializeJson writes and what parseJson tolerates. Immutable; `with*` returns a copy.
class JsonOptions final {
public:
    // Spaces per level; 0 writes compact JSON on one line.
    static constexpr UInt8 MaxIndent = 16;

    JsonOptions() noexcept = default;

    // Preconditions, asserted in debug builds: indent <= MaxIndent and `types` is null or
    // sealed. The registry is a non-owning observer.
    JsonOptions(UInt8 indent, bool taggedExtendedTypes, NonFinite nonFinite, bool allowComments,
                bool allowTrailingCommas, const TypeRegistry* types) noexcept;

    JsonOptions(const JsonOptions&) = default;
    JsonOptions& operator=(const JsonOptions&) = default;
    JsonOptions(JsonOptions&&) noexcept = default;
    JsonOptions& operator=(JsonOptions&&) noexcept = default;
    ~JsonOptions() = default;

    [[nodiscard]] UInt8 indent() const noexcept { return _indent; }
    [[nodiscard]] bool taggedExtendedTypes() const noexcept { return _taggedExtendedTypes; }
    [[nodiscard]] NonFinite nonFinite() const noexcept { return _nonFinite; }
    [[nodiscard]] bool allowComments() const noexcept { return _allowComments; }
    [[nodiscard]] bool allowTrailingCommas() const noexcept { return _allowTrailingCommas; }
    // Registered types known by name, or nullptr; never owned, must be sealed.
    [[nodiscard]] const TypeRegistry* types() const noexcept { return _types; }

    // True when the indent is in range. The registry seal cannot be checked here because the
    // type is incomplete; the constructor asserts it.
    [[nodiscard]] bool isValid() const noexcept { return _indent <= MaxIndent; }

    // Immutable builders. `withIndent` asserts the new value is in range.
    [[nodiscard]] JsonOptions withIndent(UInt8 value) const noexcept
    {
        JsonOptions copy{*this};
        copy._indent = value;
        BINJSON2_ASSERT(copy.isValid());
        return copy;
    }

    [[nodiscard]] JsonOptions withTaggedExtendedTypes(bool value) const noexcept
    {
        JsonOptions copy{*this};
        copy._taggedExtendedTypes = value;
        return copy;
    }

    [[nodiscard]] JsonOptions withNonFinite(NonFinite value) const noexcept
    {
        JsonOptions copy{*this};
        copy._nonFinite = value;
        return copy;
    }

    [[nodiscard]] JsonOptions withAllowComments(bool value) const noexcept
    {
        JsonOptions copy{*this};
        copy._allowComments = value;
        return copy;
    }

    [[nodiscard]] JsonOptions withAllowTrailingCommas(bool value) const noexcept
    {
        JsonOptions copy{*this};
        copy._allowTrailingCommas = value;
        return copy;
    }

    // Precondition, asserted in debug builds: `types` is null or sealed.
    [[nodiscard]] JsonOptions withTypes(const TypeRegistry* types) const noexcept;

private:
    UInt8 _indent = 0;
    bool _taggedExtendedTypes = true;
    NonFinite _nonFinite = NonFinite::Throw;
    bool _allowComments = true;
    bool _allowTrailingCommas = true;
    const TypeRegistry* _types = nullptr;
};

} // namespace binjson2

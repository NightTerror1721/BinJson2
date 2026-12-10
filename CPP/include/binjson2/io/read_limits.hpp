#pragma once

// Every limit a reader enforces (spec/FORMAT.md, section 11).
//
// Lengths and counts are checked against these limits, and against the bytes left, before
// anything is allocated. The three presets match the reference implementation's
// BJReadLimits exactly; `ReadLimits{}` means Pack, like `default(BJReadLimits)` does in C#.
//
// An invalid limit set is a *programmer error*, not a data error (ADR 0005, section 7): the
// value constructor asserts in debug builds and isValid() is available for callers that
// validate untrusted configuration. It never produces an ErrorCode.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>

namespace binjson2 {

class ReadLimits final {
public:
    // Highest accepted maxDepth: tree readers recurse once per level, and this keeps them far
    // from a stack overflow (the C# MaxDepthCap).
    static constexpr Size MaxDepthCap = 1000;

    // The Pack preset. The default member initializers below hold exactly these values.
    ReadLimits() noexcept = default;

    // Precondition, asserted in debug builds: maxDecodedBytes > 0, 1 <= maxDepth <= MaxDepthCap,
    // maxNodes > 0. Every other limit is unsigned, so "non-negative" is structural.
    ReadLimits(UInt64 maxDecodedBytes, Size maxDepth, Size maxStringBytes, Size maxBinaryBytes,
               Size maxContainerCount, Size maxKeys, Size maxStrings, UInt64 maxNodes,
               Size maxSections, bool validateUtf8) noexcept
        : _maxDecodedBytes{maxDecodedBytes}, _maxDepth{maxDepth},
          _maxStringBytes{maxStringBytes}, _maxBinaryBytes{maxBinaryBytes},
          _maxContainerCount{maxContainerCount}, _maxKeys{maxKeys}, _maxStrings{maxStrings},
          _maxNodes{maxNodes}, _maxSections{maxSections}, _validateUtf8{validateUtf8}
    {
        BINJSON2_ASSERT(isValid());
    }

    ReadLimits(const ReadLimits&) = default;
    ReadLimits& operator=(const ReadLimits&) = default;
    ReadLimits(ReadLimits&&) noexcept = default;
    ReadLimits& operator=(ReadLimits&&) noexcept = default;
    ~ReadLimits() = default;

    // Saves: small, written by the game, possibly edited or damaged.
    static const ReadLimits Save;
    // Packs and levels from users: bigger, never trusted.
    static const ReadLimits Pack;
    // Data shipped with the game (Resources): generous limits, no UTF-8 validation.
    static const ReadLimits Trusted;

    [[nodiscard]] UInt64 maxDecodedBytes() const noexcept { return _maxDecodedBytes; }
    [[nodiscard]] Size maxDepth() const noexcept { return _maxDepth; }
    [[nodiscard]] Size maxStringBytes() const noexcept { return _maxStringBytes; }
    [[nodiscard]] Size maxBinaryBytes() const noexcept { return _maxBinaryBytes; }
    [[nodiscard]] Size maxContainerCount() const noexcept { return _maxContainerCount; }
    [[nodiscard]] Size maxKeys() const noexcept { return _maxKeys; }
    [[nodiscard]] Size maxStrings() const noexcept { return _maxStrings; }
    [[nodiscard]] UInt64 maxNodes() const noexcept { return _maxNodes; }
    [[nodiscard]] Size maxSections() const noexcept { return _maxSections; }
    [[nodiscard]] bool validateUtf8() const noexcept { return _validateUtf8; }

    // True for a limit set the constructor accepts. Never false for a value accepted in a
    // debug build.
    [[nodiscard]] bool isValid() const noexcept
    {
        return _maxDecodedBytes > 0 && _maxDepth >= 1 && _maxDepth <= MaxDepthCap &&
               _maxNodes > 0;
    }

    // Immutable builders: copy the limits and replace one field. The result is validated by
    // the value constructor, so an invalid override asserts like any other invalid limit set.
    [[nodiscard]] ReadLimits withMaxDecodedBytes(UInt64 value) const noexcept
    {
        return ReadLimits{value, _maxDepth, _maxStringBytes, _maxBinaryBytes,
                          _maxContainerCount, _maxKeys, _maxStrings, _maxNodes, _maxSections,
                          _validateUtf8};
    }

    [[nodiscard]] ReadLimits withMaxDepth(Size value) const noexcept
    {
        return ReadLimits{_maxDecodedBytes, value, _maxStringBytes, _maxBinaryBytes,
                          _maxContainerCount, _maxKeys, _maxStrings, _maxNodes, _maxSections,
                          _validateUtf8};
    }

    [[nodiscard]] ReadLimits withMaxStringBytes(Size value) const noexcept
    {
        return ReadLimits{_maxDecodedBytes, _maxDepth, value, _maxBinaryBytes,
                          _maxContainerCount, _maxKeys, _maxStrings, _maxNodes, _maxSections,
                          _validateUtf8};
    }

    [[nodiscard]] ReadLimits withMaxBinaryBytes(Size value) const noexcept
    {
        return ReadLimits{_maxDecodedBytes, _maxDepth, _maxStringBytes, value,
                          _maxContainerCount, _maxKeys, _maxStrings, _maxNodes, _maxSections,
                          _validateUtf8};
    }

    [[nodiscard]] ReadLimits withMaxContainerCount(Size value) const noexcept
    {
        return ReadLimits{_maxDecodedBytes, _maxDepth, _maxStringBytes, _maxBinaryBytes, value,
                          _maxKeys, _maxStrings, _maxNodes, _maxSections, _validateUtf8};
    }

    [[nodiscard]] ReadLimits withMaxKeys(Size value) const noexcept
    {
        return ReadLimits{_maxDecodedBytes, _maxDepth, _maxStringBytes, _maxBinaryBytes,
                          _maxContainerCount, value, _maxStrings, _maxNodes, _maxSections,
                          _validateUtf8};
    }

    [[nodiscard]] ReadLimits withMaxStrings(Size value) const noexcept
    {
        return ReadLimits{_maxDecodedBytes, _maxDepth, _maxStringBytes, _maxBinaryBytes,
                          _maxContainerCount, _maxKeys, value, _maxNodes, _maxSections,
                          _validateUtf8};
    }

    [[nodiscard]] ReadLimits withMaxNodes(UInt64 value) const noexcept
    {
        return ReadLimits{_maxDecodedBytes, _maxDepth, _maxStringBytes, _maxBinaryBytes,
                          _maxContainerCount, _maxKeys, _maxStrings, value, _maxSections,
                          _validateUtf8};
    }

    [[nodiscard]] ReadLimits withMaxSections(Size value) const noexcept
    {
        return ReadLimits{_maxDecodedBytes, _maxDepth, _maxStringBytes, _maxBinaryBytes,
                          _maxContainerCount, _maxKeys, _maxStrings, _maxNodes, value,
                          _validateUtf8};
    }

    [[nodiscard]] ReadLimits withValidateUtf8(bool value) const noexcept
    {
        return ReadLimits{_maxDecodedBytes, _maxDepth, _maxStringBytes, _maxBinaryBytes,
                          _maxContainerCount, _maxKeys, _maxStrings, _maxNodes, _maxSections,
                          value};
    }

private:
    // Pack, the default and the C# Default (spec/FORMAT.md, section 11).
    UInt64 _maxDecodedBytes = UInt64{64} << 20;
    Size _maxDepth = 64;
    Size _maxStringBytes = Size{4} << 20;
    Size _maxBinaryBytes = Size{32} << 20;
    Size _maxContainerCount = Size{1} << 20;
    Size _maxKeys = 65536;
    Size _maxStrings = Size{1} << 20;
    UInt64 _maxNodes = UInt64{16} << 20;
    Size _maxSections = 256;
    bool _validateUtf8 = true;
};

} // namespace binjson2

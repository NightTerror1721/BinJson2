#pragma once

// A seeded random DOM tree covering every logical type, the C# `RandomDom` used by JsonTests
// and LegacyV1Tests. Registered types are opaque (no registry), so a caller sees the raw
// struct/block/extension payloads. Bools, NaN and infinities are avoided in finiteOnly mode
// because JSON cannot carry them; the legacy export round trip uses finiteOnly = false.
//
// The generator is test-only (the shared test-support library) and deterministic for a seed.

#include <binjson2/core/types.hpp>
#include <binjson2/dom/value.hpp>

namespace test_support {

class RandomDom final {
public:
    RandomDom(binjson2::UInt64 seed, bool finiteOnly) noexcept;

    RandomDom(const RandomDom&) = delete;
    RandomDom& operator=(const RandomDom&) = delete;
    RandomDom(RandomDom&&) = delete;
    RandomDom& operator=(RandomDom&&) = delete;
    ~RandomDom() = default;

    // The next tree. `depth` is the caller's current nesting level.
    [[nodiscard]] binjson2::Value next(binjson2::Size depth = 0);

private:
    [[nodiscard]] binjson2::UInt64 nextRandom() noexcept;
    [[nodiscard]] binjson2::Float64 nextUnit() noexcept;
    [[nodiscard]] binjson2::Value typedArray();

    binjson2::UInt64 _state = 0;
    bool _finiteOnly = true;
    binjson2::Int32 _budget = 3000;
};

} // namespace test_support

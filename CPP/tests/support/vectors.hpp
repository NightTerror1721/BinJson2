#pragma once

// Locates and loads spec/vectors/*.json for the C++ conformance tests.
//
// Resolution order:
//   1. the BINJSON2_VECTORS environment variable (the vectors directory, or a repository
//      root that contains spec/vectors);
//   2. walking up from BINJSON2_REPO_ROOT, the compile-time repository root supplied by CMake.
//
// The parsed JSON is kept as-is; the header fields the harness needs are extracted into
// plain std types.

#include "json.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace test_support {

struct VectorField final {
    std::string name;
    std::string type;
};

struct VectorType final {
    std::uint32_t id = 0;
    std::string name;
    std::vector<VectorField> fields;
};

struct VectorSet final {
    std::string path;
    std::string format;
    std::int64_t formatVersion = 0;
    std::string generator;
    std::vector<VectorType> registry;
    std::vector<std::pair<std::uint32_t, std::string>> extensions;
    std::vector<JsonValue> vectors;
};

// Throws std::runtime_error when no spec/vectors directory can be found.
[[nodiscard]] std::string findVectorsDirectory();

// Loads one of values.json, containers.json or invalid.json.
[[nodiscard]] VectorSet loadVectorSet(std::string_view fileName);

} // namespace test_support

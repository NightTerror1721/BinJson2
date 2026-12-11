#pragma once

// Typed conformance-case models for spec/vectors/*.json (QA-002a).
//
// The existing `binjson2.vectors` test checks the vector files structurally. These models turn
// each file into cases a conformance runner can execute: the value, the expected bytes for a
// writer (decoded from `hex`), the container header/body description, and the expected error
// of a broken input. The execution half needs the writer/reader (`PORT-004`/`PORT-005`); this
// header deliberately contains no codec call.
//
// The models are test support: they use std types directly, like json.hpp and vectors.hpp.

#include <binjson2/core/errors.hpp>
#include <binjson2/io/read_limits.hpp>
#include <binjson2/types/registry.hpp>

#include "typed_value.hpp"
#include "vectors.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace test_support {

// The writer options of values.json. `intern` is the only option the vector generator exposes
// today; an unknown option is rejected instead of being silently ignored.
struct ValueOptions final {
    bool intern = false;
};

// One entry of values.json: the writer, with `options`, must produce exactly `expected`.
struct ValueCase final {
    std::string name;
    ValueOptions options;
    TypedValue value;
    std::vector<std::uint8_t> expected;
};

// One section of a container: a name, a version and an independent typed-notation value.
struct ContainerSection final {
    std::string name;
    std::uint64_t version = 0;
    TypedValue value;
};

// One entry of containers.json. Exactly one of `value` and `sections` is present. `input` is
// the decoded `hex`, kept for the execution half of QA-002.
struct ContainerCase final {
    std::string name;
    std::string kind; // four bytes; 00 00 00 00 is the "no kind" kind
    std::uint32_t contentVersion = 0;
    std::uint8_t flags = 0;
    std::optional<TypedValue> value;
    std::optional<std::vector<ContainerSection>> sections;
    std::optional<std::vector<std::uint8_t>> hmacKey;
    std::vector<std::uint8_t> input;
};

// A `limits` override. `preset` names one of the read-limit presets; every other key carries a
// numeric override. The order of the vector file is preserved.
struct LimitOverride final {
    std::string name;
    std::optional<std::string> preset;
    std::optional<std::uint64_t> value;
};

enum class RootKind : std::uint8_t {
    Value,
    Container,
};

// One entry of invalid.json: the reader must stop with `error`, and with `limit` when the code
// is LimitExceeded.
struct InvalidCase final {
    std::string name;
    RootKind root = RootKind::Value;
    std::vector<std::uint8_t> input;
    binjson2::ErrorCode error = binjson2::ErrorCode::None;
    binjson2::LimitKind limit = binjson2::LimitKind::None;
    std::vector<LimitOverride> limits;
    bool registry = false;
    std::string expectKind; // empty when the vector has no expectKind
    bool requireHmac = false;
    std::optional<std::vector<std::uint8_t>> hmacKey;
};

// Throws std::runtime_error (or TypedValueError for notation) when a file does not have the
// shape the vector README documents. Expected bytes are always decoded with detail::decodeHex.
[[nodiscard]] std::vector<ValueCase> loadValueCases(const VectorSet& set);
[[nodiscard]] std::vector<ContainerCase> loadContainerCases(const VectorSet& set);
[[nodiscard]] std::vector<InvalidCase> loadInvalidCases(const VectorSet& set);

// The ReadLimits an invalid case asks for: a preset plus the per-limit overrides of its
// `limits` object, applied in vector order. Shared by every conformance runner.
[[nodiscard]] binjson2::ReadLimits limitsFor(const InvalidCase& testCase);

// Registers every struct and extension of a vector file's top-level `registry`/`extensions`
// object and seals the registry. Field types are the format spellings; an unknown one is a
// vector-support error. The caller owns the registry and keeps it alive for the readers.
void registerVectorRegistry(binjson2::TypeRegistry& registry, const VectorSet& set);

} // namespace test_support

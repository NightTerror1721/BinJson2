#pragma once

// The BinJson 2 self-test (the C# BJSelfTest): runs the embedded copies of spec/vectors through
// this build's reader, writer, DOM, text JSON, registered types and container layer, so a game
// can call it in a development build to catch a platform whose behaviour differs (Mono in the
// editor vs IL2CPP, a big-endian host, a different compiler).
//
// What it checks, mirroring the C# reference:
//   * the platform (little-endian, 4/8-byte IEEE floats);
//   * the embedded vector registry (spec/vectors/README.md, ids 1/2/3 and 40) builds;
//   * every value vector: canonical text (with and without the registry), DOM write, JSON round
//     trip and transcode with known and unknown counts;
//   * every invalid value: the reader stops with the vector's code and limit;
//   * packed C++ structs (12/12/43 bytes), blocks, typed arrays and a converter-backed
//     extension, including the JSON and DOM forms of the extension;
//   * every container vector and its summary, every invalid container, and a Deflate + HMAC
//     encode/decode round trip written by this build;
//   * optionally, every struct of a game registry through its layout.
//
// `runSelfTest` never throws. Every check is wrapped, so a failing library call (which is a
// `Result` and not an exception) and a throwing user converter both turn into a report entry.
// The returned report is a passive result: `passed()`, `checks()`, `failures()` and a log line
// in `summary()`. Nothing here changes a format byte, a validation rule, a limit or an error
// code; the self-test only reads and writes values.
//
// The vectors are embedded from `include/binjson2/diagnostics/self_test_vectors.hpp`, generated
// by `tools/gen_selftest_cpp.py` from `spec/vectors`. That file is not a source of truth: the
// test `binjson2.self_test` re-reads the JSON and fails when the embedded copy is stale.

#include <binjson2/core/types.hpp>

#include <span>
#include <vector>

namespace binjson2 {

class TypeRegistry;

// The result of `runSelfTest`.
//
// A report is an immutable value: copyable and movable, no invariant beyond
// `checks() >= failures().size()` for a report produced by the self-test. The public constructor
// exists so a caller (and the test) can build a report from known counts and failures and read
// `summary()` without running the checks.
class SelfTestReport final {
public:
    SelfTestReport() = default;
    SelfTestReport(Size checks, std::vector<String> failures);

    SelfTestReport(const SelfTestReport&) = default;
    SelfTestReport& operator=(const SelfTestReport&) = default;
    SelfTestReport(SelfTestReport&&) noexcept = default;
    SelfTestReport& operator=(SelfTestReport&&) noexcept = default;
    ~SelfTestReport() = default;

    // True when every check passed (no failure was recorded).
    [[nodiscard]] bool passed() const noexcept { return _failures.empty(); }

    // Checks run, one per `Check` of the C# reference.
    [[nodiscard]] Size checks() const noexcept { return _checks; }

    // One line per failed check: the vector/check name and what went wrong, in run order.
    [[nodiscard]] std::span<const String> failures() const noexcept
    {
        return std::span<const String>{_failures.data(), _failures.size()};
    }

    // One line for the log, followed by the first ten failures and a count of the rest (the C#
    // BJSelfTestReport.Summary shape):
    //   BinJson2 2.0.0 self-test: X/Y checks passed
    //     FAIL <failure>
    //     ...
    //     ... and N more      (with U+2026, only when more than ten failed)
    [[nodiscard]] String summary() const;

private:
    Size _checks = 0;
    std::vector<String> _failures{};
};

// Runs the embedded vectors and the typed/container checks. `gameTypes` is optional: when set,
// every struct it registers is also checked through its layout (an extension is skipped, and
// no C++ type is required for a game struct). The registry is read, never modified.
[[nodiscard]] SelfTestReport runSelfTest(const TypeRegistry* gameTypes = nullptr);

} // namespace binjson2

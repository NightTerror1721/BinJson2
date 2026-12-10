#pragma once

// Minimal test support for the C++ conformance tests: a static registry, CHECK/REQUIRE
// macros with file:line reporting, and a main() helper. No third-party dependency.
//
// The support code may use std types directly and is deliberately not coupled to the public
// aliases in binjson2/core/types.hpp, which may still change.

#include <cstdio>
#include <exception>
#include <string>
#include <string_view>
#include <vector>

namespace test_support {

struct TestCase final {
    const char* name = "";
    void (*function)() = nullptr;
};

inline std::vector<TestCase>& testCases()
{
    static std::vector<TestCase> cases;
    return cases;
}

inline int& currentFailures()
{
    static int failures = 0;
    return failures;
}

inline void registerTest(const char* name, void (*function)())
{
    testCases().push_back(TestCase{name, function});
}

inline void reportFailure(const char* file, int line, std::string_view expression, std::string_view detail)
{
    ++currentFailures();
    std::fputs(file, stdout);
    std::printf(":%d: CHECK failed: ", line);
    std::fwrite(expression.data(), 1, expression.size(), stdout);
    if (!detail.empty())
    {
        std::fputs(" | ", stdout);
        std::fwrite(detail.data(), 1, detail.size(), stdout);
    }
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

inline void reportUncaught(const char* testName, const char* what)
{
    ++currentFailures();
    std::printf("[  EXCEPTION] %s: %s\n", testName, what);
    std::fflush(stdout);
}

inline int runAll()
{
    int failedTests = 0;
    int totalFailures = 0;

    for (const TestCase& testCase : testCases())
    {
        currentFailures() = 0;
        std::printf("[ RUN      ] %s\n", testCase.name);
        std::fflush(stdout);
        try
        {
            testCase.function();
        }
        catch (const std::exception& error)
        {
            reportUncaught(testCase.name, error.what());
        }
        catch (...)
        {
            reportUncaught(testCase.name, "unknown exception");
        }
        if (currentFailures() == 0)
        {
            std::printf("[       OK ] %s\n", testCase.name);
        }
        else
        {
            ++failedTests;
            totalFailures += currentFailures();
            std::printf("[  FAILED  ] %s (%d failed checks)\n", testCase.name, currentFailures());
        }
        std::fflush(stdout);
    }

    std::printf("%zu tests, %d failed, %d failed checks\n", testCases().size(), failedTests, totalFailures);
    return failedTests == 0 ? 0 : 1;
}

// Registers a test function at static-initialisation time. One definition per translation
// unit is enough; the registry lives in an inline function-local static, shared by all TUs.
class Registrar final {
public:
    Registrar(const char* name, void (*function)()) { registerTest(name, function); }
    Registrar(const Registrar&) = delete;
    Registrar& operator=(const Registrar&) = delete;
    Registrar(Registrar&&) = delete;
    Registrar& operator=(Registrar&&) = delete;
    ~Registrar() = default;
};

} // namespace test_support

#define BINJSON2_TEST(name)                                                                    \
    static void binjson2TestBody_##name();                                                     \
    static const ::test_support::Registrar binjson2TestRegistrar_##name{#name,                 \
                                                                       &binjson2TestBody_##name}; \
    static void binjson2TestBody_##name()

#define BINJSON2_CHECK(...)                                                                    \
    do                                                                                         \
    {                                                                                          \
        if (!(__VA_ARGS__))                                                                    \
        {                                                                                      \
            ::test_support::reportFailure(__FILE__, __LINE__, #__VA_ARGS__, {});               \
        }                                                                                      \
    } while (false)

#define BINJSON2_REQUIRE(...)                                                                  \
    do                                                                                         \
    {                                                                                          \
        if (!(__VA_ARGS__))                                                                    \
        {                                                                                      \
            ::test_support::reportFailure(__FILE__, __LINE__, #__VA_ARGS__, {});               \
            return;                                                                            \
        }                                                                                      \
    } while (false)

#define BINJSON2_CHECK_MSG(expression, ...)                                                    \
    do                                                                                         \
    {                                                                                          \
        if (!(expression))                                                                     \
        {                                                                                      \
            ::test_support::reportFailure(__FILE__, __LINE__, #expression, __VA_ARGS__);        \
        }                                                                                      \
    } while (false)

#define BINJSON2_REQUIRE_MSG(expression, ...)                                                  \
    do                                                                                         \
    {                                                                                          \
        if (!(expression))                                                                     \
        {                                                                                      \
            ::test_support::reportFailure(__FILE__, __LINE__, #expression, __VA_ARGS__);        \
            return;                                                                            \
        }                                                                                      \
    } while (false)

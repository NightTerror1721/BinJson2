cmake_minimum_required(VERSION 3.25)

# C is enabled for the vendored miniz translation unit only (ADR 0007); the library itself is
# C++23.
project(BinJson2 VERSION 2.0.0 LANGUAGES C CXX)

option(BINJSON2_BUILD_TESTS "Build the BinJson2 C++ tests" ON)
option(BINJSON2_BUILD_BENCH "Build the BinJson2 benchmark harness (Release tool, not a test)" OFF)

# The tests locate spec/vectors by walking up from this compile-time repository root when
# BINJSON2_VECTORS is not set.
get_filename_component(BINJSON2_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
file(TO_CMAKE_PATH "${BINJSON2_REPO_ROOT}" BINJSON2_REPO_ROOT)

# One place for the warning policy so every target compiles with the same flags. Warnings are
# never silenced; a warning in new code is a defect. Vendored code is the single documented
# exception: it is built with its own upstream-default flags and never edited to fit this one.
add_library(binjson2_warnings INTERFACE)
if(MSVC)
    target_compile_options(binjson2_warnings INTERFACE /W4 /permissive-)
else()
    target_compile_options(binjson2_warnings INTERFACE -Wall -Wextra -Wpedantic)
endif()

# Vendored raw Deflate (docs/decisions/0007-deflate-backend.md). The defines and the include
# directory are PUBLIC so the wrapper and miniz see the same configuration, but the library
# links this target PRIVATE: no miniz header or include path reaches a consumer of binjson2.
# The archive, stdio and zlib-name compatibility surfaces are compiled out.
add_library(binjson2_miniz STATIC third_party/miniz/miniz.c)
target_compile_definitions(binjson2_miniz PUBLIC
    MINIZ_NO_ARCHIVE_APIS
    MINIZ_NO_STDIO
    MINIZ_NO_ZLIB_COMPATIBLE_NAMES
)
target_include_directories(binjson2_miniz
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz
)
set_target_properties(binjson2_miniz PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
    # A consumer may link binjson2 into a shared object; the vendored objects must be PIC.
    POSITION_INDEPENDENT_CODE ON
)

add_library(binjson2
    src/version.cpp
    src/container/container.cpp
    src/container/document.cpp
    src/container/header.cpp
    src/core/errors.cpp
    src/diagnostics/canonical.cpp
    src/diagnostics/dump.cpp
    src/diagnostics/self_test.cpp
    src/diagnostics/self_test_vectors.cpp
    src/dom/array.cpp
    src/dom/block.cpp
    src/dom/dom_reader.cpp
    src/dom/dom_writer.cpp
    src/dom/extension.cpp
    src/dom/guid.cpp
    src/dom/object.cpp
    src/dom/struct_value.cpp
    src/dom/tree_ops.cpp
    src/dom/typed_array.cpp
    src/dom/value.cpp
    src/files/file.cpp
    src/files/file_error.cpp
    src/files/file_types.cpp
    src/files/path_text.cpp
    src/files/physical_file_system.cpp
    src/internal/deflate.cpp
    src/internal/guid_text.cpp
    src/io/read_limits.cpp
    src/io/reader.cpp
    src/io/writer.cpp
    src/json/json_options.cpp
    src/json/json_parser.cpp
    src/json/json_text.cpp
    src/json/json_writer.cpp
    src/legacy/v1.cpp
    src/types/registry.cpp
    src/types/struct_layout.cpp
)
add_library(binjson2::binjson2 ALIAS binjson2)

target_include_directories(binjson2
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        # Private implementation headers are included as <internal/...>. The tests use the
        # same root so they exercise the one implementation instead of a copy.
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_features(binjson2 PUBLIC cxx_std_23)
set_target_properties(binjson2 PROPERTIES CXX_EXTENSIONS OFF)
target_link_libraries(binjson2 PRIVATE binjson2_warnings binjson2_miniz)

if(BINJSON2_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# Benchmark harness of ADR 0017 / PERF-001. A Release tool: it is never a CTest target and the
# default build does not compile it. It reads spec/benchmarks/corpus.json through the configured
# repository root, so a run from any working directory finds the tracked fixture.
if(BINJSON2_BUILD_BENCH)
    add_executable(binjson2_bench
        bench/bench.cpp
        bench/corpus.cpp
        bench/mini_json.cpp
    )
    target_link_libraries(binjson2_bench PRIVATE binjson2::binjson2 binjson2_warnings)
    set_target_properties(binjson2_bench PROPERTIES CXX_EXTENSIONS OFF)
    target_compile_definitions(binjson2_bench PRIVATE
        BINJSON2_REPO_ROOT="${BINJSON2_REPO_ROOT}"
        BINJSON2_BENCH_BUILD_TYPE="$<CONFIG>"
    )
endif()

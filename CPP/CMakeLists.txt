cmake_minimum_required(VERSION 3.25)

project(BinJson2 VERSION 2.0.0 LANGUAGES CXX)

option(BINJSON2_BUILD_TESTS "Build the BinJson2 C++ tests" ON)

# The tests locate spec/vectors by walking up from this compile-time repository root when
# BINJSON2_VECTORS is not set.
get_filename_component(BINJSON2_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
file(TO_CMAKE_PATH "${BINJSON2_REPO_ROOT}" BINJSON2_REPO_ROOT)

# One place for the warning policy so every target compiles with the same flags. Warnings are
# never silenced; a warning in new code is a defect.
add_library(binjson2_warnings INTERFACE)
if(MSVC)
    target_compile_options(binjson2_warnings INTERFACE /W4 /permissive-)
else()
    target_compile_options(binjson2_warnings INTERFACE -Wall -Wextra -Wpedantic)
endif()

add_library(binjson2
    src/version.cpp
    src/core/errors.cpp
    src/io/read_limits.cpp
    src/io/reader.cpp
    src/io/writer.cpp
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
target_link_libraries(binjson2 PRIVATE binjson2_warnings)

if(BINJSON2_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

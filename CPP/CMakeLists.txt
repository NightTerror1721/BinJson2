cmake_minimum_required(VERSION 3.25)

project(BinJson2 VERSION 2.0.0 LANGUAGES CXX)

option(BINJSON2_BUILD_TESTS "Build the BinJson2 C++ tests" ON)

add_library(binjson2
    src/version.cpp
)
add_library(binjson2::binjson2 ALIAS binjson2)

target_include_directories(binjson2
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_compile_features(binjson2 PUBLIC cxx_std_23)
set_target_properties(binjson2 PROPERTIES CXX_EXTENSIONS OFF)

if(BINJSON2_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

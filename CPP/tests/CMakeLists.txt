add_executable(binjson2_tests
    test_version.cpp
)

target_link_libraries(binjson2_tests PRIVATE binjson2::binjson2)

add_test(NAME binjson2.version COMMAND binjson2_tests)

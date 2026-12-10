add_executable(binjson2_version_tests
    test_version.cpp
)
target_link_libraries(binjson2_version_tests PRIVATE binjson2::binjson2)
add_test(NAME binjson2.version COMMAND binjson2_version_tests)

add_executable(binjson2_types_tests
    test_types.cpp
)
target_link_libraries(binjson2_types_tests PRIVATE binjson2::binjson2)
add_test(NAME binjson2.types COMMAND binjson2_types_tests)

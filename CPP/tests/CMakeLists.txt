# Test-support library: the tiny test registry, the strict JSON reader for the vector files,
# the spec/vectors locator, the typed-notation value model and the conformance-case models. It
# is test-only and never linked into the library.
add_library(binjson2_test_support STATIC
    support/json.cpp
    support/memory_file_system.cpp
    support/random_dom.cpp
    support/vectors.cpp
    support/typed_value.cpp
    support/conformance_cases.cpp
    support/writer_typed.cpp
    support/reader_typed.cpp
)
target_include_directories(binjson2_test_support
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
    # The support code reuses the library's internal primitives (decodeHex) instead of keeping
    # a second copy of them.
    PRIVATE ${PROJECT_SOURCE_DIR}/src
)
target_link_libraries(binjson2_test_support
    PUBLIC binjson2::binjson2
    PRIVATE binjson2_warnings
)
target_compile_definitions(binjson2_test_support PRIVATE BINJSON2_REPO_ROOT="${BINJSON2_REPO_ROOT}")

add_executable(binjson2_version_tests
    test_version.cpp
)
target_link_libraries(binjson2_version_tests PRIVATE binjson2::binjson2 binjson2_warnings)
add_test(NAME binjson2.version COMMAND binjson2_version_tests)

add_executable(binjson2_types_tests
    test_types.cpp
)
target_link_libraries(binjson2_types_tests PRIVATE binjson2::binjson2 binjson2_warnings)
add_test(NAME binjson2.types COMMAND binjson2_types_tests)

add_executable(binjson2_errors_tests
    test_errors.cpp
)
target_link_libraries(binjson2_errors_tests PRIVATE binjson2::binjson2 binjson2_warnings)
add_test(NAME binjson2.errors COMMAND binjson2_errors_tests)

add_executable(binjson2_json_tests
    test_json.cpp
)
target_link_libraries(binjson2_json_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.json COMMAND binjson2_json_tests)

add_executable(binjson2_vectors_tests
    test_vectors.cpp
)
target_link_libraries(binjson2_vectors_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.vectors COMMAND binjson2_vectors_tests)

add_executable(binjson2_varint_tests
    test_varint.cpp
)
target_include_directories(binjson2_varint_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_varint_tests PRIVATE binjson2::binjson2 binjson2_warnings)
add_test(NAME binjson2.varint COMMAND binjson2_varint_tests)

add_executable(binjson2_utf8_tests
    test_utf8.cpp
)
target_include_directories(binjson2_utf8_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_utf8_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.utf8 COMMAND binjson2_utf8_tests)

add_executable(binjson2_hex_tests
    test_hex.cpp
)
target_include_directories(binjson2_hex_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_hex_tests PRIVATE binjson2::binjson2 binjson2_warnings)
add_test(NAME binjson2.hex COMMAND binjson2_hex_tests)

add_executable(binjson2_xxhash64_tests
    test_xxhash64.cpp
)
target_include_directories(binjson2_xxhash64_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_xxhash64_tests PRIVATE binjson2::binjson2 binjson2_warnings)
add_test(NAME binjson2.xxhash64 COMMAND binjson2_xxhash64_tests)

add_executable(binjson2_sha256_tests
    test_sha256.cpp
)
target_include_directories(binjson2_sha256_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_sha256_tests PRIVATE binjson2::binjson2 binjson2_warnings)
add_test(NAME binjson2.sha256 COMMAND binjson2_sha256_tests)

add_executable(binjson2_hmac_tests
    test_hmac.cpp
)
target_include_directories(binjson2_hmac_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_hmac_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.hmac COMMAND binjson2_hmac_tests)

add_executable(binjson2_deflate_tests
    test_deflate.cpp
)
target_include_directories(binjson2_deflate_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_deflate_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.deflate COMMAND binjson2_deflate_tests)

add_executable(binjson2_typed_tests
    test_typed.cpp
)
target_include_directories(binjson2_typed_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_typed_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.typed COMMAND binjson2_typed_tests)

add_executable(binjson2_writer_tests
    test_writer.cpp
)
target_include_directories(binjson2_writer_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_writer_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.writer COMMAND binjson2_writer_tests)

add_executable(binjson2_reader_tests
    test_reader.cpp
)
target_include_directories(binjson2_reader_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_reader_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.reader COMMAND binjson2_reader_tests)

add_executable(binjson2_container_tests
    test_container.cpp
)
target_include_directories(binjson2_container_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_container_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.container COMMAND binjson2_container_tests)

add_executable(binjson2_registry_tests
    test_registry.cpp
)
target_include_directories(binjson2_registry_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_registry_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.registry COMMAND binjson2_registry_tests)

add_executable(binjson2_dom_tests
    test_dom.cpp
)
target_include_directories(binjson2_dom_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_dom_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.dom COMMAND binjson2_dom_tests)
# ADR 0008: a DOM that contains itself is the one documented cycle leak (shared_ptr cannot
# reclaim it); the freeze test deliberately creates one. Keep leak detection for every other
# target and disable it only for this intentional cycle.
set_tests_properties(binjson2.dom PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0:abort_on_error=1"
)

# Text JSON (spec/FORMAT.md section 13, PORT-009). The target name distinguishes it from
# binjson2.json, which tests the test-support vector reader, not the library.
add_executable(binjson2_text_json_tests
    test_text_json.cpp
)
target_include_directories(binjson2_text_json_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_text_json_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.text_json COMMAND binjson2_text_json_tests)

# Typed converters, type-keyed registration and typed DOM access (spec/FORMAT.md section 7,
# PORT-012b, ADR 0010): the converter seam, a Vec3-style struct/block, a converter-backed
# extension and the chrono adapter.
add_executable(binjson2_typed_converters_tests
    test_typed_converters.cpp
)
target_include_directories(binjson2_typed_converters_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_typed_converters_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.typed_converters COMMAND binjson2_typed_converters_tests)

# Typed Writer/Reader overloads, tolerant struct reads, JSON converter payloads and the typed DOM
# conveniences (spec/FORMAT.md sections 7 and 13, PORT-012c, ADR 0012).
add_executable(binjson2_typed_io_tests
    test_typed_io.cpp
)
target_include_directories(binjson2_typed_io_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_typed_io_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.typed_io COMMAND binjson2_typed_io_tests)

# The file layer (spec/FORMAT.md sections 9 and 14, PORT-011, ADR 0011): atomic writes with
# backups, fallback reads, header-first loading and the in-memory file system.
add_executable(binjson2_files_tests
    test_files.cpp
)
target_include_directories(binjson2_files_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_files_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.files COMMAND binjson2_files_tests)

# Typed-array convenience overloads (spec/FORMAT.md section 6, PORT-012d, ADR 0013): the
# Writer writeArray/writeTypedArray family and the Reader read*Array family.
add_executable(binjson2_typed_arrays_tests
    test_typed_arrays.cpp
)
target_include_directories(binjson2_typed_arrays_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_typed_arrays_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.typed_arrays COMMAND binjson2_typed_arrays_tests)

# Diagnostics (PORT-013a, ADR 0014): the canonical text, the reader-to-writer transcode, the
# annotated dump and the statistics. Read-only text; no format change.
add_executable(binjson2_diagnostics_tests
    test_diagnostics.cpp
)
target_include_directories(binjson2_diagnostics_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_diagnostics_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.diagnostics COMMAND binjson2_diagnostics_tests)

# The embedded self-test (spec/vectors, PORT-013b, ADR 0016): the generated vector copies run
# through this build's reader, writer, DOM, text JSON, registered types and container layer, and
# the test re-reads spec/vectors to prove the embedded copy is fresh.
add_executable(binjson2_self_test_tests
    test_self_test.cpp
)
target_include_directories(binjson2_self_test_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_self_test_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.self_test COMMAND binjson2_self_test_tests)

# Legacy BinJson v1 import and transition export (spec/FORMAT.md section 14, PORT-014,
# ADR 0015): every type byte, the limits, the export mapping, readAny/detect and the
# sectioned precondition.
add_executable(binjson2_legacy_tests
    test_legacy.cpp
)
target_include_directories(binjson2_legacy_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(binjson2_legacy_tests PRIVATE binjson2_test_support binjson2_warnings)
add_test(NAME binjson2.legacy COMMAND binjson2_legacy_tests)

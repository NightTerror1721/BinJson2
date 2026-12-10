# Handoff — 2026-12-10 — C++ error model, API shape and conformance harness

## Task

DOC-001 (C++ error model ADR), DOC-002 (C++ API/ownership ADR) and QA-001 (test-only vector
harness).

## Owner

`cpp-porter` (proposal and implementation), coordinator (review, approval, memory).

## Status

`done`

## Changed

* `docs/decisions/0005-cpp-error-model.md`: accepted. `std::expected` at the boundary, sticky
  `std::optional<Error>` plus `bool` internally, `BINJSON2_ASSERT` for misuse,
  `std::bad_alloc` outside the error model.
* `docs/decisions/0006-cpp-api-and-ownership.md`: accepted. Compiled library, `Bytes` in /
  caller buffer or `ByteVector` out, move-only reader, ordered flat tables,
  `Number(NumberKind, UInt64 bits)`, `Byte = std::uint8_t` (migration `PORT-000`).
* `CPP/include/binjson2/core/errors.hpp`, `CPP/src/core/errors.cpp`: 32 `ErrorCode` values,
  10 `LimitKind` values, `Error`, `Result<T>`/`Status`, `codeName`/`limitName`, C#-shaped
  `to_string()`.
* `CPP/tests/support/`: `test_support.hpp`, `json.*`, `vectors.*`; test-only, no third-party
  dependency.
* `CPP/tests/test_errors.cpp`, `test_json.cpp`, `test_vectors.cpp`; CTest names
  `binjson2.errors`, `binjson2.json`, `binjson2.vectors`.
* `CPP/CMakeLists.txt`, `CPP/tests/CMakeLists.txt`: `binjson2_warnings`, support library,
  repository-root define.
* `docs/memory/status.md`, `backlog.md`, `questions.md`, `porting-log.md`, `gotchas.md`,
  `docs/architecture/cpp.md`, `docs/project/build-and-test.md`,
  `docs/porting/parity-matrix.md`, `docs/decisions/README.md`.

## Verified

* `cmake -S CPP -B CPP/build/verify -G Ninja -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Debug`
  + `cmake --build` + `ctest --output-on-failure`: **5/5 passed**, zero warnings (GCC 15.2,
  Ninja 1.13.2, CMake 4.2.1).
* MSVC Visual Studio 18 2026 preset: `cmake --build --preset debug` + `ctest --preset debug`:
  **5/5 passed**.
* `binjson2_vectors_tests.exe`: `55 values, 6 containers, 49 invalid`.
* Negative check: `BINJSON2_VECTORS` pointing to a directory without the files fails all
  tests with a clear message (the harness is not vacuous).
* C# untouched: `git diff CSharp spec tools` is empty; the C# suite remains 533 passed,
  2 skipped.

## Parity

No format code yet, so no C#/C++ byte divergence. `ErrorCode`/`LimitKind` names, numeric
values and order mirror `BJErrorCode`/`BJLimitKind`; `to_string()` matches the
`BJFormatException` message shape. The vector test resolves every expected `error`/`limit`
string through `codeName`/`limitName`.

## Open questions

* `Q-003`: DOM node storage representation (tagged value + arena vs `std::variant`); ownership
  is fixed, the container is not.
* `Q-004` Deflate backend; `Q-005` file-system seam; `Q-006` Unity distribution.
* `Q-007`: sanitizer runs need MSVC or Clang; the local MinGW GCC 15.2 lacks
  `libubsan`/`libasan`.
* `Q-008`: benchmark corpus and performance budget.

## Next

`PORT-000` (`Byte` alias migration), then `PORT-001` (varint/zigzag) and `PORT-002`
(UTF-8/hex/xxHash64). `QA-002` turns the loaded vectors into an executable conformance
runner.

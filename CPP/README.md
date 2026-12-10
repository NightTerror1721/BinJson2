# BinJson 2 — C++23 port

This folder will contain the modern C++23 implementation of BinJson 2. It is a port of
the completed C# reference implementation, checked against the language-independent
specification and vectors in [`../spec/`](../spec/).

The current tree is a buildable slice of the port:

* `include/binjson2/` — public API: the common aliases in `core/types.hpp` (`Byte` is
  `std::uint8_t`, ADR 0006), the version header, the error model in `core/errors.hpp`
  (ADR 0005), and the canonical writer in `io/writer.hpp` plus its immutable
  `io/writer_options.hpp`.
* `include/binjson2/detail/` — implementation details a public class holds by value.
  `key_set_stack.hpp` is the per-open-object duplicate-key guard shared with the future
  reader; it is not part of the documented API.
* `src/internal/` — the shared, header-only primitives the codec inlines:
  * `varint.hpp` — LEB128 varint and zigzag (`spec/FORMAT.md` §2);
  * `utf8.hpp` — strict UTF-8 validation matching the C# `BJUtf8.IsValid` (§10);
  * `hex.hpp` — lower-case hex decode/encode for diagnostics and the self-test;
  * `xxhash64.hpp` — incremental XXH64 for the container header and body (§9.1);
  * `sha256.hpp` — incremental SHA-256 (FIPS 180-4), the hash under the container MAC;
  * `hmac.hpp` — HMAC-SHA256 of header ‖ stored body (§9.2) and the constant-time compare.
* `src/io/writer.cpp` — the writer core: scalars, arrays, objects, the per-root key and
  string tables, typed arrays, and raw struct/block/extension values (§3–§8, §12.1). The
  typed wrappers that take a registry layout are `PORT-012`.
* `tests/support/` — the test-only harness: a dependency-free registry
  (`test_support.hpp`), a strict JSON reader for the vector files (`json.*`), the
  `spec/vectors` locator (`vectors.*`), the typed-notation value model (`typed_value.*`),
  the typed conformance cases (`conformance_cases.*`) and the typed-model writer bridge
  (`writer_typed.*`).
* `tests/` — thirteen CTest targets: `binjson2.version`, `binjson2.types`, `binjson2.errors`,
  `binjson2.json`, `binjson2.vectors`, `binjson2.varint`, `binjson2.utf8`, `binjson2.hex`,
  `binjson2.xxhash64`, `binjson2.sha256`, `binjson2.hmac`, `binjson2.typed` and
  `binjson2.writer` (the 55 `values.json` encoder cases plus the canonical boundary cases).

The format implementation is added module by module. C++ is behaviourally equivalent to the
C# reference, not structurally identical: it chooses its own modules, data structures and
API to be as fast and memory-efficient as practical, without losing a feature or changing the
format. See:

* [`../spec/FORMAT.md`](../spec/FORMAT.md) — normative format.
* [`../docs/architecture/cpp.md`](../docs/architecture/cpp.md) — planned module layout.
* [`../docs/architecture/cpp-style.md`](../docs/architecture/cpp-style.md) — naming, class
  design, SOLID, Clean Code and the common types header.
* [`../docs/porting/parity-matrix.md`](../docs/porting/parity-matrix.md) — what is ported.
* [`../AGENTS.md`](../AGENTS.md) — ownership and workflow.

## Build and test

```powershell
cmake -S CPP -B CPP/build -DCMAKE_BUILD_TYPE=Debug
cmake --build CPP/build --config Debug
ctest --test-dir CPP/build -C Debug --output-on-failure
```

Or, with CMake presets:

```powershell
cd CPP
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

C++23 is required. The port must not depend on the C# code at run time; C# is a behavioural
model and conformance oracle, not a linked library and not a required source layout.
Performance is a first-class goal: conformance first, then measure and optimize the C++ hot
paths.

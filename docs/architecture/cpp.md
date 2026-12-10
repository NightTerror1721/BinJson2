# C++ architecture

`CPP/` is the C++23 port. The current tree is a buildable skeleton: a library target, the
common types header, a public `version.hpp`, a `version.cpp` and two CTest tests. The
format implementation is added module by module, using the C# library as a model and
`spec/FORMAT.md` as the contract.

## Coding standard

All C++ code follows [`cpp-style.md`](cpp-style.md). In short:

* files and directories `snake_case`;
* functions and variables `camelCase`, private members `_camelCase`;
* types and constants `PascalCase`;
* namespaces lowercase;
* `enum class` with `PascalCase` enumerators;
* macros `BINJSON2_UPPER_SNAKE_CASE`, only when a language feature cannot replace them.

Classes declare their constructors, destructor, copy/move operations and operators
deliberately (`= default`, `= delete`, or a documented implementation). The default is the
Rule of Zero; resource-owning types make the Rule of Five explicit.

Basic and frequently used types come from
[`CPP/include/binjson2/core/types.hpp`](../../CPP/include/binjson2/core/types.hpp):
`Byte`, `Bytes`, `MutableBytes`, `ByteVector`, `String`, `StringView`, `Size`, `Offset`,
the fixed-width `Int*`/`UInt*` aliases, `Float32` and `Float64`.

## Goals

* Same canonical bytes as the C# writer for the same options and value.
* Same accept/reject decision, error code and limit as the C# reader.
* Same DOM and text JSON mapping, including integer/float width and registered types.
* Same container/file behaviour: header, checksum, HMAC, Deflate, sections, fallback reads.
* Idiomatic C++23 API, but no semantic divergence.

## Non-goals

* Linking to or loading the C# library at run time.
* Unity, engine types or game-specific registries.
* A new format. If the port needs a format clarification, it goes through
  `spec-vectors`, an ADR and new vectors.

## Planned module layout

```text
CPP/
├── include/binjson2/          Public API
│   ├── version.hpp
│   ├── core/                  common types, tags, versions, timestamps
│   ├── io/                    reader, writer, options
│   ├── dom/                   value tree
│   ├── json/                  text JSON
│   ├── container/             header, document, sections, integrity
│   ├── files/                 file I/O and fallback
│   ├── types/                 registry, layouts, converters
│   ├── diagnostics/           self-test, dump, canonical text
│   └── legacy/                v1 import/export
├── src/                       Implementation, mirroring the public groups
│   ├── internal/              varint, UTF-8, hex, HMAC, xxHash64, buffers
│   └── ...
└── tests/                     CTest executables
```

The exact header names are decided as each module is ported. A source file should not be
added to `src/` without its public header and a test in the same change.

## Mapping to C#

| C# concern | C++ target |
|------------|------------|
| `Core` | `include/binjson2/core/` |
| `Internal` | `src/internal/`, private headers in `src/internal/` |
| `Reading` | `include/binjson2/io/reader.hpp` + `src/io/reader*.cpp` |
| `Writing` | `include/binjson2/io/writer.hpp` + `src/io/writer*.cpp` |
| `Dom` | `include/binjson2/dom/` + `src/dom/` |
| `Json` | `include/binjson2/json/` + `src/json/` |
| `Types` | `include/binjson2/types/` + `src/types/` |
| `Container` | `include/binjson2/container/` + `src/container/` |
| `Files` | `include/binjson2/files/` + `src/files/` |
| `Diagnostics` | `include/binjson2/diagnostics/` + `src/diagnostics/` |
| `Legacy` | `include/binjson2/legacy/` + `src/legacy/` |
| `Conversion` | `include/binjson2/types/converter.hpp` |

The detailed file mapping is in
[`../porting/csharp-to-cpp-map.md`](../porting/csharp-to-cpp-map.md).

## Porting order

1. Primitives: varint, zigzag, UTF-8, hex, xxHash64, HMAC-SHA256, Deflate boundary.
2. Writer core and reader core for the F1 value set.
3. Read limits and error codes.
4. DOM and text JSON.
5. Containers, header, checksum, MAC, sections and files.
6. Typed arrays and registered types.
7. Diagnostics, self-test/dump, legacy v1 and converters.
8. Differential and fuzz harness on top of the vectors.

Do not start a higher layer before its primitives have vector-backed tests.

## Design decisions still open

These need an ADR before the affected module is written. They are tracked in
[`../memory/questions.md`](../memory/questions.md).

### Error model

C# throws `BJFormatException` with a code, limit, offset and path; wrong call order throws
`InvalidOperationException`. C++ options:

* exceptions: closest behavioural parity, simplest direct port;
* `std::expected<T, error>`: explicit, no exception policy issues, but pervasive signature
  changes and more verbose call sites;
* a hybrid: expected-based public API with an exception wrapper.

The reader must still stop at the same check and report the same code/limit/offset.

### Public API shape

* compiled library (current CMake target) vs header-only;
* value types with `std::span`/`std::string_view` inputs vs owning types;
* whether the streaming reader is a move-only cursor object, a template over a source, or
  a view with an explicit context.

### Memory and ownership

* DOM nodes: owning `std::variant`, tagged union, or a small handle/index arena;
* binary payloads: `std::vector<std::byte>` vs `std::string` vs a span into the input with
  an ownership flag;
* string interning and key tables: `std::unordered_map` vs sorted vectors;
* pooling/arena behaviour: match C# allocation discipline where it affects limits, not as
  a performance promise.

### Byte order and representation

The format is little-endian by definition. The port must not rely on host endianness or
type punning. Use explicit byte loads/stores; `std::bit_cast` is acceptable for
float<->bits conversion.

### Deflate

The C# implementation uses `System.IO.Compression.DeflateStream`. C++ must choose a
dependency or a small implementation. This is the one place where compressed bytes may
differ; the format only requires that the decompressed document matches. A third-party
dependency needs an ADR and a comparison test.

### File system

C# has `IBJFileSystem` for testability. C++ should keep an injectable file-system seam
(functions, an interface, or a template policy) so atomic writes, backups and fallback
reads can be tested without touching the real disk.

## Testing

* Every vector group gets a C++ test that consumes `spec/vectors/*.json` directly; do not
  copy expected bytes into the test source.
* Add unit tests for primitives and malformed input, not just round trips.
* Run under sanitizers where the toolchain supports it (address/undefined).
* A test must fail when the implementation disagrees with a vector; do not normalize the
  output to make it pass.
* The C++ test harness locates `spec/vectors` from the source tree or an environment
  variable, never from an absolute path.

## Build

The CMake target is `binjson2` (alias `binjson2::binjson2`), C++23, no third-party
dependencies yet. Tests are built when `BINJSON2_BUILD_TESTS=ON` (default) and registered
with CTest.

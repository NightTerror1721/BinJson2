# C++ architecture

`CPP/` is the C++23 implementation of BinJson2. It is **behaviourally equivalent** to the
C# reference, not structurally identical ([ADR 0004](../decisions/0004-cpp-architecture.md)).
`spec/FORMAT.md` is the contract; the C# library is the reference for behaviour and edge
cases. The C++ design chooses its own modules, public API, ownership model and data
structures so it can be as fast and efficient as practical without losing a single feature.

The current tree has the library target, the numeric common types (`Byte = std::uint8_t`;
`PORT-000`), the public error model (`core/errors.hpp`), the internal primitives
(`src/internal/varint.hpp`, `utf8.hpp`, `hex.hpp`, `xxhash64.hpp`, `sha256.hpp`, `hmac.hpp`),
the canonical writer and streaming reader (`io/writer.hpp`, `io/reader.hpp`, `io/read_limits.hpp`
and `src/io/`), the container layer (`container/header.hpp`, `document.hpp`, `container.hpp`
and `src/container/`), the raw-Deflate backend (`src/internal/deflate.*`, vendored miniz 2.2.0,
ADR 0007), the registered-type core (`types/field_type.hpp`, `struct_layout.*`, `registry.*`),
the owning DOM (`dom/`, `src/dom/`, ADR 0008), text JSON (`json/`, `src/json/`, ADR 0009),
the typed-converter seam (`conversion/converter.hpp`, `types/registry.*`, ADR 0010), the typed
I/O and JSON converter forms (`io/{writer,reader}_types.hpp`, `dom/typed_dom.hpp`, ADR 0012),
the file layer (`files/`, `src/files/`, ADR 0011), diagnostics (`diagnostics/`, `src/diagnostics/`,
ADR 0014), a
`version.hpp`/`version.cpp` and the test-only
conformance harness (`tests/support/`, including the typed-notation case model). CTest reports
26/26 on GCC 15.2 and MSVC, in Debug
and Release. The value codec matches all 55 `values.json` cases, the container layer decodes
6/6, encodes the 4 canonical files byte-exactly and matches the 23 container-root invalid
cases, the registry covers the 2 struct-size invalid cases, the DOM round-trips all 55
values and the 4 container roots + 4 sections, text JSON round-trips 54/55 values (NaN is
lossy by section 13) and the same containers, the typed suites cover the full C# typed
surface including the typed-array conveniences, the file layer covers atomic writes, backups,
fallback and header-first loading, and the diagnostics layer covers canonical text, transcode,
annotated dump and stats, the legacy layer imports/exports BinJson v1, and the self-test runs the
embedded vectors. The next step is the performance corpus.

## Architecture principle

Parity is measured at the format boundary, not at the source-file boundary:

* same canonical bytes for the same options and value;
* same accept/reject decisions, error codes, limit categories and check order;
* same JSON mapping, integer/float widths and registered-type behaviour;
* every C# feature has a C++ equivalent, even if the API shape differs.

C++ may merge, split, rename or replace modules; use zero-copy views, arenas, flat maps,
streaming I/O or a different DOM representation; and choose its own class and function
names. It may not drop a feature, weaken validation or become more lenient.

The C# file map in [`../porting/csharp-to-cpp-map.md`](../porting/csharp-to-cpp-map.md) is a
coverage checklist, not a target file layout.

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
* Every public C# feature is available.
* As fast and memory-efficient as practical: fewer copies, fewer allocations, zero-copy
  read paths where the format allows them, and no accidental quadratic behaviour.
* Idiomatic C++23 API; semantic divergence is forbidden, structural divergence is expected.

## Non-goals

* A 1:1 copy of the C# folder tree, class names or public API.
* Linking to or loading the C# library at run time.
* Unity, engine types or game-specific registries.
* A new format. If the port needs a format clarification, it goes through `spec-vectors`,
  an ADR and new vectors.

## Planned module layout

This is a starting point, not a contract. A C++ module may combine several C# concerns or
split one concern across several files if the result is clearer or faster.

```text
CPP/
├── include/binjson2/          Public API
│   ├── version.hpp
│   ├── core/                  common types, tags, errors, limits, versions, timestamps
│   ├── io/                    decode/encode cursors, options
│   ├── dom/                   owning tree and non-owning views
│   ├── json/                  text JSON
│   ├── container/             header, document view, sections, integrity
│   ├── files/                 file I/O and fallback
│   ├── types/                 registry, layouts, converters
│   ├── diagnostics/           self-test, dump, canonical text
│   └── legacy/                v1 import/export
├── src/                       Implementation grouped by C++ concerns
│   ├── internal/              varint, UTF-8, hex, hashing, buffers/arenas
│   └── ...
└── tests/                     CTest executables and support code
```

A source file should not be added without its public header (if public) and a test. The
same change should update the parity matrix, not a C# file.

## Responsibility coverage

This table maps responsibilities, not files. The C++ side may use a different decomposition.

| C# concern | C++ responsibility | Notes |
|------------|--------------------|-------|
| `Core` | Tags, types, versions, timestamps, limits, errors | Shared vocabulary |
| `Internal` | Varints, UTF-8, hex, HMAC, xxHash64, buffers/arenas | Private implementation |
| `Reading` | Decode cursor, views, read context, key/string tables | Prefer zero-copy views |
| `Writing` | Encode buffer, writer, key/string tables, options | Reserve and reuse buffers |
| `Dom` | Owning DOM and optional non-owning views | Do not force a DOM allocation for streaming callers |
| `Json` | Streaming JSON parser/writer plus optional DOM bridge | Avoid intermediate DOM when possible |
| `Types` | Registry, layouts, blocks, extensions, converters | Flat lookup; sealed registry |
| `Container` | Header, container view, MAC, Deflate, sections | Stream checks; avoid full copies |
| `Files` | Atomic write, backups, fallback, `ReadAny` | Injectable I/O seam |
| `Diagnostics` | Self-test, dump, stats, canonical text | May be slower than hot paths |
| `Legacy` | v1 import/export | Keep out of the core hot path |
| `Conversion` | Converter seam | Type erasure only at the boundary |

The detailed checklist is in
[`../porting/csharp-to-cpp-map.md`](../porting/csharp-to-cpp-map.md).

## Performance design

Performance is a requirement, not a later polish phase. Measure first, then optimize, and
never trade correctness or format parity for speed.

### Read path

* Decode from `Bytes` (`std::span<const std::uint8_t>`) without copying when a value can be
  a view. Strings and binary payloads should expose `StringView`/`Bytes` views into the input
  when ownership is not required.
* Offer a streaming reader/cursor for callers that do not need a DOM, and an owning DOM for
  callers that do. Do not force the DOM allocation path on everyone.
* Validate lengths and counts before allocation; read limits remain part of the contract.
* Use explicit little-endian loads; `std::bit_cast` for float bits, never type punning.

### Write path

* Write into a caller-provided buffer or a reusable `ByteVector`; reserve exact or estimated
  sizes and avoid reallocations in hot paths.
* Use a compact key/string table: sorted vectors or open-addressing flat maps instead of
  node-based maps in hot paths.
* Keep unknown-count patching local; avoid rewriting the whole buffer.
* Canonical choices are fixed by the format; performance must not change the bytes.

### Data structures

* Prefer contiguous storage (`std::vector`, `std::span`, `std::string_view`) and flat lookup.
* Use arenas/`std::pmr` for DOM or registry lifetimes when it removes many small
  allocations; document the lifetime and ownership.
* Avoid `std::function`, `std::shared_ptr`, `std::map` and virtual dispatch in hot paths
  unless profiling shows they are not the bottleneck.
* Type erasure is acceptable at application extension points (converters, file system), not
  in the per-byte codec loop.

### I/O, hashing and compression

* Hash and MAC incrementally over the body instead of copying it.
* Stream Deflate decompression/compression where possible; the format only requires the
  decompressed document to match.
* Consider memory-mapped or buffered file reads for large files, but keep the fallback and
  atomic-write semantics.
* Keep diagnostics and dumps out of the hot path; they may allocate freely.

### Measurement

* A benchmark suite will measure encode/decode throughput, allocations, peak memory and file
  I/O for representative values, containers and registered types.
* Performance budgets and the benchmark corpus are tracked as `PERF-001` / `PERF-002`.
* A performance change must pass conformance before its numbers are accepted.

## Porting order

The order is about correctness dependencies, not file correspondence:

0. `PORT-000` (done): `Byte` is `std::uint8_t`.
1. Primitives: varint/zigzag, UTF-8, hex, xxHash64 and HMAC-SHA256 are done; the Deflate
   boundary remains.
2. Writer and reader core for the F1 value set (done).
3. Read limits and error codes (core done; `PORT-006` closes the explicit matrix).
4. DOM and text JSON.
5. Containers, header, checksum, MAC, sections and files.
6. Typed arrays and registered types.
7. Diagnostics, self-test/dump, legacy v1 and converters.
8. Differential, fuzz and benchmark harness on top of the vectors.

Do not start a higher layer before its primitives have vector-backed tests. Design each
module for C++ performance from the start; do not translate C# class-by-class and optimize
later.

## Design decisions still open

These need an ADR before the affected module is written. They are tracked in
[`../memory/questions.md`](../memory/questions.md).

### Error model (decided)

[ADR 0005](../decisions/0005-cpp-error-model.md): `std::expected<T, Error>` at the API
boundary, a sticky `std::optional<Error>` plus `bool` internally, and `BINJSON2_ASSERT` for
programmer misuse. The reader must still stop at the same check and report the same
code/limit/offset as C#.

### Public API shape (decided)

[ADR 0006](../decisions/0006-cpp-api-and-ownership.md): compiled library, `Bytes` in,
caller buffer or `ByteVector` out, move-only reader, a `ValueSink` seam between the codec and
the optional DOM, ordered flat key/string tables, and `Byte = std::uint8_t` (`PORT-000`,
landed).

### Memory and ownership

* Number payload: `Number(NumberKind, UInt64 bits)` for −2^63 … 2^64−1 (ADR 0006).
* Strings and binary: non-owning views while reading, owned storage in the DOM (ADR 0006).
* DOM nodes: a 32-byte tagged `Value` with shared mutable array/object payloads and immutable
  string/binary/guid/typed-array/struct/block/extension payloads (ADR 0008).
* String interning and key tables: ordered flat vectors plus a private slot index; never a
  hash map's iteration order (ADR 0006).

### Performance budget

Define the benchmark corpus and the metrics that count as success (throughput, latency,
allocations, peak memory, file I/O). Without a budget, "as fast as possible" cannot be
verified. Tracked as `PERF-001`/`PERF-002`.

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
reads can be tested without touching the real disk. The seam is not required to mirror the
C# interface.

## Testing

* Every vector group gets a C++ test that consumes `spec/vectors/*.json` directly; do not
  copy expected bytes into the test source.
* The test-only harness lives in `tests/support/`: a dependency-free test registry
  (`test_support.hpp`), a strict JSON reader for the vectors (`json.*`), the `spec/vectors`
  locator (`vectors.*`, `BINJSON2_VECTORS` then `BINJSON2_REPO_ROOT`), and the typed-notation
  case model (`typed_value.*`, `conformance_cases.*`). `binjson2.vectors` proves the three
  files load with 55/6/49 cases; `binjson2.typed` parses and round-trips them. The execution
  halves wait for the writer/reader.
* Add unit tests for primitives and malformed input, not just round trips.
* Run under sanitizers where the toolchain supports it (address/undefined).
* A test must fail when the implementation disagrees with a vector; do not normalize the
  output to make it pass.
* The C++ test harness locates `spec/vectors` from the source tree or an environment
  variable, never from an absolute path.
* Benchmarks are separate from conformance tests; a faster but non-conforming build is a
  failure.

## Build

The CMake target is `binjson2` (alias `binjson2::binjson2`), C++23, no third-party
dependencies yet. Tests are built when `BINJSON2_BUILD_TESTS=ON` (default) and registered
with CTest.

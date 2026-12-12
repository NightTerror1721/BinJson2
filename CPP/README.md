# BinJson 2 — C++23 port

This folder will contain the modern C++23 implementation of BinJson 2. It is a port of
the completed C# reference implementation, checked against the language-independent
specification and vectors in [`../spec/`](../spec/).

The current tree is a buildable slice of the port:

* `include/binjson2/` — public API: the common aliases in `core/types.hpp` (`Byte` is
  `std::uint8_t`, ADR 0006; `TimePoint` is `std::chrono::sys_time<std::chrono::milliseconds>`,
  the canonical timestamp instant, ADR 0010), the version header, the error model in
  `core/errors.hpp`
  (ADR 0005), the four-character kind in `core/fourcc.hpp`, the canonical writer in
  `io/writer.hpp` plus its immutable `io/writer_options.hpp`, the streaming reader in
  `io/reader.hpp`, and the read limits in `io/read_limits.hpp` (spec §11: `Save`, `Pack`,
  `Trusted`, `ReadLimits{}` = `Pack`). `io/element_type.hpp` holds the typed-array element
  type shared by both codecs. `io/writer_types.hpp` and `io/reader_types.hpp` define the typed
  registered-type overloads (`writeStruct<T>`, `readStruct<T>`, `readBlockInto<T>`, the
  `Writable`/`ConditionalWritable` concepts, converters), declared in the core headers and
  defined beside them so the headers stay acyclic (ADR 0012). The typed-array convenience
  overloads (`writeArray(span<T>)`, `writeTypedArray(const TypedArray&)`, `readInt32Array`,
  `readSingleArrayInto`, ...) are declared in the core `io/writer.hpp`/`io/reader.hpp` and
  defined in `src/io/` beside the raw typed-array encoder/validator (ADR 0013).
* `include/binjson2/container/` — the container layer (spec §9, `PORT-010`):
  `header.hpp` (the 32-byte header and its flags), `integrity_key.hpp` (the HMAC key and the
  read-only `Unverified` key), `encode_options.hpp` (kind, content version, compression and
  level), `document.hpp` (the decoded body, its sections and section readers, and the registry
  its readers and typed root access use) and `container.hpp` (`encodeRaw`, `encodeSections`,
  `verifyContainer`, `decodeContainer`).
* `include/binjson2/types/` — the registered-type layer (spec §7, `PORT-012`/`PORT-012b`):
  `field_type.hpp` (the 11 fixed-size field types and their names/sizes), `struct_layout.hpp`
  (the ordered, packed layout, its validation and the type-erased field get/set of tools) and
  `registry.hpp` (`RegisteredType`, `RegisteredKind`, the sealed `TypeRegistry`, the raw
  record-size predicate, and the type-keyed `registerStruct<T>`/`registerExtension<T>` plus
  `findStruct<T>`/`getStruct<T>`/`tryGetStruct<T>`; a per-`T` token is the type key, ADR 0010).
* `include/binjson2/conversion/` — `converter.hpp`, the typed converter seam (the C#
  `BJConverter<T>`): `write`/`read` for exactly one value, the default `toValue`/`fromValue`
  DOM mapping, a non-owning converter stored in the registry (ADR 0010). The typed
  `Writer`/`Reader` overloads are in `io/writer_types.hpp`/`io/reader_types.hpp` (ADR 0012).
* `include/binjson2/legacy/` — the legacy BinJson v1 format (spec §14, `PORT-014`, ADR 0015):
  `v1.hpp` (`isLegacy`, the DOM `import` with every BinJson 2 limit and the duplicate-key
  count, and the transition `exportValue`). Errors are `Result` values with the reference's
  code, limit, offset and message; the export's depth rule is a documented precondition.
  `container::detectFormat` and `files::readAny` use this module, so a caller opens a v1 or a
  v2 file through the same entry point.
* `include/binjson2/files/` — the file layer (spec §9 and §14, `PORT-011`, ADR 0011):
  `file_error.hpp` (`FileError` with its `Kind`, `FileResult<T>`, `FileStatus`),
  `file_system.hpp` (the injectable `FileSystem` seam, `PhysicalFileSystem` and the
  process-wide `physicalFileSystem()`), `file_types.hpp` (`BackupPolicy` with its `Default`
  and `Fast` presets, `FileSource`, `FileAttempt`, `FileDocument` and `FileReadResult`, the
  `.tmp`/`.bak1`/`.bak2` companions) and `file.hpp` (`detect`, `read`, `readWithFallback`,
  `writeAtomic`, `readAny`). Data failures stay `Error` values and I/O failures are
  `FileError` values, so a read returns `std::expected<T, std::variant<Error, FileError>>`.
  There is no asynchronous variant: run the synchronous calls on a thread pool.
* `include/binjson2/dom/` — the owning DOM (spec §3–8, 10–11, `PORT-008`, ADR 0008):
  `value.hpp` (the tagged, value-semantics `Value`, its factories and typed accessors, the
  `.NET` timestamp range constants, the canonical `TimePoint`
  (`std::chrono::sys_time<std::chrono::milliseconds>`) and the `system_clock` convenience of
  `Q-012`),
  `array.hpp`/`object.hpp` (ordered mutable containers that a `Value` shares, with `freeze`),
  `typed_array.hpp`, `struct_value.hpp`/`block.hpp`/`extension.hpp` (typed `fromTyped<T>`,
  `as<T>`/`as<T>(registry)`, `get<T>`/`toArray<T>`/`copyTo<T>` and the converter-backed
  `payloadAsValue`), `typed_dom.hpp` (`Value::fromStruct/fromBlock/fromExtension<T>`,
  `Value::asStruct<T>`/`tryGetStruct<T>`, `Object::getStruct<T>`/`tryGetStruct<T>`) and
  `struct_conversion.hpp` (the shared value → record `fillRecord`), plus `guid.hpp` (the
  immutable payloads), `dom_reader.hpp` (`readValue`,
  `decodeValue`) and `dom_writer.hpp` (`writeValue`, `encodeValue`). `Document::readRoot`/
  `readSection` compose them with the existing container readers.
* `include/binjson2/json/` — text JSON (spec §13, `PORT-009`, ADR 0009): `json_options.hpp`
  (`JsonOptions` and `NonFinite`: indent, tagged extended types, non-finite handling, comments
  and trailing commas, a non-owning sealed registry) and `json.hpp` (`serializeJson`,
  `parseJson`, `tryParseJson`). Input is UTF-8; output is an owning UTF-8 `String`; errors are
  `Result<Value>` with 1-based line/column and a UTF-16 code-unit offset like the C# parser.
* `include/binjson2/diagnostics/` — read-only diagnostics (`PORT-013a`/`PORT-013b`, ADR 0014 and
  ADR 0016):
  `canonical.hpp` (`canonicalDump`: the canonical text of one value in the typed notation of
  `tools/gen_selftest.py`, and `transcode`: a value-by-value copy from a `Reader` to a `Writer`
  with known or unknown counts); `dump.hpp` (`annotate`: the commented hex dump with the
  JSON path and an ERROR line instead of a failure; `measure`: `Stats`, the byte/value
  breakdown with the C# `BJStats` summary); and `self_test.hpp` (`SelfTestReport` and
  `runSelfTest`: the embedded vectors through this build, the C# `BJSelfTest`), whose data is the
  generated `self_test_vectors.hpp` (55 values, 27 invalid values, 6 containers, 23 invalid
  containers and the four-type vector registry, from `tools/gen_selftest_cpp.py`). They add no
  byte, validation rule, limit or error code: a data error is the reader's own.
* `include/binjson2/detail/` — implementation details a public class holds by value.
  `key_set_stack.hpp` is the per-open-object duplicate-key guard used by the writer and the
  reader; `compression_level.hpp` is the Deflate level `EncodeOptions` embeds. They are not
  part of the documented API.
* `src/internal/` — the shared, header-only primitives the codec inlines:
  * `varint.hpp` — LEB128 varint and zigzag (`spec/FORMAT.md` §2);
  * `utf8.hpp` — strict UTF-8 validation matching the C# `BJUtf8.IsValid` (§10);
  * `text_hash.hpp` — FNV-1a for the reader/writer key and string tables (lookup only);
  * `hex.hpp` — lower-case hex decode/encode for diagnostics and the self-test;
  * `xxhash64.hpp` — incremental XXH64 for the container header and body (§9.1);
  * `sha256.hpp` — incremental SHA-256 (FIPS 180-4), the hash under the container MAC;
  * `hmac.hpp` — HMAC-SHA256 of header ‖ stored body (§9.2) and the constant-time compare;
  * `deflate.hpp` / `deflate.cpp` — raw Deflate (RFC 1951) for the container body, the
    `CompressionLevel` mapping and a decode bounded by the declared decoded length (§9.1,
    §9.4 step 7). It wraps the vendored miniz and is not public API (ADR 0007).
* `third_party/miniz/` — vendored miniz 2.2.0, the only third-party dependency: one `miniz.c`
  and one `miniz.h` (release amalgamation, MIT) built as the private static target
  `binjson2_miniz` with the archive/stdio/zlib-name APIs compiled out. No public header
  includes it; see [`third_party/miniz/README.md`](third_party/miniz/README.md) and
  [ADR 0007](../docs/decisions/0007-deflate-backend.md).
* `src/io/writer.cpp` — the writer core: scalars, arrays, objects, the per-root key and
  string tables, typed arrays (including the typed-array convenience packing of ADR 0013), and
  raw struct/block/extension values (§3–§8, §12.1); a known
  struct's record size is checked against the registry layout (§7.2).
* `src/io/reader.cpp` — the reader core: tag dispatch, the ordered value checks, scalar and
  zero-copy string/binary/guid/timestamp views, containers, the per-root key and string
  tables, typed-array validation and the typed-array convenience readers (ADR 0013), raw
  struct/block/extension views and the registry's
  `StructSizeMismatch` check (§3–§8, §10, §11), plus the private format checks of the typed
  overloads (tolerant struct record, block plan/copy, extension plan, number reads) declared
  in `io/reader.hpp` and used by `io/reader_types.hpp` (ADR 0012).
* `src/types/` — the layout factory/validation and the type-erased field codec
  (`struct_layout.cpp`), and the registry (`registry.cpp`, §7).
* `src/dom/` — the DOM: the factories/accessors (`value.cpp`), the containers
  (`array.cpp`, `object.cpp`), the payloads (`typed_array.cpp`, `struct_value.cpp`,
  `block.cpp`, `extension.cpp`, `guid.cpp`), the shared depth-limited tree operations
  (`tree_ops.*`), the shared record-to-object conversion and value → record `fillRecord`
  (`struct_fields.hpp`, `struct_value.cpp`) and the reader/writer bridge (`dom_reader.cpp`,
  `dom_writer.cpp`).
* `src/json/` — text JSON: the option validation (`json_options.cpp`), the private text
  helpers (`json_text.hpp`, `json_text.cpp`: UTF-8/UTF-16, .NET-compatible float spelling,
  guid/time text, base64), the writer (`json_writer.cpp`) and the parser (`json_parser.cpp`).
* `src/diagnostics/` — the diagnostics text layer: `canonical.cpp` (the canonical value text,
  typed-array element rendering and the reader-to-writer transcode), `dump.cpp` (the
  annotated line, the value summary with the 60-unit cut, the path stack and the statistics
  walk) and `self_test.cpp` (the checks, the packed self-test structs, the converter and the
  non-finite pre-scan), plus the generated `self_test_vectors.cpp` (the embedded vector arrays
  and registry; do not edit it). The shared key/path spelling is `src/internal/json_path.hpp`;
  the tag/token classification is `src/internal/tags.hpp`.
* `src/legacy/` — the v1 importer and exporter (`v1.cpp`): the sticky-error reader with the
  reference's check order, limits and messages, and the transition writer with the lossy
  mapping, the shared guid `D` text and the tree-depth precondition. `guid_text.{hpp,cpp}` in
  `src/internal/` is the one .NET `D` formatter shared with text JSON.
* `src/io/read_limits.cpp` — the three `ReadLimits` presets.
* `src/container/` — the container codec: `header.cpp` (parse/write and the exact header
  errors), `document.cpp` (the section index and the section-value validation through
  `Reader::skipValue`) and `container.cpp` (encode with Deflate/HMAC/sections, the section 9.4
  verification order with the reference offsets, `detectFormat` and the shared
  `detail::checkFileHeader` declared in the private `header_check.hpp`).
* `src/files/` — the file layer: `file.cpp` (header-first load, atomic write with backup
  rotation, verification and the two-move fallback, the four-copy fallback read and
  `readAny`), `file_types.cpp` (the policy presets, companion paths and result members),
  `file_error.cpp`, `physical_file_system.cpp` (the platform replace and flush, the
  `std::filesystem` operations, the regular-file `exists` and the error-code mapping) and the
  private `path_text.{hpp,cpp}` (UTF-8 path text for messages that cannot throw, since
  `path::string()` and `path::u8string()` do on MSVC).
* `tests/support/` — the test-only harness: a dependency-free registry
  (`test_support.hpp`), a strict JSON reader for the vector files (`json.*`), the
  `spec/vectors` locator (`vectors.*`), the typed-notation value model (`typed_value.*`),
  the typed conformance cases (`conformance_cases.*`), the typed-model writer and reader
  bridges (`writer_typed.*`, `reader_typed.*`), the seeded `RandomDom` generator shared by
  the text-JSON and legacy suites (`random_dom.*`), and the in-memory `FileSystem`
  (`memory_file_system.*`) with its numbered steps and injected cuts.
* `tests/` — twenty-six CTest targets: `binjson2.version`, `binjson2.types`,
  `binjson2.errors`, `binjson2.json`, `binjson2.vectors`, `binjson2.varint`,
  `binjson2.utf8`, `binjson2.hex`, `binjson2.xxhash64`, `binjson2.sha256`, `binjson2.hmac`,
  `binjson2.deflate` (raw-Deflate round trips, known-answer streams, malformed input and the
  decode-only `deflate`/`all_flags` container vectors), `binjson2.typed`, `binjson2.writer`
  (the 55 `values.json` encoder cases), `binjson2.reader` (the 55 `values.json` decode and
  skip cases plus all 27 value-root `invalid.json` cases, with the vector registry),
  `binjson2.container` (the six `containers.json` documents, the four canonical encodes, the
  two compressed encodes, all 23 container-root `invalid.json` cases with their offsets, and
  the registry-aware value checks), `binjson2.registry` (field types, layout validation and
  field values, registry rules, the known-size writer/reader checks), `binjson2.dom`
  (factories, bits, deep equality/hash/clone/freeze, typed arrays, registered values, all 55
  `values.json` round trips with and without the registry, all 27 value-root invalid cases,
  and the `containers.json` roots/sections through `Document::readRoot`/`readSection`),
  `binjson2.text_json` (every C# `JsonTests` case, the section 13 edges, float/guid/time/base64
  text, typed arrays, registered types, 300 random trees, and all 55 values plus the container
  roots/sections through JSON; `binjson2.json` remains the test-support reader),
  `binjson2.typed_converters` (the converter seam, type-keyed registration, `Vec3` struct,
  block and converter-backed extension DOM access, `UnknownType`/`CustomTypeMismatch`/
  `StructSizeMismatch`, nested/empty/large payloads and the `std::chrono` timestamp adapter)
  and `binjson2.typed_io` (the typed `Writer`/`Reader` overloads, tolerant object/array struct
  reads, the JSON `$name`/`$bin`/`$ext` converter forms, `readBlockInto`'s position
  guarantee, the extension-depth boundary, the `struct_pt3` vector regression,
  converters/`Writable` and the typed DOM conveniences; ADR 0012) and `binjson2.files` (the
  C# `FileTests` equivalents: backup rotation, the policies, the two-move fallback,
  verification, the attempt list, key and kind through the fallback, the full interruption
  matrix, the `generations = 0` cut-after-remove case, `readAny`, header-first rejection,
  `detect`, damaged-`.bak1`/`.bak2`/`.tmp` recovery, non-ASCII path rendering, the
  directory-as-missing-copy rule and the real-disk smoke test; ADR 0011), and
  `binjson2.typed_arrays` (the writer's seven `writeArray` element types against the shared
  `tarr_*` vectors, `writeTypedArray` from the DOM, empty/large arrays, the reader family for
  typed and normal arrays, the single/double conversions, the int32 range and wrong-type
  errors, and the `Into` position/`None` guarantee; ADR 0013), and `binjson2.diagnostics` (the
  canonical text of all 55 values with and without the vector registry against the typed-
  notation oracle, the container bodies/sections, the 27 value-root invalid cases with the
  same code/limit/offset, transcode byte identity with known and unknown counts, interned and
  typed/registered copies, the exact annotated dump and its cut and ERROR lines, and the exact
  `Stats` summary — including the share-rounding midpoints — plus the per-category invariant;
  ADR 0014), and `binjson2.self_test` (the embedded vectors of
  `self_test_vectors.hpp` through this build: the 55 values' canonical text, DOM write, JSON
  round trip and transcode, the 27 invalid values, the packed `pt3`/`rec`/`allf` structs, blocks,
  typed arrays and the converter extension, the six containers and a Deflate/HMAC round trip, the
  23 invalid containers, a game registry, the report failure path and the four freshness checks
  against `spec/vectors`; PORT-013b, ADR 0016), and `binjson2.legacy` (the C#
  `LegacyV1Tests` equivalents: every type byte, the
  duplicate-key last-value rule, non-positive lengths, the error table with codes, limits,
  offsets and messages, truncation, fuzzed input that only reports format errors, export →
  import through the lossy mapping, the Int32-when-it-fits integer rule, guid/timestamp/
  typed-array/struct/block/extension export forms, the depth constants, `readAny` on v1 and v2
  files, detection and the sectioned precondition; ADR 0015).
* `bench/` — the benchmark harness and its corpus reader (`bench.cpp`, `corpus.*`,
  `mini_json.*`), built only with `-DBINJSON2_BUILD_BENCH=ON`: the metrics of ADR 0017 over
  `spec/benchmarks/corpus.json` as CSV, with the vector registry derived from the corpus
  metadata. Not part of CTest and not public API; see [Benchmarks](#benchmarks).

The format implementation is added module by module. C++ is behaviourally equivalent to the
C# reference, not structurally identical: it chooses its own modules, data structures and
API to be as fast and memory-efficient as practical, without losing a feature or changing the
format. See:

* [`../spec/FORMAT.md`](../spec/FORMAT.md) — normative format.
* [`../docs/architecture/cpp.md`](../docs/architecture/cpp.md) — planned module layout.
* [`../docs/architecture/cpp-style.md`](../docs/architecture/cpp-style.md) — naming, class
  design, SOLID, Clean Code and the common types header.
* [`../docs/decisions/0007-deflate-backend.md`](../docs/decisions/0007-deflate-backend.md) —
  the Deflate backend and the miniz dependency policy.
* [`../docs/decisions/0008-dom-storage.md`](../docs/decisions/0008-dom-storage.md) — the DOM
  storage and ownership model.
* [`../docs/decisions/0009-text-json-api.md`](../docs/decisions/0009-text-json-api.md) — the
  text-JSON API and encoding decisions.
* [`../docs/decisions/0010-typed-conversion.md`](../docs/decisions/0010-typed-conversion.md) —
  the typed converter seam, type-keyed registration and the chrono adapter.
* [`../docs/decisions/0011-file-system-seam.md`](../docs/decisions/0011-file-system-seam.md) —
  the file-system seam, atomic writes, backups and fallback reads (accepted; the
  implementation review and the path-text rules are in it).
* [`../docs/decisions/0012-typed-io.md`](../docs/decisions/0012-typed-io.md) — the typed
  `Writer`/`Reader` overloads, tolerant struct reads and the JSON converter payload forms.
* [`../docs/decisions/0013-typed-array-conveniences.md`](../docs/decisions/0013-typed-array-conveniences.md) —
  the typed-array convenience overloads for `Writer` and `Reader`.
* [`../docs/decisions/0015-legacy-v1.md`](../docs/decisions/0015-legacy-v1.md) — the legacy v1
  import/export, its limits and error table and the `readAny` branch.
* [`../docs/decisions/0016-self-test.md`](../docs/decisions/0016-self-test.md) — the embedded
  self-test, its report, the generated vector source and the non-finite JSON skip.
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

## Benchmarks

The C++ half of [ADR 0017](../docs/decisions/0017-benchmarks.md) (`PERF-001`) is the
`bench/` folder: a Release tool, off by default, and never a CTest target. It reads the
shared fixture `spec/benchmarks/corpus.json` so the C# and C++ harnesses measure the same
bytes.

```powershell
cmake -S CPP -B CPP/build/bench -G Ninja -DCMAKE_CXX_COMPILER=g++ `
    -DCMAKE_BUILD_TYPE=Release -DBINJSON2_BUILD_BENCH=ON
cmake --build CPP/build/bench
./CPP/build/bench/binjson2_bench.exe
```

Options:

```text
--corpus <path>    corpus file (default: <repo>/spec/benchmarks/corpus.json, fixed at
                   configure time from BINJSON2_REPO_ROOT)
--iterations N     measured iterations (default 7)
--warmup N         warm-up iterations (default 3)
--filter <substr>  only rows whose metric or document contains substr
--help, -h         usage
```

The harness writes a CSV to stdout with exactly
`metric,document,median_ms,min_ms,max_ms,mb_per_s` and six decimals, sorted by metric then
document. A short machine header (compiler, build type, corpus path and FNV-1a 64 hash) goes
to stderr as `#` lines, so stdout is only the CSV. A missing or invalid document is reported
on stderr with a non-zero exit status; the corpus is never asserted.

Metrics and documents:

* `stream_decode` (`Reader` + `skipValue` + `finish`), `dom_decode` (`decodeValue`), `encode`
  (canonical `encodeValue`), `encode_interned` (the same tree with string interning on),
  `json_serialize` and `json_parse` for the five bare documents `values`, `numbers`,
  `strings`, `save_small` and `save_large`.
* `container_decode` for `container_plain`, `container_deflate` and
  `container_hmac_sections` (the document's own HMAC key, `00..1F`).
* `container_encode_plain` / `container_encode_deflate` of the `save_large` body (kind
  `BENC`, content version 1, no key) and `container_encode_sections` of the `save_small` and
  `numbers` sections.
* `file_write` (atomic write with `BackupPolicy::Fast` to a unique temporary path) and
  `file_read` for the `container_deflate` bytes.

The registry is built from the corpus `registry`/`extensions` metadata and checked against
the README layout of types 1 (`pt3`, 12 bytes), 2 (`rec`, 12), 3 (`allf`, 43) and extension
40 (`blob`). Byte counts in the MB/s column are the input for decode/parse/read, the output
for encode/serialize/write and the JSON text for the JSON metrics. The `values` document
contains NaN, which JSON cannot represent; the harness uses the documented
`NonFinite::AsString` spelling so the text is defined and reproducible.

# Backlog

Status: `todo`, `in progress`, `blocked`, `done`. Owner is the agent ID from
`.opencode/agents/`. Every item needs an acceptance check that can be verified by a
command, a vector or a reviewed file.

## Foundation

| ID | Task | Owner | Status | Depends | Acceptance |
|----|------|-------|--------|---------|------------|
| FOUND-001 | Reorganize the repository | coordinator | done | - | `spec/`, `tools/`, `CSharp/` solution, `CPP/`, `docs/` exist; no `BinJson2~` |
| FOUND-002 | Verify the C# suite after the move | qa-parity | done | FOUND-001 | `dotnet test CSharp/BinJson2.sln`: 533 passed, 2 skipped |
| FOUND-003 | Verify the C++ skeleton | qa-parity | done | FOUND-001 | `ctest`: 1/1 passed |
| FOUND-004 | Add coordinator/subagent structure, docs and memory | docs-memory | done | FOUND-001 | `AGENTS.md`, `.opencode/agents/`, `docs/` present and linked |
| FOUND-005 | Keep `artifacts/` out of Unity package folders | csharp-keeper | done | FOUND-001 | No `bin/`/`obj/` under `CSharp/BinJson2*` after build |
| FOUND-006 | C++ naming, SOLID/Clean Code and common types | cpp-porter | done | FOUND-003 | `docs/architecture/cpp-style.md`; `types.hpp`; `ctest` 2/2 |

## Decisions

| ID | Task | Owner | Status | Depends | Acceptance |
|----|------|-------|--------|---------|------------|
| DOC-001 | ADR: C++ error model | cpp-porter + coordinator | done | - | [ADR 0005](../decisions/0005-cpp-error-model.md) accepted; `errors.hpp` + `binjson2.errors` |
| DOC-002 | ADR: C++ public API shape and ownership | cpp-porter | done | DOC-001 | [ADR 0006](../decisions/0006-cpp-api-and-ownership.md) accepted; reader/writer examples compile |
| DOC-003 | ADR: Deflate backend/dependency | cpp-porter | done | DOC-002 | [ADR 0007](../decisions/0007-deflate-backend.md) accepted; vendored miniz 2.2.0; `binjson2.deflate` |
| DOC-004 | ADR: C++ file-system seam | cpp-porter | done | DOC-002 | ADR 0011 accepted; memory file system in tests (`PORT-011`) |
| DOC-005 | ADR: CI compiler matrix and sanitizers | qa-parity | todo | - | ADR accepted; CI commands listed |

## C++ port

| ID | Task | Owner | Status | Depends | Acceptance |
|----|------|-------|--------|---------|------------|
| QA-001 | C++ test-only JSON reader and harness | cpp-porter | done | FOUND-003 | `binjson2.json` + `binjson2.vectors` load 55/6/49 from `spec/vectors`; no third-party dependency |
| QA-002a | Conformance case model + typed-notation parser | cpp-porter | done | QA-001 | `binjson2.typed`: 55/6/49 cases load, format round-trips; no codec call |
| QA-002b | Value conformance execution | cpp-porter + qa-parity | done | QA-002a, PORT-004, PORT-005 | Writer 55/55, reader 55/55 and 25/25 covered invalid value-root cases |
| QA-002c | Container/invalid conformance execution | cpp-porter + qa-parity | done | QA-002a, PORT-010 | 6/6 container decodes, 4/4 canonical encodes, 23/23 container-root invalid (code/limit/offset); compressed bytes compared as documents |
| PORT-000 | `Byte` alias migration (`std::byte` -> `UInt8`) | cpp-porter | done | DOC-002 | `types.hpp` uses `UInt8`; no `std::byte`/`std::to_integer` under `CPP/`; CTest 6/6 |
| PORT-001 | Varint and zigzag | cpp-porter | done | PORT-000 | `binjson2.varint`: spec §2 table, boundary round trips, non-minimal forms, truncation, overflow, zigzag; Debug+Release |
| PORT-002 | UTF-8, hex, xxHash64 | cpp-porter | done | PORT-001 | `binjson2.utf8/hex/xxhash64`; 4.6M UTF-8 and 147k xxHash64 differential cases, 0 mismatches |
| PORT-003 | HMAC-SHA256 boundary | cpp-porter | done | PORT-001 | RFC 4231 cases 1-7; `binjson2.sha256/hmac`; `hmac` and `all_flags` container MACs verified over header 0..31 + stored body |
| PORT-004 | Writer core (F1 values) | cpp-porter | done | PORT-001, PORT-002, DOC-002 | `binjson2.writer`: 55/55 `values.json` encode hex matches; key/string tables, typed arrays and raw struct/block/ext |
| PORT-005 | Reader core (F1 values + limits) | cpp-porter | done | PORT-001, PORT-002, DOC-001 | `binjson2.reader`: 55/55 decode, 25/25 covered value-root invalid; 151k differential cases with C# code/limit/offset parity |
| PORT-006 | Read limits and error codes | cpp-porter | done | PORT-005 | All 25 value-root and 22 container-root invalid cases covered; 341 limit-override differential cases, 0 differences |
| PORT-007 | Key table and string interning | cpp-porter | todo | PORT-004, PORT-005 | Key/string vectors and round trips |
| PORT-008 | DOM | cpp-porter | done | PORT-005 | ADR 0008; `binjson2.dom`; 55/55 round-trip, aliasing/freeze/equality differential |
| PORT-009 | Text JSON | cpp-porter | done | PORT-008 | ADR 0009; `binjson2.text_json`; §13 mapping, 54/55 lossless, 4+4 containers |
| PORT-010 | Containers | cpp-porter | done | PORT-004, PORT-005, DOC-003 | `binjson2.container`: 6/6 decode, 4/4 canonical encode, 23/23 invalid; `IntegrityKey` 32 bytes, MAC `fixedTimeEquals` |
| PORT-011 | Files and fallback | cpp-porter | done | PORT-010, DOC-004 | ADR 0011; `binjson2.files` 28 tests; atomic writes/backups/fallback/header-first; v1 `readAny` via `PORT-014` |
| PORT-012 | Typed arrays and registered types (core) | cpp-porter | done | PORT-007, PORT-008 | Field types, layouts, sealed registry, size checks; reader 27/27; `binjson2.registry` |
| PORT-012b | Typed converters and DOM wrappers | cpp-porter | done | PORT-012, PORT-008, PORT-009 | ADR 0010; converter seam, type-keyed registry, typed struct/block/extension access, chrono; `binjson2.typed_converters` 17 tests |
| PORT-012c | Typed Writer/Reader and JSON converter forms | cpp-porter | done | PORT-012b | ADR 0012; typed `writeStruct`/`readStruct`/`readBlock`/`readExtension`/`read(converter)`, JSON `{"$name":…}` converter payloads, tolerant `asStruct<T>`; `binjson2.typed_io` |
| PORT-012d | Typed-array convenience overloads | cpp-porter | done | PORT-012 | ADR 0013; 7 `writeArray` overloads, `writeTypedArray`, typed/normal `read*Array`/`Into`; `binjson2.typed_arrays` |
| PORT-013a | Dump, stats and canonical text | cpp-porter | done | PORT-010 | ADR 0014; `binjson2.diagnostics` 17 tests; canonical/transcode/annotate/measure; 495-input differential |
| PORT-013b | Self-test with embedded vectors | cpp-porter + spec-vectors | done | PORT-013a | ADR 0016; `tools/gen_selftest_cpp.py`, generated 55/27/6/23; `binjson2.self_test` 394/394 checks |
| PORT-014 | Legacy v1 | cpp-porter | done | PORT-008, PORT-009 | ADR 0015; `binjson2.legacy` 21 tests; import/export, `readAny` v1; 4,759-document differential |

## Specification and reference

| ID | Task | Owner | Status | Depends | Acceptance |
|----|------|-------|--------|---------|------------|
| SPEC-001 | C# Deflate must reject a stream without a final block; add the missing vector | csharp-keeper + spec-vectors | done | - | `deflate_no_final_block` in `invalid.json`; C# `Decode` returns `DecompressionFailed` at 32; C# 556/2, C++ 16/16, 23/23 container invalid |
| SPEC-002 | §8 said "truncate" for sub-millisecond timestamps; the reference floors towards the past | spec-vectors | done | - | Wording only: §8 now states floor (`epoch - 1 tick = -1 ms`); vectors byte-identical; C#/C++ unit tests already covered it |
| BUG-001 | `BJDump.Measure` threw `IndexOutOfRangeException` on a truncated object instead of `Truncated` | csharp-keeper | done | - | Key-bit guard + `DumpTests`; C# 557/2; C++ `measure` already hardened |

## Verification, parity and performance

| ID | Task | Owner | Status | Depends | Acceptance |
|----|------|-------|--------|---------|------------|
| PERF-001 | Benchmark corpus and performance budget | coordinator + qa-parity | done | - | ADR 0017; shared 8-document corpus; C++/C# harnesses; baseline `docs/project/benchmarks.md` |
| PERF-002 | Close the string DOM/JSON gaps | cpp-porter + qa-parity | done | PERF-001 | `json_parse/strings` parity; `dom_decode/strings` 1.19x after measuring construction only; teardown documented |
| PERF-003 | Crypto/Deflate performance | cpp-porter + qa-parity | done | PERF-001 | HMAC/sections passes the stabilized gate (1.066x); Deflate is the documented miniz-vs-zlib backend difference (informational); no code change |
| CI-001 | First CI run and fix findings | qa-parity | done | Q-007 | Run `48977505456` green: GCC 14, Clang 20, MSVC 2022, ASan+UBSan, C#, generators, hygiene |
| QA-003 | Differential harness C# <-> C++ | qa-parity | todo | PORT-004, PORT-005 | Fixed-seed random DOMs produce identical bytes |
| QA-004 | Fuzz/malformed input C++ | qa-parity | todo | PORT-005, PORT-006 | No crash, no unverified allocation |
| QA-005 | Review Unity package path | qa-parity | todo | FOUND-005 | asmdefs, no tracked `.meta`, no generated sources |
| DOC-006 | Update parity matrix per module | docs-memory | todo | PORT-001 | Matrix status matches tests and handoffs |

## Backlog rules

* Do not start a task whose dependency is `blocked`; split it or resolve the dependency.
* Mark a task `done` only after the acceptance check is verified, not when the code is
  written.
* When a task reveals a format ambiguity, add a `SPEC-` item and a question instead of
  silently choosing.

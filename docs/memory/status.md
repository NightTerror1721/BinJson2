# Status

Last updated: 2026-12-11

## Phase

The C++ port now has the complete value codec (writer + reader + limits), the Deflate backend
and the container layer (header, hash, HMAC, Deflate, sections). All 55 value vectors, the 6
container vectors and the 25 value-root invalid cases pass; the 23 container-root invalid cases
match. The next phase is the typed registry layer, DOM/text JSON and file I/O.

## Verified state

| Area | State | Evidence |
|------|-------|----------|
| Repository layout | Done | `spec/`, `tools/`, `CSharp/` solution, `CPP/`, `docs/` |
| C# library | Green | `dotnet test CSharp/BinJson2.sln`: **556 passed, 2 skipped, 0 failed** |
| C# Unity assembly | Preserved | `BinJson2.asmdef` unchanged; no Unity `.meta` files are tracked |
| Shared vectors | Regenerated | `python tools/bj2ref.py`: 55 values, 6 containers, 50 invalid |
| Embedded C# vectors | Regenerated | `python tools/gen_selftest.py`: 55 values, 27 invalid, 6 containers, 23 invalid containers |
| C++ error model | Done | ADR 0005; `include/binjson2/core/errors.hpp`; `binjson2.errors` |
| C++ API and ownership | Done | ADR 0006; numeric `Byte` landed as `PORT-000` |
| C++ conformance harness | Green | Writer 55/55; reader 55/55 + 25/25; container 6/6 decode, 4/4 canonical encode, 23/23 invalid |
| C++ primitives | Done | varint, UTF-8, hex, xxHash64, SHA-256/HMAC-SHA256, raw Deflate (miniz, ADR 0007) |
| C++ writer / reader / limits | Done | `io/writer.hpp`, `io/reader.hpp`, `io/read_limits.hpp`; values 55/55 both ways |
| C++ container layer | Done | `container/header.hpp`, `document.hpp`, `container.hpp`; `binjson2.container` |
| C++ port | Value + container codec complete | No DOM/text JSON/registry/files yet; CTest 16/16 Debug+Release on GCC 15.2 and MSVC |
| C++ architecture principle | Done | `docs/decisions/0004-cpp-architecture.md`: behavioural parity, independent design, performance-first |
| C++ coding standard | Done | `docs/architecture/cpp-style.md`; common types in `CPP/include/binjson2/core/types.hpp` |
| Build artifacts | Redirected | `CSharp/Directory.Build.props` -> repository `artifacts/` |

The two skipped C# tests are the decode-only `deflate` and `all_flags` container vectors.
Their compressed bytes depend on the compressor; the decompressed document is still
covered.

## What changed in this session

* Accepted ADR 0005 (error model), ADR 0006 (API/ownership) and ADR 0007 (Deflate backend).
* Added the error model, the test-only harness, the typed-notation case model and the value
  execution tests.
* `PORT-000`..`PORT-002`: numeric `Byte`, varint/zigzag, strict UTF-8, hex, xxHash64.
* `PORT-003`: SHA-256/HMAC-SHA256 and the container MAC contract.
* `PORT-004`/`PORT-005`: canonical writer and streaming reader; 55/55 values both ways,
  25/25 covered value-root invalid cases; 151k malformed differential cases with 0
  code/limit/offset differences.
* `DOC-003`: vendored miniz 2.2.0 and the bounded raw-Deflate backend.
* `PORT-010`: container header, lengths, xxHash64, HMAC, Deflate, sections, `Document`,
  `verifyContainer`/`decodeContainer`, `Reader::skipValue` and absolute base offsets.
  6/6 container decodes, 4/4 canonical encodes, 23/23 container-root invalid cases (code,
  limit, offset), including the missing-final-block regression `SPEC-001`.
* `SPEC-001`: added `deflate_no_final_block`, fixed the C# Deflate decoder with a managed
  `BFINAL=1` scanner, and kept the C++ strict behavior; C# **556 passed, 2 skipped** and the
  C++ container suite is 23/23.
* CTest baseline is 16/16 in Debug and Release, warning-clean on GCC 15.2 and MSVC (miniz
  is third-party with its own flags, ADR 0007).
* Review caught and fixed: a Release-only unused variable; a vacuous UTF-8 vector test; a
  nested duplicate-key hole; and out-of-bounds reads on short `IntegrityKey`/`FourCC` inputs
  in release builds.

## Current focus

1. `PORT-012`: typed registry wrappers, closing the 2 registry invalid vectors.
2. `PORT-008`/`PORT-009`: DOM and text JSON.
3. `PORT-011`: files and fallback reads (`Q-005`).
4. `PORT-013`/`PORT-014`: dump, self-test and legacy v1.

## Next actions

| Order | Task | Owner | Why now |
|-------|------|-------|---------|
| 1 | `PORT-012` typed registry wrappers | `cpp-porter` | Closes the 2 pending registry invalid cases |
| 2 | `PORT-008` DOM | `cpp-porter` | Public tree layer; needed by text JSON |
| 3 | `PORT-009` text JSON | `cpp-porter` | Spec section 13 mapping |
| 4 | `PORT-011` files and fallback | `cpp-porter` | `BJFile` parity; needs `DOC-004` |
| 5 | `PORT-013` dump/self-test and `PORT-014` legacy v1 | `cpp-porter` | Diagnostics and migration |
| 6 | `PERF-001` benchmark corpus and budget | coordinator + `qa-parity` | Makes the performance goal measurable |

## Blockers / decisions needed

* DOM node storage representation (tagged value + arena vs `std::variant`); ownership rules
  are fixed in ADR 0006 (`Q-003`).
* C++ file-system seam (`Q-005`).
* Unity distribution: copy into `Assets` vs local UPM package (`Q-006`).
* Compiler/CI matrix and sanitizers (`Q-007`). Local MinGW GCC 15.2 ships no
  `libubsan`/`libasan`, so sanitizer runs need MSVC or Clang; do not claim sanitizer coverage
  from a MinGW `ctest` run.
* Benchmark corpus and performance budget (`Q-008`).
* Validation-disabled invalid UTF-8 semantics (`Q-009`); `Auto` policy sentence (`Q-010`).

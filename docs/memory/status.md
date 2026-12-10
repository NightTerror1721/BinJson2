# Status

Last updated: 2026-12-10

## Phase

Repository foundation complete; C# reference verified; C++23 port just started.
The next phase is the C++ primitives and the vector-backed conformance harness.

## Verified state

| Area | State | Evidence |
|------|-------|----------|
| Repository layout | Done | `spec/`, `tools/`, `CSharp/` solution, `CPP/`, `docs/` |
| C# library | Green | `dotnet test CSharp/BinJson2.sln`: **533 passed, 2 skipped, 0 failed** |
| C# Unity assembly | Preserved | `BinJson2.asmdef` unchanged; no Unity `.meta` files are tracked |
| Shared vectors | Regenerated | `python tools/bj2ref.py`: 55 values, 6 containers, 49 invalid |
| Embedded C# vectors | Regenerated | `python tools/gen_selftest.py`: 55 values, 27 invalid, 6 containers, 22 invalid containers |
| C++ port | Skeleton | CMake; `ctest`: 2/2 passed (`binjson2.version`, `binjson2.types`) |
| C++ architecture principle | Done | `docs/decisions/0004-cpp-architecture.md`: behavioural parity, independent design, performance-first |
| C++ coding standard | Done | `docs/architecture/cpp-style.md`; common types in `CPP/include/binjson2/core/types.hpp` |
| Build artifacts | Redirected | `CSharp/Directory.Build.props` -> repository `artifacts/` |

The two skipped C# tests are the decode-only `deflate` and `all_flags` container vectors.
Their compressed bytes depend on the compressor; the decompressed document is still
covered.

## What changed in this session

* Moved the format specification to `spec/FORMAT.md`, `spec/baseline.md` and
  `spec/vectors/`.
* Moved the Python tools to `tools/`; updated their paths and generator metadata.
* Split the C# tests out of the library into `CSharp/BinJson2.Tests/`.
* Moved the `.csproj` files next to their sources; added `CSharp/BinJson2.sln` and
  `CSharp/Directory.Build.props`.
* Removed `CSharp/BinJson2~`; the `~` wrapper is no longer needed.
* Removed all Unity `.meta` files. The repository does not track them; Unity generates
  them when the package is imported into a project.
* Redirected `bin/`/`obj/` to `artifacts/` so Unity never compiles generated sources.
* Added the C++23 CMake skeleton, version header and CTest.
* Added the C++ architecture principle (ADR 0004): C++ is behaviourally equivalent, not
  structurally identical, and performance is a first-class goal.
* Added the C++ coding standard (`docs/architecture/cpp-style.md`): naming, class design,
  SOLID, Clean Code and the common types header.
* Added `CPP/include/binjson2/core/types.hpp` with the shared byte, text, size and
  fixed-width aliases; updated the version header to use them.
* Added `AGENTS.md`, the coordinator/subagent definitions, project docs, ADRs and this
  memory system.

## Current focus

1. Apply the coding standard to every new C++ module.
2. Decide the C++ error model and public API shape (ADR 0005/0006; architecture principle
   in ADR 0004).
3. Build the C++ test-only JSON reader and conformance runner over `spec/vectors/`.
4. Port the format primitives with vector-backed tests and a C++-native design.
5. Define the benchmark corpus and performance budget (`PERF-001`).
6. Keep the parity matrix updated per module.

## Next actions

| Order | Task | Owner | Why now |
|-------|------|-------|---------|
| 1 | `DOC-001` C++ error model ADR | `cpp-porter` + coordinator | Every reader/writer signature depends on it |
| 2 | `DOC-002` C++ public API shape ADR | `cpp-porter` | Avoid rewriting the API after the first module |
| 3 | `QA-001` C++ test JSON reader | `cpp-porter` | Needed to consume the vectors |
| 4 | `PORT-001` varint/zigzag | `cpp-porter` | First format primitive; pure and easy to vector-test |
| 5 | `PORT-002` UTF-8/hex/xxHash64 | `cpp-porter` | Needed by writer/header |
| 6 | `QA-002` C++ conformance runner | `cpp-porter` + `qa-parity` | Turns the vectors into executable parity |
| 7 | `PORT-003` writer core | `cpp-porter` | First observable canonical output |
| 8 | `PORT-004` reader core + limits | `cpp-porter` | First accept/reject parity |
| 9 | `PERF-001` benchmark corpus and budget | coordinator + `qa-parity` | Makes the performance goal measurable |

## Blockers / decisions needed

* C++ error model: exceptions vs `std::expected` vs hybrid (`Q-001`).
* C++ public API shape and ownership (`Q-002`, `Q-003`).
* Deflate backend/dependency (`Q-004`).
* C++ file-system seam (`Q-005`).
* CI compiler matrix and sanitizer policy (`Q-007`).
* Benchmark corpus and performance budget (`Q-008`).
* Unity distribution: copy into `Assets` vs local UPM package (`Q-006`).

None of these block the repository organization; they block the first C++ format module.

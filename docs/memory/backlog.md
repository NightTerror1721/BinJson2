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
| DOC-001 | ADR: C++ error model | cpp-porter + coordinator | todo | - | ADR accepted; reader/writer signatures follow it |
| DOC-002 | ADR: C++ public API shape and ownership | cpp-porter | todo | DOC-001 | ADR accepted; module examples compile |
| DOC-003 | ADR: Deflate backend/dependency | cpp-porter | todo | DOC-002 | ADR accepted; decode-only vectors documented |
| DOC-004 | ADR: C++ file-system seam | cpp-porter | todo | DOC-002 | ADR accepted; memory file system in tests |
| DOC-005 | ADR: CI compiler matrix and sanitizers | qa-parity | todo | - | ADR accepted; CI commands listed |

## C++ port

| ID | Task | Owner | Status | Depends | Acceptance |
|----|------|-------|--------|---------|------------|
| QA-001 | C++ test-only JSON reader | cpp-porter | todo | FOUND-003 | Loads `spec/vectors/*.json`; no third-party dependency |
| QA-002 | C++ conformance runner | cpp-porter + qa-parity | todo | QA-001 | Runs values/containers/invalid groups |
| PORT-001 | Varint and zigzag | cpp-porter | todo | DOC-001 | Boundary/overflow tests + spec section 2 cases |
| PORT-002 | UTF-8, hex, xxHash64 | cpp-porter | todo | PORT-001 | Unit tests; xxHash64 matches Python `xxh64.py` |
| PORT-003 | HMAC-SHA256 boundary | cpp-porter | todo | DOC-003 | Container vectors with `hmacKey` pass |
| PORT-004 | Writer core (F1 values) | cpp-porter | todo | PORT-001, PORT-002, DOC-002 | `values.json` encode hex matches |
| PORT-005 | Reader core (F1 values) | cpp-porter | todo | PORT-001, PORT-002, DOC-001 | `values.json` decode matches; invalid vectors fail correctly |
| PORT-006 | Read limits and error codes | cpp-porter | todo | PORT-005 | Every `invalid.json` case, including `LimitExceeded` |
| PORT-007 | Key table and string interning | cpp-porter | todo | PORT-004, PORT-005 | Key/string vectors and round trips |
| PORT-008 | DOM | cpp-porter | todo | PORT-005 | `DomTests` equivalents pass |
| PORT-009 | Text JSON | cpp-porter | todo | PORT-008 | Section 13 mapping and `JsonTests` equivalents |
| PORT-010 | Containers | cpp-porter | todo | PORT-004, PORT-005, PORT-006 | `containers.json` passes; canonical encode matches |
| PORT-011 | Files and fallback | cpp-porter | todo | PORT-010, DOC-004 | Memory file system tests match `FileTests` |
| PORT-012 | Typed arrays and registered types | cpp-porter | todo | PORT-007, PORT-008 | `TypedArrayTests`/`TypeRegistryTests` equivalents |
| PORT-013 | Dump, self-test, canonical | cpp-porter | todo | PORT-010 | Embedded vectors and diagnostic output |
| PORT-014 | Legacy v1 | cpp-porter | todo | PORT-008, PORT-009 | `LegacyV1Tests` equivalents |

## Verification, parity and performance

| ID | Task | Owner | Status | Depends | Acceptance |
|----|------|-------|--------|---------|------------|
| PERF-001 | Define benchmark corpus and performance budget | coordinator + qa-parity | todo | - | Written metrics: throughput, allocations, peak memory, file I/O, representative workloads |
| PERF-002 | Implement C++ benchmark harness and baseline | cpp-porter + qa-parity | todo | PORT-004, PORT-005, PERF-001 | Reproducible benchmark binary/command with baseline numbers |
| PERF-003 | Tune C++ hot paths after conformance | cpp-porter | todo | PERF-002, PORT-010 | Measured improvement; vectors and feature parity unchanged |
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

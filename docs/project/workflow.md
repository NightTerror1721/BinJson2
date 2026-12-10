# Workflow

## Roles

| Agent | Mode | Owns | Does not own |
|-------|------|------|--------------|
| `coordinator` | primary | plan, task IDs, delegation, integration, final review, memory status | implementation details in a specialist area |
| `csharp-keeper` | subagent | `CSharp/` library and tests | `spec/`, `CPP/`, project docs |
| `cpp-porter` | subagent | `CPP/` library and tests | `CSharp/`, `spec/`, project docs |
| `spec-vectors` | subagent | `spec/`, `tools/` | implementations |
| `qa-parity` | subagent | verification reports, parity evidence | implementation edits |
| `docs-memory` | subagent | `docs/` structure, ADRs, glossary, links | implementation edits |

The coordinator is the only agent that talks to the user. Subagents report back with a
handoff; they do not ask the user directly.

## Task lifecycle

### 1. Intake

The coordinator reads `docs/memory/status.md`, `docs/memory/backlog.md` and the relevant
parity gaps. It either picks the next task or receives one from the user, then:

* assigns or reuses an ID (`FOUND-`, `PORT-`, `QA-`, `DOC-`, `SPEC-`);
* writes one sentence of intent and the acceptance check;
* names exactly one owner;
* records dependencies (for example, a reader task depends on the varint task).

A task without an acceptance check is not ready to start.

### 2. Clarify

The owner reads, in order: `AGENTS.md`, `status.md`, the relevant `FORMAT.md` section, the
vectors, the C# reference (for C++ work) and the current tests.

If the specification and the reference disagree, or the specification is silent and the
behaviour matters, the owner stops and returns a question. The coordinator asks
`spec-vectors` to resolve it. A resolution that changes meaning becomes an ADR and a vector.

### 3. Plan

Before editing, the owner states:

* the files it will change;
* the behaviour it must preserve;
* the tests/vectors it will add;
* whether C#/C++ parity is affected.

The coordinator may reject a plan that crosses ownership boundaries or lacks a
verification step.

### 4. Implement

* Work only inside your ownership area.
* If a change requires another area, return the need to the coordinator; do not edit across
  boundaries.
* Keep the change small enough to review. Split a large port task by module, not by
  "write everything and test at the end".
* Update comments that reference moved files or changed behaviour.
* Do not leave compatibility shims or duplicate code "for later" without a backlog item.

### 5. Verify

The owner runs the focused checks. `qa-parity` independently runs the full matrix:

* `dotnet build` and `dotnet test` for C#;
* CMake configure/build and `ctest` for C++;
* vector regeneration checks (generated files match the current generator);
* differential checks when both implementations can run the same case;
* Unity constraints: asmdef references, no tracked `.meta` files, no `bin`/`obj` in package
  folders.

A skipped test is not a pass. The two known skipped C# tests are decode-only Deflate
vectors; any new skip needs a written reason and a backlog item.

### 6. Review

The coordinator reviews for:

* spec conformance and vector coverage;
* byte-for-byte canonical output;
* error code and limit behaviour;
* unchanged public contracts, or an explicit ADR for a change;
* ownership boundaries;
* stale docs or generated files, or accidentally tracked Unity `.meta` files;
* unexplained scope creep.

Review comments should point at a file and a line, state the expected behaviour, and say
which source of truth applies.

### 7. Record

Update memory in the same session:

* `docs/memory/status.md` — phase, verified state, blockers, next actions;
* `docs/memory/backlog.md` — task status and owner;
* `docs/memory/porting-log.md` — C# module -> C++ progress;
* `docs/memory/questions.md` — open decisions, with owner and impact;
* `docs/memory/gotchas.md` — a trap that already caused a bug;
* `docs/decisions/` — durable decisions;
* `docs/memory/handoffs/` — a dated handoff for the next session when useful.

## Escalation

| Situation | First stop | Then |
|-----------|------------|------|
| Format is ambiguous | `spec-vectors` | coordinator -> ADR -> user if product-level |
| C# and spec disagree | `spec-vectors` + `csharp-keeper` | coordinator decides which is wrong |
| C++ cannot express a C# concept cleanly | `cpp-porter` | ADR documenting the idiomatic mapping |
| A test is flaky or environment-specific | `qa-parity` | coordinator; do not disable it silently |
| Ownership conflict | coordinator | split the task or sequence the work |
| User priority/question | coordinator | user |

A blocked subagent returns a handoff with `Status: blocked` and the exact decision needed.
It does not invent a decision to keep moving.

## Handoff format

Use this exact shape in the subagent report and in dated handoff files:

```text
Task: PORT-001 LEB128 varints and zigzag
Owner: cpp-porter
Status: done | partial | blocked
Changed:
  - CPP/include/binjson2/internal/varint.hpp: encode/decode API
  - CPP/tests/test_varint.cpp: boundary and malformed input cases
Verified:
  - cmake --build CPP/build: OK
  - ctest --test-dir CPP/build: 12/12 passed
Parity:
  - Matches C# BJVarint and spec/FORMAT.md section 2 for all vectors.
Open questions: none
Next: xxHash64, then the writer skeleton
```

Keep it short. Link to files or diffs instead of pasting large code.

## Definition of done

A task is complete only when:

1. The change is inside the owner's area and the diff is reviewable.
2. The relevant spec section and vectors agree with it.
3. The implementation builds without warnings.
4. Focused tests pass; the full suite passes.
5. Canonical bytes match the vectors exactly.
6. New behaviour has a regression vector and a test.
7. C#/C++ parity is unchanged or the gap is recorded.
8. Memory and documentation are updated.
9. No generated file is stale; no Unity `.meta` files were added.
10. The handoff states what was verified and what remains.

## Asking for help

Use the ownership table in `AGENTS.md`. If the owner is unknown, ask the coordinator. If
the question is about the format, do not ask an implementation; ask `spec-vectors`. If the
question is about a past decision, read `docs/decisions/` and `docs/memory/` before asking.

When you ask, include:

* the file and line you are looking at;
* the two or more interpretations;
* the vector or spec sentence that is unclear;
* why the choice matters for parity.

That turns a vague question into a decision the coordinator can make once.

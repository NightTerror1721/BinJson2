# Documentation

This directory contains the project-level documentation for BinJson2. The normative
format specification lives in [`../spec/FORMAT.md`](../spec/FORMAT.md), outside this
directory, because it is shared by both implementations.

## Start here

| Document | Read it when |
|----------|--------------|
| [`../AGENTS.md`](../AGENTS.md) | You are a coordinator or subagent starting work |
| [`memory/status.md`](memory/status.md) | You need the current state and next actions |
| [`project/workflow.md`](project/workflow.md) | You need the task lifecycle, ownership or handoff rules |
| [`project/repository-layout.md`](project/repository-layout.md) | You need to know where a file belongs |
| [`project/build-and-test.md`](project/build-and-test.md) | You need exact build and test commands |
| [`porting/parity-matrix.md`](porting/parity-matrix.md) | You need to know what is ported to C++ |

## Sections

### Project

* [`project/overview.md`](project/overview.md) — mission, scope and source-of-truth order.
* [`project/repository-layout.md`](project/repository-layout.md) — repository tree and file
  placement rules, including how Unity imports the C# folders.
* [`project/workflow.md`](project/workflow.md) — coordinator/subagent lifecycle,
  escalation, definition of done and handoff template.
* [`project/build-and-test.md`](project/build-and-test.md) — prerequisites, commands and
  expected results.
* [`project/unity.md`](project/unity.md) — using the C# library from Unity.

### Architecture

* [`architecture/README.md`](architecture/README.md) — architecture index and principles.
* [`architecture/csharp.md`](architecture/csharp.md) — C# module map and invariants.
* [`architecture/cpp.md`](architecture/cpp.md) — planned C++23 module map and open design
  decisions.
* [`architecture/cpp-style.md`](architecture/cpp-style.md) — C++ naming, class design, SOLID,
  Clean Code and common types.

### Porting

* [`porting/README.md`](porting/README.md) — porting strategy and order.
* [`porting/parity-matrix.md`](porting/parity-matrix.md) — feature-by-feature status.
* [`porting/csharp-to-cpp-map.md`](porting/csharp-to-cpp-map.md) — responsibility checklist
  (not a target file layout).

### Decisions

Architecture decision records (ADRs) live in [`decisions/`](decisions/README.md). Read the
ones that touch your task before changing behaviour.

### Memory

The living state of the project is in [`memory/`](memory/README.md): status, backlog, open
questions, porting log, glossary, gotchas, dated handoffs and optional verification reports
in [`memory/reports/`](memory/reports/README.md).

## Documentation rules

* Write in English, matching the format specification and the source comments.
* Link to the canonical file instead of copying its contents.
* Record state in `memory/`, durable decisions in `decisions/`, and stable reference
  material in `architecture/` or `project/`.
* When a document becomes wrong, fix it in the same session as the change that made it
  wrong. Do not leave a stale "TODO" without an owner and a backlog ID.

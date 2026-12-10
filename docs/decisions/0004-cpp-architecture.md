# 0004 — C++ is behaviourally equivalent, not structurally identical

* Status: accepted
* Date: 2026-12-10
* Owners: coordinator, cpp-porter, spec-vectors, qa-parity
* Affects: C++ architecture, public API, performance, porting plan

## Context

The C# implementation is complete and is the behavioural reference. The C++23 port must
implement the same format and every feature the C# library exposes, but C++ has different
idioms, memory tools and performance constraints. A mechanical 1:1 translation would inherit
C# abstractions that are not optimal in C++: class-per-concept layouts, pooling designed for
the .NET GC, DOM nodes that copy data, and virtual dispatch in hot paths.

The project also has an explicit goal: the C++ implementation should be as fast and
efficient as practical without sacrificing any C# feature.

## Decision

C++ parity is defined at the **format and behaviour boundary**, not at the source-file or
class boundary.

C++ must preserve:

* the same canonical bytes for the same options and value;
* the same accept/reject decisions, error codes, limit categories and check order;
* the same JSON mapping, including integer/float width and registered types;
* every public feature: values, DOM, text JSON, containers, HMAC, Deflate, sections, files,
  fallback reads, typed arrays, registered structs, blocks, extensions, converters, dump,
  self-test and legacy v1.

C++ is free to choose:

* its own module boundaries and header layout;
* its own class names and public API shape;
* zero-copy views, arenas/`std::pmr`, flat maps, sorted vectors or other C++ data structures;
* streaming or memory-mapped I/O where the behaviour stays the same;
* compile-time dispatch, templates or type erasure, as long as application-facing extension
  points remain usable and safe;
* a different DOM representation, or an optional DOM layer for callers that do not need it.

C++ must not:

* drop, weaken or silently change a C# feature;
* invent format behaviour or become more lenient;
* copy a C# abstraction when a simpler or faster C++ design preserves the contract;
* claim parity without the shared vectors and the behavioural tests.

Performance work follows the same rule as correctness: measure, then optimize. The C++
implementation gets a benchmark suite and a written performance budget; a change that
improves speed must not change canonical output or error behaviour.

## Consequences

* The C# file map is a coverage checklist, not a target architecture. C++ may merge, split
  or replace modules.
* `docs/architecture/cpp.md` describes a C++-native design, not a translation of the C#
  folder tree.
* Public API parity is semantic. A C++ caller may write different code to do the same thing.
* The port needs both conformance tests and benchmarks; passing vectors alone is not enough
  to claim the performance goal.
* Reviewers reject two opposite mistakes: a literal C# translation that ignores C++
  performance, and a "clean" rewrite that loses an edge case.

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| 1:1 structural port | Easy to review at first, but inherits .NET-specific pooling, allocation and class boundaries; slower and unidiomatic in C++. |
| Rewrite only from `FORMAT.md`, ignore C# | The spec is intentionally normative but not exhaustive about every edge case; C# tests encode behaviour that would be lost. |
| Copy C# public API names exactly | C++ callers expect spans, views and value semantics; forcing C# names and ownership would make the API awkward and slower. |
| Optimize later, correctness first with a literal port | A literal port creates structural decisions that are expensive to undo; the architecture must leave room for zero-copy and flat data structures from the start. |

## Verification

* Every C++ capability is checked against `spec/vectors/` and the equivalent C# tests.
* The parity matrix records feature coverage, not file correspondence.
* A benchmark suite measures encode/decode throughput, allocations, peak memory and file
  I/O for representative values, containers and registered types.
* A performance change must pass conformance before its numbers are accepted.

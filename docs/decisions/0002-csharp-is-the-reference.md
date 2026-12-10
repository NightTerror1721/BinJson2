# 0002 — C# is the behavioural reference; the spec is normative

* Status: accepted
* Date: 2026-12-10
* Owners: coordinator, spec-vectors, csharp-keeper, cpp-porter
* Affects: format, both implementations

## Context

The C# library is finished and has a large test suite. The C++ port is new. There will be
cases where `spec/FORMAT.md` is silent or where C# has an edge-case behaviour that is not
spelled out. Without a rule, the C++ implementation could "fix" a difference locally and
the two libraries would drift.

## Decision

Use this order when sources disagree:

1. `spec/FORMAT.md` — normative.
2. `spec/vectors/*.json` — executable conformance oracle.
3. C# implementation and tests — reference for behaviour the spec leaves implicit.
4. C++ implementation — must match 1-3; never defines format behaviour.

A C#/spec disagreement is a bug. `spec-vectors` and `csharp-keeper` investigate; the
coordinator decides whether the spec or C# is wrong. The resolution is recorded as an ADR
and covered by a vector before the implementation changes.

C++ may use idiomatic API shapes, memory ownership, data structures and error propagation
and is free to differ structurally ([ADR 0004](0004-cpp-architecture.md)), but the encoded
bytes, accept/reject decisions, error codes, limits, JSON mapping and feature coverage must
match.

## Consequences

* The C++ port cannot unilaterally add a tag, a canonical choice, a limit or a lenient
  parse.
* A C# bug fix that changes accepted input needs a spec clarification and a vector; it is
  not just a C# commit.
* Reviewers can reject a C++ change that is "more sensible" but not what C# does.
* The C++ public API may differ; parity is tested at the format boundary, not by matching
  class names.

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| C++ is a fresh interpretation of the spec | The spec is not complete enough for every edge case; two interpretations would diverge. |
| C# is normative even when the spec says otherwise | That makes the spec decorative and prevents non-C# implementations from being independently verifiable. |
| Freeze both implementations and never change | Bugs and format clarifications still need a path; the ADR/vector process is that path. |

## Verification

* Every ported module cites the C# source and the spec section in its handoff.
* `qa-parity` rejects a C++ behaviour that has no C#/spec counterpart.
* Format changes always include an ADR and a vector.

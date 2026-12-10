# 0003 — Spec and vectors live outside both implementations

* Status: accepted
* Date: 2026-12-10
* Owners: coordinator, spec-vectors
* Affects: format, tooling, both implementations

## Context

The format specification and test vectors were originally inside the C# Unity package
(`CSharp/BinJson2/Docs/`). A C++ port must use the same contract, and the vectors must not
be produced by the implementation they are testing, or they would only prove
self-consistency.

## Decision

* `spec/FORMAT.md` and `spec/vectors/` live at the repository root.
* `tools/bj2ref.py` is an independent reference encoder written from the specification,
  not from C#. It generates the vectors.
* `tools/gen_selftest.py` converts the vectors into the embedded C# self-test data.
* Both implementations consume `spec/vectors/` in their tests. Neither may hand-edit the
  generated vector files.
* The C# library README links to `../../spec/`; the C++ README links to `../spec/`.

## Consequences

* A vector change is a format change: run `bj2ref.py`, then `gen_selftest.py`, then both
  test suites.
* The C# package no longer carries the spec or vectors; a consumer that wants them uses the
  repository or a separate distribution decision.
* The vector generator is language-independent and reviewed like a specification artifact.
* If the C# and C++ tests disagree, the first question is which one matches the vector, not
  which one looks nicer.

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| Keep vectors under `CSharp/BinJson2/Docs` and read them from C++ | C++ would depend on a C# package path and the spec would look C#-owned. |
| Generate vectors from C# | The test would be circular; C# bugs would become expected output. |
| Duplicate vectors in both projects | Two copies drift and the "shared contract" claim becomes false. |
| Generate vectors from C++ | Same circularity, just in the other direction. |

## Verification

* `python tools/bj2ref.py` regenerates `spec/vectors/` deterministically.
* `python tools/gen_selftest.py` regenerates `BJSelfTestVectors.cs`.
* C# tests load the root vectors and `SelfTestTests.EmbeddedVectorsMatchTheFiles` fails on
  drift.
* C++ tests will load the same files once the conformance runner exists.

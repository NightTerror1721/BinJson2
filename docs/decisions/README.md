# Architecture decision records

An ADR records a decision that is expensive to reverse or that future agents must not
silently contradict. Examples: repository layout, source-of-truth order, error model,
public API shape, format-version changes, third-party dependencies.

## When to write one

Write an ADR when a decision:

* changes the format, canonical bytes, validation order, limits or error codes;
* changes the public API or the repository layout;
* chooses a dependency or a platform constraint;
* resolves a C#/C++ disagreement about behaviour;
* rejects an obvious alternative for a reason future readers would otherwise re-litigate.

Do not use an ADR for a routine task or a temporary workaround. Use `memory/backlog.md` or
`memory/questions.md` for those.

## Process

1. Copy [`template.md`](template.md) to `NNNN-short-title.md` (next number).
2. State the context, the decision and the consequences, including rejected options.
3. If the decision changes the format, update `spec/FORMAT.md` and add vectors in the same
   change series.
4. Ask the coordinator to approve it. A subagent may propose, not unilaterally decide.
5. Link the ADR from the task, the relevant document and the handoff.

## Index

| ADR | Title | Status |
|-----|-------|--------|
| [0001](0001-repository-layout.md) | Repository layout: shared spec, C# solution, sibling tests | Accepted |
| [0002](0002-csharp-is-the-reference.md) | C# is the behavioural reference; the spec is normative | Accepted |
| [0003](0003-shared-spec-and-vectors.md) | Spec and vectors live outside both implementations | Accepted |
| [0004](0004-cpp-architecture.md) | C++ is behaviourally equivalent, not structurally identical | Accepted |
| [0005](0005-cpp-error-model.md) | C++ error model: `std::expected` at the boundary, sticky error inside | Accepted |
| [0006](0006-cpp-api-and-ownership.md) | C++ public API shape and ownership | Accepted |
| [0007](0007-deflate-backend.md) | Deflate backend: vendored miniz 2.2.0 | Accepted |
| [0008](0008-dom-storage.md) | DOM storage: tagged `Value`, shared mutable arrays/objects, immutable payloads | Accepted |
| [0009](0009-text-json-api.md) | Text JSON: UTF-8 API, Result errors and the section 13 encoding | Accepted |
| [0010](0010-typed-conversion.md) | Typed converters, type identity and the chrono adapter | Accepted |
| [0011](0011-file-system-seam.md) | C++ file-system seam, atomic writes and fallback reads | Accepted |
| [0012](0012-typed-io.md) | Typed I/O, tolerant struct reads and JSON converter payloads | Accepted |
| [0013](0013-typed-array-conveniences.md) | Typed-array convenience overloads for Writer and Reader | Accepted |
| [0014](0014-diagnostics-output.md) | Diagnostics: canonical text, transcode and the annotated dump | Accepted |
| [0015](0015-legacy-v1.md) | Legacy BinJson v1 import and transition export | Accepted |
| [0016](0016-self-test.md) | The embedded self-test (vectors, report and the non-finite skip) | Accepted |
| [0017](0017-benchmarks.md) | Benchmark corpus, metrics and performance budget | Accepted |
| [0018](0018-ci.md) | CI matrix, sanitizers and generated-file checks | Accepted |

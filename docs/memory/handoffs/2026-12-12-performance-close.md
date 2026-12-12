# Handoff — 2026-12-12 — performance close-out

## Task

`PERF-001`..`PERF-003`: shared benchmark corpus/harnesses, the first baseline, the string
DOM/JSON gaps and the crypto/Deflate assessment (ADR 0017).

## Owner

coordinator (budget), `spec-vectors` (corpus), `cpp-porter` (C++ harness/optimizations),
`csharp-keeper` (C# harness), `qa-parity` (measurement and verification).

## Status

`done`. No port or performance task remains.

## Result

* Shared corpus: 8 documents, 3,282,521 bytes, `--check` fresh.
* C++ `binjson2_bench` and C# `BinJson2.Benchmarks` emit the same 38 rows; the budget gate is
  the stabilized run (pinned, 5+21, median of 3).
* `PERF-002`: ASCII conversion fast paths, direct source bytes for unescaped ASCII JSON strings,
  single DOM string read/check; `json_parse/strings` 1.025× and `dom_decode/strings` 1.063× C#
  under the gate. `dom_decode` measures construction only; teardown is reported separately.
* `PERF-003`: `container_decode/container_hmac_sections` passes at 1.066×; Deflate encode is
  ~2× slower because miniz level 6 is slower than zlib level 6 (ADR 0017 §3 makes it
  informational; ADR 0007 would be required to change the backend). Optional future: SHA-NI
  dispatch (not needed for the budget).
* All core rows pass; no format, storage or error-code change.

## Verified

* CTest **26/26** Debug and Release, GCC 15.2 and MSVC; MSVC ASan and GCC `-fno-rtti`.
* C# **557 passed, 2 skipped**.
* `binjson2.self_test` 394/394; vectors 55/6/50; the generated C++ and C# vectors/corpus are
  fresh.
* Final baseline and the PERF-002/003 measurements are in `docs/project/benchmarks.md`.

## Open decisions (not port tasks)

`Q-006` Unity distribution, `Q-007` CI/sanitizers, `Q-009` validation-off UTF-8, `Q-010` the
`Auto` policy sentence, `Q-013` the `$time` grammar.

## Next

Resolve the open decisions with the user/spec owner; the implementation has no pending feature.

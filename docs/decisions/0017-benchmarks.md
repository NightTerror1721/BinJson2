# 0017 — Benchmark corpus, metrics and performance budget

* Status: accepted
* Date: 2026-12-12
* Owners: coordinator (proposal), `qa-parity` (measurement), `cpp-porter` (C++ harness),
  `csharp-keeper` (C# harness), `spec-vectors` (corpus generator)
* Affects: `spec/benchmarks/`, `tools/gen_bench.py`, `CPP/bench/`,
  `CSharp/BinJson2.Benchmarks/`, `docs/project/benchmarks.md`
* Answers: `Q-008` (benchmark corpus and performance budget)
* Depends on: [ADR 0004](0004-cpp-architecture.md), [ADR 0006](0006-cpp-api-and-ownership.md),
  [ADR 0007](0007-deflate-backend.md)

## Context

ADR 0004 makes performance part of the port's goal, but "as fast as possible" is not
measurable without a fixed corpus and a budget. The C++ library is functionally complete
(`PORT-000`..`PORT-014`, `PORT-013b`); the next step is to make the performance claim
reproducible and to catch a regression before it becomes a habit.

The two implementations must be compared fairly: same input bytes, same machine, Release
builds, the operation timed alone, and the same warm-up/median rules. The corpus should cover
the real shapes (a game save, a large mixed document, values, containers with Deflate/HMAC/
sections, text JSON and files) without becoming a separate product.

## Decision

### 1. A shared generated corpus

`tools/gen_bench.py` (Python standard library) writes `spec/benchmarks/corpus.json`, a tracked
file with named hex documents:

| Name | Shape | Purpose |
|------|-------|---------|
| `values` | the 55 `values.json` values in one array | scalar width/branch coverage |
| `save_small` | a realistic object (~4 KB): strings, binary, typed arrays, a struct, a block, an extension, nested objects | the "game save" shape |
| `save_large` | the same schema scaled to ~1 MiB (many records/strings) | throughput and allocation |
| `numbers` | 100,000 mixed integers/floats | numeric hot path |
| `strings` | 20,000 short/medium strings with repeats | key/string tables and interning |
| `container_plain`, `container_deflate`, `container_hmac_sections` | containers around `save_large`/`save_small` | header, hash, MAC, Deflate, sections |

The generator uses the independent `bj2ref` encoder and the vector registry, never either
implementation. It is deterministic (`--check` detects drift) and its output is a test fixture,
not a source of truth.

### 2. Metrics

Each harness measures, on the named documents (unless a metric does not apply):

* **streaming decode** (`skipValue`/`Skip`, validating every byte): MB/s of input;
* **DOM decode** (`decodeValue`/`BJValue.Decode`): MB/s of input;
* **canonical encode** (`encodeValue`/`Encode`): MB/s of output;
* **interned encode** (the same tree, `internStrings` on): MB/s of output;
* **text JSON serialize** and **parse** (`serializeJson`/`BJJson.Serialize`, parse): MB/s;
* **container decode** (plain/deflate/HMAC/sections) and **container encode**: MB/s;
* **file write/read** on a temporary directory (atomic write/read, fallback not timed):
  operations/s and MB/s.

A run consists of 3 warm-up iterations followed by 7 measured iterations. The report gives the
median and the min/max. The timer wraps only the operation; the input is decoded/prepared
before timing. MB/s is bytes of the document or of the output, not wall-clock bytes allocated.

**DOM decode timing.** `dom_decode` measures decode/construction only. The decoded DOM is
destroyed outside the timed region; the teardown is a separate cost reported informationally in
`docs/project/benchmarks.md`. The C# harness never forces a collection inside the measured
loop, so GC time is not charged to decode either. Every other metric keeps the existing "timer
wraps only the operation" rule.

**Stabilized gate.** The default 3 warm-up + 7 measured run is a smoke value. For the budget
comparison (especially sub-2 ms rows) use the stabilized run: both harnesses run sequentially
with processor affinity/high priority, 5 warm-up + 21 measured, median of 3 passes. A regression
is confirmed only when the stabilized run and the default run agree; host noise alone does not
reclassify a row.

### 3. Budget

* **Relative to C#:** on the same machine and Release configuration, the C++ median must be at
  least the C# median on every core metric (streaming decode, DOM decode, canonical encode,
  interned encode, text serialize/parse, container decode/encode). A 5% noise allowance is
  applied; a result below that is a regression to investigate, not a silent pass.
* **Relative to the baseline:** no core metric may regress more than 10% from the value recorded
  in `docs/project/benchmarks.md` for the same machine/compiler/commit family.
* **Absolute floors** (informational, not gating): on the current Windows development machine,
  Release GCC/MSVC, a rough target is streaming decode >= 300 MB/s, DOM decode >= 150 MB/s,
  canonical encode >= 150 MB/s, text JSON >= 50 MB/s. They are recorded to make a slow machine
  obvious, not to fail a different CPU.
* File I/O and Deflate are reported but not compared to C# as a hard budget (the platform
  cache and miniz/zlib differences dominate); they are tracked for regressions.

The budget is about the library, not the self-test or the benchmark harness itself.

### 4. Harnesses

* `CPP/bench/bench.cpp`, built only with `-DBINJSON2_BUILD_BENCH=ON` (default OFF, so CTest
  stays 26/26), reads `spec/benchmarks/corpus.json` (via a small JSON reader or a compiled-in
  path argument), runs the metrics and writes CSV/Markdown to stdout.
* `CSharp/BinJson2.Benchmarks/` is a console project referencing `BinJson2`, using the same
  corpus and the same iteration/median rules, and writes the same CSV/Markdown shape.
* `qa-parity` runs both on the same machine, records the results in
  `docs/project/benchmarks.md` (date, commit, OS, compiler/runtime, CPU), and reports any
  budget violation.
* The corpus generator and both harnesses are not part of the library ABI and add no runtime
  dependency to `binjson2`.

## Consequences

* Performance becomes a reproducible comparison instead of an adjective; a regression is a
  concrete row in a report.
* The C++ and C# harnesses share the input file, so a difference is never a corpus difference.
* The budget is relative and machine-local; absolute floors are guidance, not a CI gate.
* The benchmark corpus adds a generated tracked file and a tool; `--check` keeps it fresh.
* `Q-008` is resolved by this ADR once the baseline is recorded.

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| Build the DOM programmatically in each language | Two generators can drift; a shared byte corpus makes the comparison exact. |
| Use only the existing 55 values | They are small and scalar-heavy; they miss the large mixed save and the container/Deflate costs. |
| Absolute MB/s thresholds as the only gate | Hardware-dependent and unfair across machines; relative C# and baseline are stable. |
| Add the benchmark to CTest | It would add seconds to every test run and make a debug build slower; the budget is a Release report, not a unit test. |
| Benchmark only the C++ side | The goal is parity and "as fast as possible"; without the C# number there is no reference. |
| Use a third-party benchmark framework | A dependency for a small deterministic loop; the standard library is enough (ADR 0006). |

## Verification

Planned for `PERF-001`:

* `python tools/gen_bench.py` and `--check` (deterministic; corpus names/shapes as above).
* `cmake -S CPP -B CPP/build/bench -G Ninja -DCMAKE_BUILD_TYPE=Release -DBINJSON2_BUILD_BENCH=ON`,
  build and run the C++ harness.
* `dotnet run -c Release --project CSharp/BinJson2.Benchmarks`.
* `qa-parity` records the first baseline in `docs/project/benchmarks.md` and confirms the C++
  medians meet the budget against C# and the 10% baseline rule.
* All existing tests stay green; the benchmark target is not part of CTest.

## Review note

Proposed by the coordinator on 2026-12-12 and accepted with the first baseline recorded in
`docs/project/benchmarks.md` (commit `f796793`, corpus `fb953f2e4b40c13a`, 3 passes). The
baseline passes 30/33 core rows; three gaps are assigned rather than hidden: `json_parse/strings`
0.690× and `dom_decode/strings` 0.879× are `PERF-002`, and the warmed
`container_decode/container_hmac_sections` 0.674× (within noise in isolation) is tracked with
the crypto/Deflate work. `Q-008` is resolved by this acceptance; the 10% baseline rule applies
to future runs.

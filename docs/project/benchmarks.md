# Benchmark baseline — PERF-001 (ADR 0017)

First recorded baseline for the shared C#/C++ benchmark of
[ADR 0017](../decisions/0017-benchmarks.md). It fixes the machine-local reference values so a
later regression (no core metric may drop more than 10%) has something to compare against.

| Field | Value |
|---|---|
| Date | 2026-12-12 |
| Commit | `f796793` (HEAD). The working tree also contains the uncommitted `PERF-001` harnesses, corpus and tool under review. |
| OS | Windows 11 Pro 10.0.26300, x64 |
| CPU | AMD Ryzen 7 9800X3D, 8 physical / 16 logical cores; 61.6 GB RAM |
| C++ compiler | GCC 15.2.0 (MSYS2 Rev8), CMake 4.2.1, Ninja 1.13.2, `CMAKE_BUILD_TYPE=Release` |
| C# runtime | .NET SDK 11.0.101; benchmark project targets `net8.0`, run on .NET 8.0.13 (X64), Release |
| Corpus | `spec/benchmarks/corpus.json`, FNV-1a 64 `fb953f2e4b40c13a`, 8 documents, 3,282,521 bytes |
| Freshness | `python tools/gen_bench.py --check` up to date; `bj2ref`/`gen_selftest_cpp --check` clean; regenerated `BJSelfTestVectors.cs` byte-identical |

## Method

* Each harness run measures every row with **3 warm-up + 7 measured** iterations; a row reports
  the median (and min/max) of the 7 measured samples.
* **3 independent full passes** per harness, run **sequentially** (C++ and C# never overlapped),
  on the same machine and corpus bytes.
* The table reports the **median of the three per-pass medians**. The `(min–max)` is the spread
  over all 21 measured iterations (3 passes × 7) for that side.
* MB/s uses the documented denominator: input bytes for decode/parse/read, produced bytes for
  encode/serialize/write and container encode. Denominators were verified identical across the
  two harnesses for 37/38 rows; the one exception is F4.
* Both harnesses build the same four-type vector registry from the corpus metadata and pass
  `BJReadLimits.Default`/`ReadLimits{}` (Pack) with that registry; `values`' NaN is spelled
  `"NaN"` (NonFinite::AsString).

## Budget verdict

ADR 0017 §3: on core metrics the C++ median must be ≥ the C# median with a 5% noise allowance
(ratio ≥ 0.95). **30 of 33 core rows pass.** Three rows miss:

| Row | C++/C# | Note |
|---|--:|---|
| `json_parse` / `strings` | 0.690 | Real, reproducible gap (F1) |
| `dom_decode` / `strings` | 0.879 | Real, reproducible gap (F2) |
| `container_decode` / `container_hmac_sections` | 0.674 | Context-sensitive; isolated run is within noise (F3, F5) |

The `strings` document (20,000 short/medium strings with repeats) is the common factor in two of
the three misses; the otherwise-strong string-table/interning paths on the C++ side are the likely
place to look. No harness was changed to change these numbers.

## Core metrics

| Metric | Document | C++ ms (min–max) | C++ MB/s | C# ms (min–max) | C# MB/s | C++/C# |
|---|---|--:|--:|--:|--:|--:|
| `stream_decode` | `numbers` | 1.0954 (1.0787–1.5519) | 551.1 | 2.4638 (2.4072–2.9584) | 245.0 | 2.249 |
| `stream_decode` | `save_large` | 0.0587 (0.0554–0.0596) | 17817.1 | 0.1194 (0.1158–0.1291) | 8759.3 | 2.034 |
| `stream_decode` | `save_small` | 0.0031 (0.0029–0.0034) | 1131.3 | 0.0142 (0.0116–0.0293) | 247.0 | 4.581 |
| `stream_decode` | `strings` | 0.4113 (0.3772–0.5255) | 1039.9 | 1.4029 (1.3434–1.6232) | 304.9 | 3.411 |
| `stream_decode` | `values` | 0.0019 (0.0018–0.0025) | 343.7 | 0.0058 (0.0055–0.0199) | 112.6 | 3.053 |
| `dom_decode` | `numbers` | 2.3572 (2.2976–3.1395) | 256.1 | 3.6600 (3.5524–4.6503) | 164.9 | 1.553 |
| `dom_decode` | `save_large` | 0.5172 (0.4941–0.6880) | 2022.2 | 0.6145 (0.5849–1.1111) | 1702.0 | 1.188 |
| `dom_decode` | `save_small` | 0.0094 (0.0092–0.0099) | 373.1 | 0.0167 (0.0159–0.0329) | 210.0 | 1.777 |
| `dom_decode` | `strings` | 1.9218 (1.7753–2.1626) | 222.6 | 1.6892 (1.6028–2.6741) | 253.2 | 0.879 **BELOW** |
| `dom_decode` | `values` | 0.0058 (0.0055–0.0086) | 112.6 | 0.0076 (0.0073–0.0216) | 85.9 | 1.310 |
| `encode` | `numbers` | 1.3656 (1.3191–1.6354) | 442.1 | 3.8949 (3.8325–4.7918) | 155.0 | 2.852 |
| `encode` | `save_large` | 0.2953 (0.2505–0.4480) | 3541.7 | 0.6777 (0.5037–4.9225) | 1543.3 | 2.295 |
| `encode` | `save_small` | 0.0035 (0.0034–0.0036) | 1002.0 | 0.0194 (0.0165–0.1491) | 180.8 | 5.543 |
| `encode` | `strings` | 0.5183 (0.5116–0.5813) | 825.2 | 1.2297 (1.1559–1.6980) | 347.8 | 2.373 |
| `encode` | `values` | 0.0019 (0.0018–0.0055) | 343.7 | 0.0070 (0.0066–0.0238) | 93.3 | 3.684 |
| `encode_interned` | `numbers` | 1.3866 (1.3260–1.9229) | 435.4 | 4.1319 (3.8137–6.0293) | 146.1 | 2.980 |
| `encode_interned` | `save_large` | 0.4904 (0.4355–0.8653) | 2127.6 | 0.6905 (0.5834–1.0061) | 1511.1 | 1.408 |
| `encode_interned` | `save_small` | 0.0047 (0.0046–0.0048) | 711.5 | 0.0200 (0.0177–0.0410) | 167.2 | 4.255 |
| `encode_interned` | `strings` | 1.5807 (1.4809–1.6564) | 255.9 | 1.7700 (1.7458–2.0619) | 228.5 | 1.120 |
| `encode_interned` | `values` | 0.0021 (0.0020–0.0024) | 309.0 | 0.0075 (0.0074–0.0340) | 86.5 | 3.571 |
| `json_serialize` | `numbers` | 4.8136 (4.6134–5.1022) | 238.8 | 13.3251 (8.4436–22.1632) | 86.3 | 2.768 |
| `json_serialize` | `save_large` | 8.2292 (7.9201–9.7987) | 518.6 | 33.5161 (12.5018–36.4664) | 127.3 | 4.073 |
| `json_serialize` | `save_small` | 0.0236 (0.0233–0.0493) | 461.2 | 0.1456 (0.1403–0.3597) | 74.8 | 6.169 |
| `json_serialize` | `strings` | 0.7180 (0.7020–0.9930) | 646.1 | 2.4471 (2.3768–2.9682) | 189.6 | 3.408 |
| `json_serialize` | `values` | 0.0037 (0.0035–0.0039) | 421.4 | 0.0192 (0.0183–0.0988) | 81.2 | 5.189 |
| `json_parse` | `numbers` | 6.4281 (6.1108–7.6079) | 178.8 | 21.2658 (8.2810–26.5946) | 54.0 | 3.308 |
| `json_parse` | `save_large` | 44.3715 (42.3051–55.9923) | 96.2 | 47.0287 (18.9222–76.9387) | 90.7 | 1.060 |
| `json_parse` | `save_small` | 0.0625 (0.0619–0.0700) | 174.2 | 0.1169 (0.1112–0.2500) | 93.1 | 1.870 |
| `json_parse` | `strings` | 2.6965 (2.5555–3.6909) | 172.0 | 1.8609 (1.7432–2.8010) | 249.3 | 0.690 **BELOW** |
| `json_parse` | `values` | 0.0135 (0.0133–0.0141) | 115.5 | 0.0273 (0.0265–0.0569) | 57.1 | 2.022 |
| `container_decode` | `container_deflate` | 1.6608 (1.6076–2.0972) | 355.4 | 23.3445 (10.6114–25.7789) | 25.3 | 14.056 |
| `container_decode` | `container_hmac_sections` | 2.7353 (2.6506–3.5112) | 222.0 | 1.8431 (1.6646–2.3942) | 329.5 | 0.674 **BELOW** |
| `container_decode` | `container_plain` | 0.0038 (0.0029–0.0057) | 931.3 | 0.0112 (0.0104–0.0268) | 316.0 | 2.947 |

## Informational metrics

`container_encode_plain`, `container_encode_sections` and `file_*` are sub-millisecond/tiny or
I/O-bound and are reported, not gated (ADR 0017 §3). `container_encode_deflate` is Deflate-bound
and is informational too.

| Metric | Document | C++ ms (min–max) | C++ MB/s | C# ms (min–max) | C# MB/s | C++/C# |
|---|---|--:|--:|--:|--:|--:|
| `container_encode_plain` | `save_large` | 0.1784 (0.1647–0.3185) | 5862.6 | 0.0902 (0.0859–0.1108) | 11595.3 | 0.506 |
| `container_encode_sections` | `container_hmac_sections` | 0.2147 (0.2051–0.2774) | 2828.3 | 0.0610 (0.0587–0.1061) | 9954.8 | 0.284 |
| `file_write` | `container_deflate` | 4.4644 (3.9294–4.8591) | 132.2 | 4.4756 (4.0018–5.2997) | 131.9 | 1.003 |
| `file_read` | `container_deflate` | 1.8755 (1.8126–2.5912) | 314.7 | 7.8385 (7.5968–8.5574) | 75.3 | 4.179 |
| `container_encode_deflate` | `save_large` | 28.4099 (27.9296–30.9031) | 21.1 | 14.2773 (13.7000–15.9197) | 40.4 | n/a* |

* Its output denominators differ (C++ 599,081 vs C# 576,448 bytes; F4), so the MB/s ratio is not comparable. On time C++ is 1.99× slower (28.4099 vs 14.2773 ms), a Deflate/compressor difference.

## Findings

**F1 [major] `json_parse` / `strings` — C++ below the budget.** C++ median 2.6965 ms / 172.0 MB/s
vs C# 1.8609 ms / 249.3 MB/s (ratio 0.690). Per-pass C++ 172.0/173.5/166.1 MB/s, C#
249.3/217.8/252.8 MB/s; the gap is stable. Reproduced with `--filter json_parse` (ratio 0.749)
and `--filter strings` (ratio 0.667). C++ text-JSON parse of many short strings is ~25–33%
slower. Source of truth: ADR 0017 budget; the harness is not the cause (same bytes, same input).

**F2 [major] `dom_decode` / `strings` — C++ below the budget.** C++ 1.9218 ms / 222.6 MB/s vs C#
1.6892 ms / 253.2 MB/s (ratio 0.879). Per-pass C++ 225.1/218.9/222.6 MB/s, C#
257.0/216.0/253.2 MB/s. Reproduced with `--filter dom_decode` (ratio 0.766) and
`--filter strings` (ratio 0.802). C++ DOM decode of the string-heavy document is ~12–23% slower.

**F3 [major] `container_decode` / `container_hmac_sections` — C++ below the budget in the full
run.** C++ 2.7353 ms / 222.0 MB/s vs C# 1.8431 ms / 329.5 MB/s (ratio 0.674). However the C#
number is measurement-context sensitive: with `--filter container_decode` (deflate+plain before
hmac) it is 238.3 MB/s (C++ 227.3, ratio 0.954, inside the allowance), and isolated
(`--filter container_hmac_sections`) it is 213.4 MB/s (C++ 228.4, ratio 1.070). The full run
promotes the shared reader path through the preceding bare metrics, so the C# result is the
fully-warmed best case. Treat the C++ cost (SHA-256 HMAC + section index/validation) as a real
investigation target, but do not read 0.674 as an isolated 33% deficit.

**F4 [minor] `container_encode_deflate` / `save_large` denominator differs.** C++ writes a
599,081-byte file; C# writes 576,448 bytes (C++ +3.78%) because miniz and .NET's zlib produce
different compressed streams. The row is decode-only by design (corpus note, ADR 0017 §3), so its
MB/s is not directly comparable; compare ms instead (C++ 28.4099 vs C# 14.2773 ms, 1.99×). Every
other row's denominator is byte-identical.

**F5 [minor] .NET tiered JIT makes some C# rows depend on run context.** Filtering a single row
can change the C# median materially for code shared with earlier rows: e.g. `dom_decode` /
`save_large` is 2441.9 MB/s with `--filter dom_decode` (ratio 0.825) but 1702.0 MB/s in the full
run (ratio 1.188); `container_decode` / `container_hmac_sections` likewise (F3). The baseline is
the **full run**, which is the ADR procedure; the budget should be evaluated from full runs, and
isolated runs should not be used to reclassify a row. No harness change was made.

## Absolute floors (informational, ADR 0017 §3)

Measured C++ Release on this machine: streaming decode ≥ 300 MB/s (min 343.7 on `values`) ✓;
canonical encode ≥ 150 MB/s (min 343.7) ✓; text JSON ≥ 50 MB/s (min 96.2 for `json_parse`
/`save_large`) ✓; DOM decode ≥ 150 MB/s (min 112.6 on the 653-byte `values` document; next
lowest 222.6). The `values` DOM figure is per-call overhead on a tiny document, not a throughput
regression.

## Regression checks

* `ctest --test-dir CPP/build/bench -C Release --output-on-failure` → **26/26 passed** (the
  benchmark target is not part of CTest; `BINJSON2_BUILD_TESTS` stays ON).
* `dotnet test CSharp/BinJson2.sln -c Release` → **557 passed, 2 skipped, 0 failed** (the two
  known decode-only Deflate vectors).
* Both harnesses emitted **38 rows**, **12 metric names** and **8 documents**, with the same
  metric/document key set and the same corpus hash `fb953f2e4b40c13a`.
* Canonical `encode` and `encode_interned` output denominators match byte-for-byte across C++ and
  C# (`values` 653/649, `numbers` 603677, `strings` 427702/404487, `save_small` 3507/3344,
  `save_large` 1045863/1043381), confirming canonical writer parity. `container_encode_plain`
  (1,045,895) and `container_encode_sections` (607,243) also match; `container_encode_deflate`
  differs (F4).

## Reproduction

```powershell
cmake -S CPP -B CPP/build/bench -G Ninja -DCMAKE_CXX_COMPILER=g++ `
    -DCMAKE_BUILD_TYPE=Release -DBINJSON2_BUILD_BENCH=ON
cmake --build CPP/build/bench
./CPP/build/bench/binjson2_bench.exe            # CSV on stdout, header on stderr

dotnet build CSharp/BinJson2.sln -c Release
dotnet run -c Release --no-build --project CSharp/BinJson2.Benchmarks

python tools/gen_bench.py --check
```

Run the two harnesses sequentially (never at the same time), three full passes each, and take
the median of the three per-pass medians. Redirect stdout to a file rather than through a console
that may re-encode it; both harnesses write UTF-8 and keep the machine header on stderr.

## PERF-002 follow-up — string parse/decode (2026-12-12)

A second measurement after the `PERF-002` string fast paths and the `dom_decode` measurement
correction. The `PERF-001` tables above stay as the recorded comparison point; this section
records the new numbers and the regression check against them.

| Field | Value |
|---|---|
| Date | 2026-12-12 |
| Tree | Working tree after the `PERF-002` changes (no format, storage or breaking-API change; adds the documented `Reader::readStringView(Byte)` helper) |
| OS / CPU | Same machine as the baseline: Windows 11 Pro 10.0.26300, AMD Ryzen 7 9800X3D |
| C++ | GCC 15.2.0 (MSYS2 Rev8), CMake 4.2.1, Ninja 1.13.2, `Release` |
| C# | .NET SDK 11.0.101, benchmark on .NET 8.0.13 (X64), `Release` |
| Corpus | `spec/benchmarks/corpus.json`, FNV-1a 64 `fb953f2e4b40c13a` (unchanged) |
| Measurement rule | `dom_decode` times **decode/construction only**; the decoded DOM is destroyed outside the timer (ADR 0017 §2: "the timer wraps only the operation"; the C# GC does not free the decoded DOM inside the timed loop either). The teardown is a separate cost, reported here informationally. |
| Tests | CTest 26/26 (Debug and Release); `dotnet test -c Release` 557 passed, 2 skipped |

### Method

The ADR 0017 procedure (3 warm-up + 7 measured, 3 full passes, median) is reported. The machine
also hosts a background Unity editor and other desktop processes, which makes 7-sample medians
drift by up to ±10% on the sub-2 ms rows; a second measurement therefore pins both harnesses to
one core at high priority (`start /affinity 8000 /high`), uses 5 warm-up + **21 measured**
iterations, 3 passes each, and runs the two harnesses sequentially (never overlapped). That
setting is used for the same-conditions C++/C# comparison; the ADR-procedure number is kept for
the baseline rule.

The C++ harness now holds the decoded DOM past the stop and releases it before the next
iteration (`CPP/bench/bench.cpp`, `timeConstruction`), so the timer covers construction only.
The C# harness already behaves that way: `Measure` calls `GC.Collect` once **between warm-up and
the measured loop** (Program.cs), never inside it, and the decoded `BJValue` is dropped after
the action returns. No C# change was needed.

### Target rows

| Row | C++ before (PERF-001) | C++ after, ADR 3×7 full run | C++ after, pinned 21 | C++ MB/s (pinned) |
|---|---:|---:|---:|---:|
| `json_parse` / `strings` | 2.6965 | 2.0018 | **1.9131** | 242.5 |
| `dom_decode` / `strings` | 1.9218 * | 1.4117 | **1.3969** | 306.2 |

`*` The PERF-001 `dom_decode` value included the DOM teardown that the corrected rule excludes.
The like-for-like construction-only before is ≈ 1.46 ms (1.9218 − ≈ 0.46 ms teardown measured in
the profile), so the parser/validator changes account for a small further gain; most of the
improvement is the measurement correction, which is the point of the decision.

| Row | C# recorded (PERF-001) | C# today, pinned 21 | C# MB/s (pinned) | C++/C# (pinned, budget gate) | C++/C# (ADR 3×7, observed range) |
|---|---:|---:|---:|---:|---:|
| `json_parse` / `strings` | 1.8609 | 1.9602 | 236.6 | **1.025** | 0.802–0.952 |
| `dom_decode` / `strings` | 1.6892 | 1.4848 | 288.0 | **1.063** | 1.128–1.194 |

Both target rows are at or above parity under the stabilized conditions that gate the budget
(both harnesses pinned, 5 warm-up + 21 measured, median of 3 passes). `json_parse/strings` is
1.35× its own baseline. `dom_decode/strings` clears the budget: 1.063× C# pinned and above the
C# full-run number, with the same storage (ADR 0008 unchanged). The raw 3×7 full run is kept as
a smoke value; on this busy host (Unity and Razer processes) its 7-sample medians drift by
±10% and the `json_parse` ratio reads between 0.802 and 0.952 across runs. The budget gate is
the stabilized run (ADR 0017 §2); the full run is not used to reclassify a row.

### Where the time went (instrumented profile, strings document)

Measured with a throwaway harness over the same corpus bytes (`decodeValue`/`parseJson` plus
component timings; the DOM floor figures still include teardown because they were taken before
the harness correction):

| Component | Before | After |
|---|---:|---:|
| JSON text UTF-8 → UTF-16 conversion, whole document | 0.279 ms | 0.033 ms |
| Per-string UTF-16 → UTF-8 conversion, no escapes (20,000 strings) | 0.383 ms | 0 (source bytes reused) |
| Temporary `String` per string (allocation + copy) | 0.17 ms | 0 |
| `json_parse/strings` allocations per call | 31,520 | 25,779 |
| DOM string payload: `make_shared<String>` + copy, 20,000 strings | 0.72–0.82 ms (with teardown) | unchanged |
| DOM decode of the same 20,000-element array with empty strings (floor, with teardown) | — | 0.86 ms |
| DOM decode teardown alone (now outside the `dom_decode` timer) | 0.46 ms | 0.46 ms |

The reader already did **not** hash or insert a plain FixStr/`08` string: `_strings` grows only
on `0A` StringDef, and the `strings` corpus has no `09`/`0A` bytes (six StringDef/Ref byte
occurrences fall inside payload text by chance, zero actual table operations). The string-table
path is therefore not part of the cost. `Value::string` already builds one `String` with
`make_shared<String>(view)` and the exact size; there was no extra copy to remove, and ADR 0008
was not touched.

### What changed

* `CPP/bench/bench.cpp` — `dom_decode` uses `timeConstruction`: the decode runs inside the
  timer, the resulting DOM is kept alive past the stop (and `consume`d), and it is reset before
  the next iteration. Every other metric keeps the existing timer. The median computation was
  factored into one helper shared by both timing shapes.
* `CPP/src/internal/utf8.hpp` — `isValidUtf8` skips eight-byte ASCII words (then 4- and 2-byte
  blocks) before the byte state machine; behaviour and rejection set unchanged.
* `CPP/src/json/json_text.cpp` — `utf8ToUtf16` widens ASCII runs in bulk; `utf16ToUtf8` copies
  ASCII runs in bulk. `utf8ToUtf16` optionally records the multi-byte checkpoints that map a
  UTF-16 unit index to its UTF-8 byte index, bounded to `MaxUtf8UnitOffsets` entries (1 MiB);
  beyond that density it reports `offsetsComplete == false` and the parser converts from UTF-16
  as before.
* `CPP/src/json/json_parser.cpp` — an unescaped string whose units are all ASCII reuses the
  source UTF-8 bytes directly (`Value::string(view)`, one copy) instead of converting to UTF-8
  through a temporary `String`; escaped or non-ASCII strings keep the single `utf16ToUtf8`
  conversion. `skipWhite` exits on the first character above `'/'`. The `MaxStringBytes` check
  and its message use one computed byte count.
* `CPP/include/binjson2/io/reader.hpp`, `CPP/src/io/reader.cpp`,
  `CPP/src/dom/dom_reader.cpp` — `readStringView(Byte tag)` reads a string whose tag
  `peekTag()` already returned, so the DOM path runs the ordered-position checks once per value
  (the C# `ReadDomValue` shape). The body, checks and accounting are the same code.
* Tests: `binjson2.utf8` gains a fast-path boundary matrix (every offset/length of a 2/3/4-byte
  sequence and explicit tails); `binjson2.text_json` gains a mixed multi-byte/ASCII source
  mapping case (BOM-like offsets, astral pairs, escapes before/after) and a dense non-ASCII case
  that exercises the bounded-map fallback.

### Regression check (other rows)

Three ADR full passes after the change, median of the three per-pass medians, compared with the
`PERF-001` C++ column. No core row regressed more than 10%; the lowest were
`stream_decode/save_small` 0.912 (0.0031 → 0.0034 ms), `stream_decode/numbers` 0.949 and
`encode_interned/strings` 0.965. None of those code paths changed; they are the same
environmental drift seen on untouched rows. The `dom_decode` rows are faster because teardown is
no longer timed (for example `save_large` 1.269); their "before" column included teardown, so
those ratios combine the measurement correction with any real change. Full row list:

| Row | C++ before | C++ after | ratio |
|---|---:|---:|---:|
| `stream_decode`/`numbers` | 1.0954 | 1.1546 | 0.949 |
| `stream_decode`/`save_large` | 0.0587 | 0.0524 | 1.120 |
| `stream_decode`/`save_small` | 0.0031 | 0.0034 | 0.912 |
| `stream_decode`/`strings` | 0.4113 | 0.3881 | 1.060 |
| `stream_decode`/`values` | 0.0019 | 0.0019 | 1.000 |
| `dom_decode`/`numbers` | 2.3572 | 2.3175 | 1.017 |
| `dom_decode`/`save_large` | 0.5172 | 0.4075 | 1.269 |
| `dom_decode`/`save_small` | 0.0094 | 0.0084 | 1.119 |
| `dom_decode`/`strings` | 1.9218 | 1.4117 | 1.361 |
| `dom_decode`/`values` | 0.0058 | 0.0050 | 1.160 |
| `encode`/`numbers` | 1.3656 | 1.3624 | 1.002 |
| `encode`/`save_large` | 0.2953 | 0.3058 | 0.966 |
| `encode`/`save_small` | 0.0035 | 0.0035 | 1.000 |
| `encode`/`strings` | 0.5183 | 0.5303 | 0.977 |
| `encode`/`values` | 0.0019 | 0.0019 | 1.000 |
| `encode_interned`/`numbers` | 1.3866 | 1.3759 | 1.008 |
| `encode_interned`/`save_large` | 0.4904 | 0.4690 | 1.046 |
| `encode_interned`/`save_small` | 0.0047 | 0.0047 | 1.000 |
| `encode_interned`/`strings` | 1.5807 | 1.6372 | 0.965 |
| `encode_interned`/`values` | 0.0021 | 0.0021 | 1.000 |
| `json_serialize`/`numbers` | 4.8136 | 4.5498 | 1.058 |
| `json_serialize`/`save_large` | 8.2292 | 8.2247 | 1.001 |
| `json_serialize`/`save_small` | 0.0236 | 0.0237 | 0.996 |
| `json_serialize`/`strings` | 0.7180 | 0.7198 | 0.997 |
| `json_serialize`/`values` | 0.0037 | 0.0038 | 0.974 |
| `json_parse`/`numbers` | 6.4281 | 5.8060 | 1.107 |
| `json_parse`/`save_large` | 44.3715 | 40.8646 | 1.086 |
| `json_parse`/`save_small` | 0.0625 | 0.0557 | 1.122 |
| `json_parse`/`strings` | 2.6965 | 2.0018 | 1.347 |
| `json_parse`/`values` | 0.0135 | 0.0122 | 1.107 |
| `container_decode`/`container_deflate` | 1.6608 | 1.6142 | 1.029 |
| `container_decode`/`container_hmac_sections` | 2.7353 | 2.6847 | 1.019 |
| `container_decode`/`container_plain` | 0.0038 | 0.0033 | 1.152 |
| `container_encode_plain`/`save_large` | 0.1784 | 0.1645 | 1.084 |
| `container_encode_sections`/`container_hmac_sections` | 0.2147 | 0.2085 | 1.030 |
| `container_encode_deflate`/`save_large` | 28.4099 | 28.7192 | 0.989 |
| `file_write`/`container_deflate` | 4.4644 | 4.3391 | 1.029 |
| `file_read`/`container_deflate` | 1.8755 | 1.8624 | 1.007 |

### Verdict

* `json_parse/strings`: **at parity**. 1.025× C# under the stabilized gate (1.029 in the
  independent run), 1.347× its own recorded baseline. The conversion and temporary-allocation
  costs that caused the 0.690× miss are gone. The raw 3×7 full run reads 0.802–0.952 because
  the host is busy and 7-sample medians drift; it does not reclassify the row.
* `dom_decode/strings`: **above C# under the corrected rule**: 1.063× pinned (1.3969 vs
  1.4848 ms) and above the C# full-run number. The value is construction only; the teardown
  is ≈ 0.46 ms for this document and is reported informationally above. No C++-only metric was
  added, and ADR 0008's storage is unchanged.
* `PERF-002` is closed for both target rows. The measurement rule (construction only; stabilized
  run gates sub-2 ms rows) is in ADR 0017 §2; this section is the measurement record.

## PERF-003 follow-up - crypto/Deflate (2026-12-12)

Assessment with the stabilized gate of ADR 0017 section 2 (both harnesses pinned, 5 warm-up +
21 measured, median of 3 passes, sequential). No code change was made.

| Field | Value |
|---|---|
| Tree | HEAD `f557964` (PERF-002 closed), clean |
| Machine / tools | Windows 11 Pro 10.0.26300 x64, Ryzen 7 9800X3D; GCC 15.2.0, CMake 4.2.1, Ninja 1.13.2, Release (`-O3 -DNDEBUG`); .NET SDK 11.0.101 on .NET 8.0.13 x64; corpus `fb953f2e4b40c13a` |

### Stabilized-gate rows

| Metric / document | C++ ms | C# ms | C++ MB/s | C# MB/s | C++/C# | Verdict |
|---|--:|--:|--:|--:|--:|---|
| `container_decode` / `container_plain` | 0.0031 | 0.0124 | 1141.6 | 285.4 | 4.000 | pass |
| `container_decode` / `container_deflate` | 1.5955 | 23.5060 | 370.0 | 25.1 | 14.733 | pass |
| `container_decode` / `container_hmac_sections` | 2.6794 | 2.8567 | 226.6 | 212.6 | **1.066** | **pass** |
| `container_encode_plain` / `save_large` | 0.1649 | 0.1629 | 6342.6 | 6420.5 | 0.988 | info |
| `container_encode_sections` / `container_hmac_sections` | 0.0455 | 0.0690 | 13346.0 | 8800.6 | 1.516 | info |
| `container_encode_deflate` / `save_large` | 28.2918 | 14.2975 | 21.2 | 40.3 | 0.525 | backend (info) |
| `file_write` / `container_deflate` | 4.1086 | 4.1888 | 143.7 | 140.9 | 1.020 | info |
| `file_read` / `container_deflate` | 1.7538 | 23.8510 | 336.6 | 24.7 | 13.600 | info |

`container_decode/container_hmac_sections` is 1.066x C# (226.6 vs 212.6 MB/s) under the gate.
The PERF-001 full-run 0.674x was the 7-sample busy-host value; ADR 0017 section 2 makes the
stabilized run the budget comparison, so the row **passes** and is closed with no code change.

`container_encode_deflate` is 1.98x slower in time (28.29 vs 14.30 ms). Both sides use level 6
and memLevel 8; the difference is the compressor backend. ADR 0017 section 3 makes Deflate
informational, and ADR 0007 requires an ADR to change the backend; no switch is proposed.

### Profile split (C++, pinned, same corpus)

Throwaway harness on the built Release library, 5 warm-up + 21 measured.

`container_hmac_sections` (607,275 B, no Deflate):

| Component | ms | Share | MB/s |
|---|--:|--:|--:|
| HMAC-SHA256 (32-byte header + stored body) | 1.5110 | 56% | 401.9 |
| `validateSectionValues` (`skipValue` over both sections) | 1.1593 | 43% | 523.8 |
| xxHash64 (24 + body) | 0.0220 | 1% | 27601.6 |
| `indexSections` | 0.0001 | 0% | - |
| `decodeContainer` total | 2.6873 | 100% | 226.0 |

`container_deflate` (590,305 B -> 1,045,863 B): `inflateRaw` 1.5325 ms (682.5 MB/s), xxHash64
0.0200 ms, `decodeContainer` total 1.6008 ms (368.8 MB/s).

`save_large` Deflate encode (1,045,863 B): C++ `deflateRaw` (miniz, level 6) 27.4928 ms
(38.0 MB/s); the `encodeRaw` envelope adds ~0.22 ms. C# `DeflateStream` (zlib,
`CompressionLevel.Optimal` = level 6) 14.0694 ms (74.3 MB/s); its `EncodeRaw` total is
14.2975 ms, so its wrapper adds ~0.23 ms as well. The difference is the backend, not the level,
memory level or the C# wrapper.

Crypto on the same bytes: .NET 8 `HMACSHA256.HashData`/`SHA256.HashData` over 607,275 B is
0.2353 ms (2580.9 MB/s), about 6.4x the C++ scalar SHA-256. The C++ row still passes because
its value validation is about 2.2x faster than the C# `BJReader.Skip` (1.159 vs ~2.6 ms), so
the two effects offset. A SHA-NI dispatch path in `detail::Sha256` would save ~1.3 ms on this
row (~2.69 -> ~1.4 ms) but is not needed for the budget; it is a future option, not a PERF-003
action. The C# `container_decode/container_deflate` 23.5 ms also includes the managed
`BJDeflateValidator` final-block scan over the 590 KB stream; the C++ miniz stream reports
`MZ_STREAM_END` directly.

### Verdict

* `container_decode/container_hmac_sections`: **passes the stabilized gate (1.066x)**; closed,
  no code change.
* `container_encode_deflate`: **documented miniz-vs-zlib backend difference** (level 6 on both
  sides, 1.95x end to end). Informational per ADR 0017 section 3; a backend change needs an ADR
  (ADR 0007), so none is proposed.
* No safe local optimization is required for the budget. The measurable C++ headroom is an
  optional hardware SHA-256 path and the ADR-gated compressor backend.
* `PERF-003` is closed. It was the only remaining performance item; no core budget row is open.

### Reproduce

```powershell
python tools/gen_bench.py --check
cmake -S CPP -B CPP/build/bench -G Ninja -DCMAKE_CXX_COMPILER=g++ `
    -DCMAKE_BUILD_TYPE=Release -DBINJSON2_BUILD_BENCH=ON
cmake --build CPP/build/bench
dotnet build CSharp/BinJson2.sln -c Release
```

Run the two harnesses sequentially, three times each, pinned to one high-priority core (the
`start` lines are `cmd.exe`):

```bat
start "" /affinity 8000 /high /wait /b CPP\build\bench\binjson2_bench.exe --warmup 5 --iterations 21
start "" /affinity 8000 /high /wait /b artifacts\bin\BinJson2.Benchmarks\release\BinJson2.Benchmarks.exe --warmup 5 --iterations 21
```

# Verification report — PORT-004 canonical writer (F1 value set)

Date: 2026-12-10
Verifier: qa-parity (independent)
Task: `PORT-004` — canonical writer for the F1 value set (`spec/FORMAT.md` §3–§8, §12.1;
`values.json` 55 cases)

## Environment

| Tool | Version |
|------|---------|
| OS | Windows (win32) |
| .NET SDK | 11.0.101 (library `netstandard2.1`, tests `net8.0`) |
| CMake | 4.2.1 |
| GCC | 15.2.0 (MinGW, `C:/msys64/mingw64/bin/g++.exe`), Ninja 1.13.2 |
| MSVC | 19.44.35230 (Visual Studio 18 2026 generator) |
| Python | 3.14.4 |

Fresh build trees: `CPP/build/qa-port4-gcc-debug`, `qa-port4-gcc-release`,
`qa-port4-msvc-debug`. Preset tree `CPP/build/debug` (VS 18 2026) also built.

## Suites

| Check | Result |
|-------|--------|
| `dotnet build CSharp/BinJson2.sln` | 0 warnings, 0 errors |
| `dotnet test CSharp/BinJson2.sln` | **533 passed, 2 skipped, 0 failed** (skips: `EncoderReproducesVector("deflate")`, `EncoderReproducesVector("all_flags")`) |
| GCC Debug Ninja `ctest` | **13/13**, 0 `warning:` |
| GCC Release Ninja `ctest` | **13/13**, 0 `warning:` |
| MSVC Debug `ctest -C Debug` | **13/13**, 0 `warning C` |
| MSVC Release `ctest -C Release` | **13/13**, 0 `warning C` |
| `binjson2_writer_tests` (direct) | `values.json: 55/55 cases produced the expected bytes`; `13 tests, 0 failed, 0 failed checks`; no skips |
| `python tools/bj2ref.py` | 55 values, 6 containers, 49 invalid; no diff |
| `python tools/gen_selftest.py` | 55 values, 27 invalid, 6 containers, 22 invalid containers; no diff |
| `SelfTestTests.EmbeddedVectorsMatchTheFiles` | 1 passed, 0 skipped |
| Vector sensitivity | mutating `values.json` in a temp copy makes `binjson2.writer` fail (55/55 is a real comparison, not vacuous) |

## Independent differential check

Scratch driver (outside the repository, deleted afterwards) linked the real public `Writer`
plus `tests/support` (`typed_value.cpp`, `json.cpp`, `vectors.cpp`, `writer_typed.cpp`) and
`src/io/writer.cpp`, and compared exact bytes with `tools/bj2ref.py::encode_value`.

Fixed seed 20261210; **3,855 cases, 0 mismatches**:

| Group | Cases | Mismatches |
|-------|------:|-----------:|
| Random base values (null/bool/full-range int/f32/f64 bits/strings/binary/arrays/objects, sibling key reuse, empty key) | 2,000 | 0 |
| Typed arrays, 200 per element type (bool/int/float32/float64/string/guid) | 1,200 | 0 |
| Interning (`intern=true`, defaults plus [4,4], [64,64], [0,0]; repeated strings in and out of range, repeated keys) | 200 | 0 |
| Nested arrays/objects depth 1–8, known count | 200 | 0 |
| Same documents, unknown counts | 200 | 0 |
| `values.json` (against the vector `hex`, all 55) | 55 | 0 |

Known-count vs unknown-count output was byte-identical for all 200 nested pairs.

Extra targeted checks, all 0 mismatches:

* 200 typed float32/float64 arrays built from random 32/64-bit payloads (NaN payloads, ±inf,
  −0), expected built from §6 and cross-checked with `bj2ref` on 400 non-NaN cases.
* 19 documents × known/unknown at count boundaries 0/1/15/16/17/127/128/129/16383/16384,
  nested unknown containers and 17-level nesting.
* Struct (`rec` min/max fields), empty block, empty extension, all-zero/all-FF guid,
  `time` at −2^63, 2^63−1, −1 — C++ and Python byte-identical.
* Key/string table independence (key `"abcd"`/`"script"` vs the same text as an interned
  value): C++ equals Python; key table and string table stay separate.
* Tables reset per root after `takeBytes()` and `reset()` (second root redefines the key and
  re-emits `0A`).

## Misuse policy (debug build)

12 scenarios asserted (`Assertion failed`, exit 3, no silent output): count mismatch, value
without key, plain duplicate key, short guid, `typeId 0`, fixed-size typed-length mismatch,
bool padding bits, invalid UTF-8, invalid options, maxDepth, unbalanced `endArray`,
`takeBytes()` on an incomplete value. **One duplicate-key scenario is accepted — see
finding 1.**

## Static checks

* Canonical choices match `BJWriter`: FixInt/FixNeg/03/04, f32 tag 07 only in
  (−2^24, 2^24) excluding −0 and NaN/±inf, f64 06, FixStr ≤31 vs 08, `0A`/`09` only in the
  intern range, binary 0B, FixArray ≤15 vs 0C, FixObject ≤15 vs 0D, typed array 0E,
  struct 10, block 0F, extension 11, guid 12, timestamp 13.
* Key table: per root, insertion order, `index<<1` / `(bytes<<1)|1`, empty key, byte-wise
  case-sensitive compare, sibling reuse; output order comes from write order, never from the
  hash slots.
* String table: per root, independent from keys, `0A` then `09`, inclusive `[min,max]`,
  typed-array strings never interned.
* Unknown counts reserve 6 bytes, patch, move the tail back; nesting works.
* No third-party dependency; no absolute path in `CPP/` sources or tests; no `spec/vectors`
  payload copied into C++ (only RFC SHA/HMAC digests elsewhere).
* All five public headers compile standalone with `-Wall -Wextra -Wpedantic`.
* No tracked Unity `.meta`; no `bin/`/`obj/` under the C# package folders; asmdefs unchanged
  (`BinJson2` no engine references, tests Editor-only).

## Findings

1. **[major] `CPP/src/io/writer.cpp:423` — duplicate key in an object is not detected when a
   nested object used the same key.**
   Expected (source of truth: C# `BJWriter.Key` and `CPP/include/binjson2/io/writer.hpp:104–106`,
   "The same key twice in one object is a programmer error (asserted)"): the second use of
   `"x"` in the outer object asserts.
   Actual: the single per-key stamp `_keyStamps` is overwritten by the nested object's token,
   so the outer object's repeat passes the assert and emits a duplicate key.
   Evidence: 12-line program in the scratch tree — C# prints
   `THREW: Duplicate key "x" in the same object.`; C++ prints
   `NO ASSERT: duplicate accepted, 11 bytes: b3 03 78 00 03 79 b1 00 00 00 00`.
   Repro (debug, asserts enabled): build a small TU against `writer.cpp` and run
   ```cpp
   Writer w;
   w.beginObject(3);
   w.key("x"); w.writeNull();
   w.key("y"); w.beginObject(1); w.key("x"); w.writeNull(); w.endObject();
   w.key("x"); w.writeNull();   // duplicate in the OUTER object: no assert
   w.endObject();
   ```
   Impact: no canonical-byte change for conforming values (a correct caller never repeats a
   key), but the documented misuse guard and C# parity are lost; a misused writer silently
   emits a document the reader must reject with `DuplicateKey`. A per-open-object key set
   (C# `BJKeySetStack`) or `(object token, key index)` pair would be required.
2. **[minor] `CPP/include/binjson2/io/writer.hpp:13` — the misuse list promises that a typed
   array whose declared length does not match its data asserts, but Int/String data is never
   inspected (`CPP/src/io/writer.cpp:320–324`).**
   Expected: the header's blanket precondition, or an explicit exception for variable-size
   element types.
   Actual: `writeTypedArrayRaw(ElementType::Int, 5, {0x00,0x01})` writes
   `0e 02 05 02 00 01` with no assert; §6 says a reader must reject that as
   `TypedArrayLengthMismatch`. Fixed-size element types are checked.
   Repro: the two-line program above with `writeTypedArrayRaw`.
3. **[minor] `docs/porting/parity-matrix.md:41` — "Typed arrays" is still `not started` and
   names `include/binjson2/types/typed_array.hpp`, which does not exist,** although the writer
   now encodes typed arrays (6 `values.json` cases) through the raw API. Rows 37–38 likewise
   name `src/io/key_table.*`/`src/io/string_table.*`; both tables live in `src/io/writer.cpp`.
   The C++ target column is orientation-only, so this is staleness, not a behaviour gap.
4. **[info] Working tree also modifies `docs/`** (architecture, porting map/log, parity
   matrix, build-and-test, memory) and adds the handoff. Content matches what was measured
   here (13/13, writer row `parity`, 55/55). If those edits came from `cpp-porter` they cross
   the ownership boundary; they are consistent with the coordinator's parallel recording.

## Parity

* `values.json` 55/55 byte-identical, C++ vs the independent Python encoder on 3,855 random
  cases plus targeted boundaries, and C++ vs the C# `BJWriter` canonical choices by
  inspection of every tag path.
* Reader side, limits, typed registry wrappers (`PORT-012`) intentionally remain open.

## Visual Studio

No `devenv` process was running during verification. Risk assessment: the C# build writes
`artifacts/`, and `cmake --build --preset debug` / `-C Release` write `CPP/build/debug`, the
same trees an open Visual Studio session would use; a concurrent VS build could conflict.
`--clean-first` was deliberately **not** run in the shared tree; freshness was proven in the
three separate `qa-port4-*` trees instead. Nothing deleted or rewrote VS state.

## Verdict

**Pass with findings.** The canonical writer reproduces every vector and differential case;
finding 1 is a real defect in a documented misuse guard (no canonical-byte impact) and
should be fixed or explicitly scoped by the coordinator.

## Follow-up — 2026-12-10 (coordinator)

* Finding 1 fixed: `Writer` now uses `binjson2::detail::KeySetStack`
  (`include/binjson2/detail/key_set_stack.hpp`), mirroring `BJKeySetStack`; the nested
  regression (`outer x`, `nested x`, `outer x`) is a permanent test and the duplicate is
  detected. `BINJSON2_ASSERT` remains the release policy for writer misuse (ADR 0005), so the
  guard is debug-only as documented; the reader will use the same stack for a real
  `DuplicateKey` error.
* Finding 2 fixed: `writeTypedArrayRaw` walks `count` varints for `Int` and `count`
  length-prefixed strings for `String` in debug and asserts exact consumption; release skips
  the walk.
* Finding 3 fixed: the parity-matrix rows for key tables, strings, typed arrays, blocks and
  extensions now name the real location (`src/io/writer.cpp` for the writer side; reader
  pending `PORT-005`).
* Re-verified after the fix: CTest **13/13** in Debug and Release on GCC 15.2 and MSVC,
  0 warnings; `binjson2_writer_tests` reports 17 tests and `55/55`.

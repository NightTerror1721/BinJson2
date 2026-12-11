# Handoff — 2026-12-11 — Deflate backend (DOC-003)

## Task

`DOC-003` (Deflate backend ADR) and the raw-Deflate backend for `PORT-010`.

## Owner

`cpp-porter` (proposal and implementation), coordinator (review and approval).

## Status

`done`; ADR 0007 accepted by the coordinator on 2026-12-11.

## Changed

* `docs/decisions/0007-deflate-backend.md`, ADR index: vendored miniz 2.2.0, raw Deflate,
  non-canonical compressed bytes, bounded decode and the third-party warning/licence policy.
* `CPP/third_party/miniz/`: the official 2.2.0 release amalgamation (`miniz.c`, `miniz.h`),
  MIT `LICENSE`, provenance README with pinned SHA-256.
* `CPP/CMakeLists.txt`: C enabled for the vendored translation unit; private `binjson2_miniz`
  static target with archive/stdio/zlib-name surfaces disabled; linked PRIVATE to `binjson2`.
* `CPP/src/internal/deflate.hpp`, `deflate.cpp`: `CompressionLevel` (None/Fastest/Optimal/
  SmallestSize), `deflateRaw`, `inflateRaw` with the exact `DecompressionFailed` decision and
  body offset, empty-document edge and trailing-input policy.
* `CPP/tests/test_deflate.cpp`: 6 tests — levels/sizes round trips, Python-zlib known answers,
  corrupt/truncated/short/extra/zlib-wrapped failures, empty edges, the `deflate` and
  `all_flags` vector bodies, and the two `invalid.json` Deflate cases.
* `CPP/tests/CMakeLists.txt`, `CPP/README.md`: `binjson2.deflate`, fifteen targets.

## Verified

* C++ **15/15** in Debug and Release on GCC 15.2 (Ninja) and MSVC (VS 18 2026); the wrapper
  and first-party code are warning-clean (miniz uses its own upstream-default flags).
* `binjson2.deflate`: 6 tests, 0 failed. It inflates the `deflate` body and decodes the value,
  and inflates `all_flags` to its 45-byte section list matching every name/version/value while
  consuming the body exactly; `deflate_garbage`/`deflate_longer` fail at offset 32.
* Vendored hashes match ADR 0007 and the third-party README:
  `miniz.c 222E87F6…D0C0`, `miniz.h 29A084BA…1255`, `LICENSE 0115478D…6B3`.
* No miniz declaration appears in a public header; only `deflate.cpp` includes `<miniz.h>`.

## Parity

The compressed bytes are not canonical (spec/vectors/README.md; ADR 0007); the conformance
property is the decompressed document. `inflateRaw` mirrors `BJContainer.Inflate` for short,
extra, invalid and empty input and for trailing compressed bytes. `Auto` is an encoder policy:
the 10 % decision is measured on each encoder's own output, so a body near the boundary may
compress on one side and stay verbatim on the other; both decode identically. `Q-010` records
the optional spec sentence.

## Open questions

* `Q-010` (should FORMAT.md state the `Auto` policy), `Q-009` (validation-disabled invalid
  UTF-8), `Q-003` (DOM storage), `Q-005` (file-system seam), `Q-006` (Unity distribution),
  `Q-007` (CI/sanitizers; MinGW lacks `libubsan`/`libasan`), `Q-008` (benchmark corpus).

## Next

`PORT-010`: container header, lengths/hash/MAC order, sections, compression and the six
`containers.json` cases, then `QA-002c`.

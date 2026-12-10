# Porting guide

The C# implementation is complete and is the behavioural model for the C++23 port. It is
**not** a structural template: read the C# code to understand the required behaviour and
edge cases, then design the fastest clean C++ structure that preserves every feature and
proves it against the shared vectors ([ADR 0004](../decisions/0004-cpp-architecture.md)).

The C++ port may merge, split or rename modules, choose different data structures and expose
a different API. It may not lose a feature, change canonical bytes, weaken validation or
change error behaviour.

## Order

Implement bottom-up. Each layer needs vector-backed tests before the next layer uses it.

1. **Primitives** — varint, zigzag, UTF-8, hex, xxHash64, HMAC-SHA256.
2. **Writer and reader core** — the F1 value set: null, bool, integers, floats, strings,
   binary, arrays, objects, GUIDs, timestamps.
3. **Limits and errors** — same check order, same `LimitExceeded` boundary, same error
   codes.
4. **Key and string tables** — key order, duplicate handling, interning.
5. **DOM and text JSON** — type-preserving round trips.
6. **Containers** — header, checksum, MAC, Deflate, sections, verification order.
7. **Files** — atomic write, rotating backups, fallback read, `ReadAny`.
8. **Typed arrays and registered types** — layouts, blocks, extensions, converters.
9. **Diagnostics and legacy** — dump/stats, self-test, v1 import/export.
10. **Differential and fuzz harness** — random DOMs, both writers, cross-decode.

## Rules

* Read the relevant `spec/FORMAT.md` section first. Use C# only to resolve behavior the
  specification leaves implicit.
* Never invent a behavior to make C++ easier. If a C++ API cannot express a concept,
  document the idiomatic mapping in an ADR; the bytes and semantics stay the same.
* Add a vector for every new behavior, bug fix or boundary case. The vector is generated
  by `tools/bj2ref.py`, not by C# or C++.
* A C++ test must consume `spec/vectors/*.json`; do not paste expected bytes into test
  source.
* Keep the C++ reader's limit checks before allocation. Malformed lengths must not cause a
  large allocation.
* Use explicit little-endian loads/stores. Do not depend on host endianness, alignment or
  type punning.
* No third-party dependency without an ADR. Deflate is the expected exception.
* Compile with warnings enabled and run the tests under sanitizers where available.
* Performance is part of correctness: avoid unnecessary copies and allocations, prefer
  spans/views and flat containers, and do not add virtual dispatch or type erasure to the
  per-byte hot path without evidence.
* Measure before optimizing. A performance change must pass conformance first; never trade
  bytes, validation or a feature for speed.
* Do not translate the C# class tree mechanically. If a C# abstraction exists only because
  of .NET, replace it with the C++ design that preserves the contract.

## Conformance model

For each vector group:

| Vector file | C++ test must |
|-------------|----------------|
| `values.json` | Encode `value` with the given `options` and compare exact hex; decode `hex` and compare the value and type. |
| `containers.json` | Open `hex` (using `hmacKey` when present) and check kind, content version, flags and value/sections; encode and compare bytes, except decode-only `deflate` and `all_flags`. |
| `invalid.json` | Fail with the documented error code (and limit for `LimitExceeded`), for the documented root kind. |

Unless a vector says otherwise: use `Pack` limits, no registry, and the vector registry
when `registry: true`.

## Differential testing

Once both implementations can encode and decode, add a harness that:

1. generates random DOMs (or reuses the C# `RandomDom` cases);
2. encodes them with C# and C++;
3. compares canonical bytes and decoded values;
4. mutates bytes and compares accept/reject decisions, error codes and limits.

The harness must be deterministic: fixed seeds in CI, optional longer runs locally. It
compares behaviour, not internal structure.

## Performance

The C++ port is expected to be as fast and memory-efficient as practical. Build a benchmark
suite alongside the conformance runner and measure:

* encode/decode throughput for representative values and containers;
* allocations and peak memory for DOM and streaming paths;
* file I/O and fallback reads;
* registered types, blocks, typed arrays and JSON text.

Use the results to choose data structures, not to relax the format. A faster implementation
that fails a vector is not an improvement. See `PERF-001` and `PERF-002` in the backlog.

## Current state

See [`parity-matrix.md`](parity-matrix.md) for the live status and
[`../memory/porting-log.md`](../memory/porting-log.md) for the per-session progress.

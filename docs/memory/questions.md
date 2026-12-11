# Open questions and decisions

Every question has an owner and a next step. Resolved questions move to the "Resolved"
section with a link to the ADR or the commit/handoff that answered them.

## Open

| ID | Question | Owner | Impact | Next step |
|----|----------|-------|--------|-----------|
| Q-003 | Which storage representation should DOM nodes use (tagged value + arena vs `std::variant`)? | `cpp-porter` | DOM API and allocation pressure | Decide in the DOM module ADR; string/binary/number ownership is already fixed by ADR 0006 |
| Q-004 | Which Deflate implementation/backend? | `cpp-porter` | Container encode/decode; dependency policy | Resolved: ADR 0007 vendors miniz 2.2.0; compressed bytes are non-canonical |
| Q-005 | What is the C++ file-system seam for atomic writes, backups and fallback reads? | `cpp-porter` | `BJFile` parity and testability | Propose an interface/function table mirroring `IBJFileSystem`; add a memory implementation in tests |
| Q-006 | How is the C# library distributed to Unity: copy into `Assets` or local UPM package? | coordinator + user | Package root, tests inclusion, docs | Decide before adding a `package.json`; document in `docs/project/unity.md` |
| Q-007 | Which compilers/CI matrix and sanitizer policy? | `qa-parity` | Portability and verification claims | Propose GCC/Clang/MSVC minimum versions and a sanitizer job. Local MinGW GCC 15.2 lacks `libubsan`/`libasan`, so sanitizer jobs need MSVC or Clang |
| Q-008 | What benchmark corpus and performance budget define "as fast as possible"? | coordinator + `qa-parity` | Whether the C++ performance goal is verifiable | Propose workloads, metrics and regression thresholds for `PERF-001` |
| Q-009 | What is the logical value when UTF-8 validation is disabled and the bytes are invalid? | `spec-vectors` + `cpp-porter` | Accept/reject parity: C# replaces invalid sequences with U+FFFD and can see a duplicate key that C++ raw bytes accept | Decide whether the spec trusts the bytes (C++ raw view) or mandates U+FFFD normalization; add a vector/ADR if it must be normative |
| Q-010 | Should `FORMAT.md` say that the choice to compress (`Auto`) is an encoder policy that may differ across implementations? | `spec-vectors` | Byte-level divergence near the 10 % boundary; the decompressed document is identical | Add one sentence to §9.2 if considered normative; no code change |
| Q-011 | C# `BJContainer.Inflate` accepts a raw Deflate stream with no final block when its output equals the declared decoded length; C++ rejects it per §9.4.7 | `spec-vectors` + `csharp-keeper` | Accept/reject parity and a missing regression vector | Confirm the bug, add `deflate_no_final_block` to `invalid.json`, fix `Inflate`, re-run both suites; C++ already has the strict test |

## Resolved

| ID | Question | Answer | Record |
|----|----------|--------|--------|
| Q-000a | Where do the format spec and vectors live? | Repository root `spec/`, shared by both implementations | [ADR 0001](../decisions/0001-repository-layout.md), [ADR 0003](../decisions/0003-shared-spec-and-vectors.md) |
| Q-000b | Is C# or the spec authoritative? | Spec normative; C# behavioural reference where the spec is silent | [ADR 0002](../decisions/0002-csharp-is-the-reference.md) |
| Q-001 | Should the C++ API use exceptions, `std::expected`, or a hybrid? | `std::expected` at the boundary; sticky `Error` inside; programmer misuse is a debug assert plus a documented precondition, never a data error | [ADR 0005](../decisions/0005-cpp-error-model.md) |
| Q-002 | Compiled library, header-only, or a compiled core with inline helpers? | Compiled library `binjson2`; `Bytes` in, caller buffer or `ByteVector` out; `Byte = std::uint8_t` (landed as `PORT-000`) | [ADR 0006](../decisions/0006-cpp-api-and-ownership.md) |
| Q-004 | Which Deflate implementation/backend? | Vendored miniz 2.2.0; raw Deflate; compressed bytes are non-canonical; `Auto` is an encoder policy | [ADR 0007](../decisions/0007-deflate-backend.md) |

## How to ask

When you add a question, include:

* the exact file/line or spec section;
* the interpretations you see;
* the vector or test that is blocked;
* why the answer changes the implementation or the format.

That lets the coordinator decide once instead of reopening the same discussion in every
module.

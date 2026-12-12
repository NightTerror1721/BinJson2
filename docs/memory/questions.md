# Open questions and decisions

Every question has an owner and a next step. Resolved questions move to the "Resolved"
section with a link to the ADR or the commit/handoff that answered them.

## Open

| ID | Question | Owner | Impact | Next step |
|----|----------|-------|--------|-----------|
| Q-006 | How is the C# library distributed to Unity: copy into `Assets` or local UPM package? | coordinator + user | Package root, tests inclusion, docs | Decide before adding a `package.json`; document in `docs/project/unity.md` |
| Q-007 | Which compilers/CI matrix and sanitizer policy? | `qa-parity` | Portability and verification claims | Propose GCC/Clang/MSVC minimum versions and a sanitizer job. Local MinGW GCC 15.2 lacks `libubsan`/`libasan`, so sanitizer jobs need MSVC or Clang |
| Q-008 | What benchmark corpus and performance budget define "as fast as possible"? | Shared generated 8-document corpus, Release C++/C# harnesses, median-of-3 passes; C++ ≥ C# ±5% on core metrics and no >10% baseline regression; first baseline recorded | [ADR 0017](../decisions/0017-benchmarks.md), `docs/project/benchmarks.md` |
| Q-009 | What is the logical value when UTF-8 validation is disabled and the bytes are invalid? | `spec-vectors` + `cpp-porter` | Accept/reject parity: C# replaces invalid sequences with U+FFFD and can see a duplicate key that C++ raw bytes accept | Decide whether the spec trusts the bytes (C++ raw view) or mandates U+FFFD normalization; add a vector/ADR if it must be normative |
| Q-010 | Should `FORMAT.md` say that the choice to compress (`Auto`) is an encoder policy that may differ across implementations? | `spec-vectors` | Byte-level divergence near the 10 % boundary; the decompressed document is identical | Add one sentence to §9.2 if considered normative; no code change |
| Q-012 | How much of the .NET `DateTime` convenience surface should the C++ DOM offer (`fromDateTime`/`asDateTime`, range check)? | coordinator + `cpp-porter` | Public API completeness (AGENTS.md §1) vs C++ having no `DateTime`; the logical value is the spec §8 `Int64` timestamp | Decide in `PORT-012b`: a `std::chrono` adapter plus the .NET year 1..9999 range check, or record an explicit not-ported decision |
| Q-013 | Which `$time` text forms are normative? C# uses culture-invariant `DateTime.TryParse` (month names, several layouts, Unicode whitespace); C++ accepts a documented ISO subset (1..9 fraction digits rounded to ticks, 2-digit time fields, offsets ≤14:00, ASCII surrounding whitespace, and a UTC instant outside years 1..9999 is rejected instead of .NET's underflow wrap). | `spec-vectors` | Reader acceptance parity for hand-written JSON; the writer output is inside the subset | Add the accepted/rejected grammar to §13 or a vector; F1-F6 (fraction rounding, field digits, offset range, GUID X/B/P) match C#, F7/F8 plus the year-1 underflow remain the documented narrower subset |


## Resolved

| ID | Question | Answer | Record |
|----|----------|--------|--------|
| Q-000a | Where do the format spec and vectors live? | Repository root `spec/`, shared by both implementations | [ADR 0001](../decisions/0001-repository-layout.md), [ADR 0003](../decisions/0003-shared-spec-and-vectors.md) |
| Q-000b | Is C# or the spec authoritative? | Spec normative; C# behavioural reference where the spec is silent | [ADR 0002](../decisions/0002-csharp-is-the-reference.md) |
| Q-001 | Should the C++ API use exceptions, `std::expected`, or a hybrid? | `std::expected` at the boundary; sticky `Error` inside; programmer misuse is a debug assert plus a documented precondition, never a data error | [ADR 0005](../decisions/0005-cpp-error-model.md) |
| Q-002 | Compiled library, header-only, or a compiled core with inline helpers? | Compiled library `binjson2`; `Bytes` in, caller buffer or `ByteVector` out; `Byte = std::uint8_t` (landed as `PORT-000`) | [ADR 0006](../decisions/0006-cpp-api-and-ownership.md) |
| Q-004 | Which Deflate implementation/backend? | Vendored miniz 2.2.0; raw Deflate; compressed bytes are non-canonical; `Auto` is an encoder policy | [ADR 0007](../decisions/0007-deflate-backend.md) |
| Q-003 | Which storage representation should DOM nodes use? | Tagged 32-byte `Value` with shared mutable `Array`/`Object` and immutable payloads; C# aliasing/freeze/equality semantics preserved | [ADR 0008](../decisions/0008-dom-storage.md) |
| Q-012 | How much of the .NET `DateTime` convenience surface should the C++ DOM offer? | `TimePoint = std::chrono::sys_time<std::chrono::milliseconds>` is the canonical full-range adapter; `fromSystemClock`/`asSystemClock` are explicit convenience for the native clock; `asTimePoint` reports `NumberOutOfRange` outside the .NET range | [ADR 0010](../decisions/0010-typed-conversion.md) |
| Q-005 | What is the C++ file-system seam for atomic writes, backups and fallback reads? | Injectable `const FileSystem*` seam (`std::filesystem::path`, positional `readAt`), `FileError` for I/O and `Error` for data, `FileDocument` owns the buffer, atomic `tmp`/flush/verify/replace with backups and a memory implementation for the interruption matrix | [ADR 0011](../decisions/0011-file-system-seam.md) |
| Q-011 | C# `BJContainer.Inflate` accepted a raw Deflate stream with no final block | Confirmed and fixed: `BJDeflateValidator` scans for `BFINAL=1`; `deflate_no_final_block` vector added; C# and C++ both reject it | `spec/vectors/invalid.json`, `BJDeflateValidator.cs`, `DeflateValidationTests.cs` |

## How to ask

When you add a question, include:

* the exact file/line or spec section;
* the interpretations you see;
* the vector or test that is blocked;
* why the answer changes the implementation or the format.

That lets the coordinator decide once instead of reopening the same discussion in every
module.

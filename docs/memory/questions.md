# Open questions and decisions

Every question has an owner and a next step. Resolved questions move to the "Resolved"
section with a link to the ADR or the commit/handoff that answered them.

## Open

| ID | Question | Owner | Impact | Next step |
|----|----------|-------|--------|-----------|
| Q-006 | How is the C# library distributed to Unity: copy into `Assets` or local UPM package? | coordinator + user | Package root, tests inclusion, docs | Decide before adding a `package.json`; document in `docs/project/unity.md` |
| Q-007 | Which compilers/CI matrix and sanitizer policy? | `qa-parity` | Portability and verification claims | ADR 0018 + `.github/workflows/{ci,perf}.yml` prepared; first GitHub run pending (GCC 14/Clang 18/MSVC 2022, ASan+UBSan, generators) |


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
| Q-008 | What benchmark corpus and performance budget define "as fast as possible"? | Shared generated 8-document corpus, Release C++/C# harnesses, stabilized median-of-3 passes; C++ >= C# +/-5% on core metrics and no >10% baseline regression; first baseline recorded | [ADR 0017](../decisions/0017-benchmarks.md), `docs/project/benchmarks.md` |
| Q-009 | What is the logical value when UTF-8 validation is disabled and the bytes are invalid? | The caller promises valid UTF-8; invalid bytes are outside the conforming-input contract and implementation-defined (C# lenient U+FFFD vs C++ raw bytes), not a spec-fixed error | [`spec/FORMAT.md` §10](../../spec/FORMAT.md) |
| Q-010 | Should the spec say that `Auto` compression is an encoder policy? | Yes: compression is an encoder choice; readers accept stored/compressed and the decoded body is identical | [`spec/FORMAT.md` §9.2.1](../../spec/FORMAT.md), [ADR 0007](../decisions/0007-deflate-backend.md) |
| Q-013 | Which `$time` text forms are normative? | Readers MUST accept the documented ISO subset (and MAY accept more); the writer emits only the subset; fractions round to ticks then floor to ms | [`spec/FORMAT.md` §13](../../spec/FORMAT.md), [ADR 0009](../decisions/0009-text-json-api.md) |
| Q-011 | C# `BJContainer.Inflate` accepted a raw Deflate stream with no final block | Confirmed and fixed: `BJDeflateValidator` scans for `BFINAL=1`; `deflate_no_final_block` vector added; C# and C++ both reject it | `spec/vectors/invalid.json`, `BJDeflateValidator.cs`, `DeflateValidationTests.cs` |

## How to ask

When you add a question, include:

* the exact file/line or spec section;
* the interpretations you see;
* the vector or test that is blocked;
* why the answer changes the implementation or the format.

That lets the coordinator decide once instead of reopening the same discussion in every
module.

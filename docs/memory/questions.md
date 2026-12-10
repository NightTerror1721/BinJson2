# Open questions and decisions

Every question has an owner and a next step. Resolved questions move to the "Resolved"
section with a link to the ADR or the commit/handoff that answered them.

## Open

| ID | Question | Owner | Impact | Next step |
|----|----------|-------|--------|-----------|
| Q-001 | Should the C++ API use exceptions, `std::expected`, or a hybrid? | `cpp-porter` + coordinator | Every reader/writer signature; error code/limit reporting | Propose ADR 0004 with examples for one reader path and one writer path |
| Q-002 | Compiled library, header-only, or a compiled core with inline helpers? | `cpp-porter` | Public headers, build, ABI | Propose ADR 0005; keep the current CMake target if undecided |
| Q-003 | How should DOM values, strings and binary payloads own memory? | `cpp-porter` | DOM API, move/copy semantics, interning | Compare a small `std::variant` tree with a handle/arena design; include a binary payload case |
| Q-004 | Which Deflate implementation/backend? | `cpp-porter` | Container encode/decode; dependency policy | Evaluate standard-library-only options vs zlib/miniz; record the decode-only vector policy |
| Q-005 | What is the C++ file-system seam for atomic writes, backups and fallback reads? | `cpp-porter` | `BJFile` parity and testability | Propose an interface/function table mirroring `IBJFileSystem`; add a memory implementation in tests |
| Q-006 | How is the C# library distributed to Unity: copy into `Assets` or local UPM package? | coordinator + user | Package root, tests inclusion, docs | Decide before adding a `package.json`; document in `docs/project/unity.md` |
| Q-007 | Which compilers/CI matrix and sanitizer policy? | `qa-parity` | Portability and verification claims | Propose GCC/Clang/MSVC minimum versions and a sanitizer job; record in ADR |
| Q-008 | What benchmark corpus and performance budget define "as fast as possible"? | coordinator + `qa-parity` | Whether the C++ performance goal is verifiable | Propose workloads, metrics and regression thresholds for `PERF-001` |

## Resolved

| ID | Question | Answer | Record |
|----|----------|--------|--------|
| Q-000 | Where do the format spec and vectors live? | Repository root `spec/`, shared by both implementations | [ADR 0001](../decisions/0001-repository-layout.md), [ADR 0003](../decisions/0003-shared-spec-and-vectors.md) |
| Q-000 | Is C# or the spec authoritative? | Spec normative; C# behavioural reference where the spec is silent | [ADR 0002](../decisions/0002-csharp-is-the-reference.md) |

## How to ask

When you add a question, include:

* the exact file/line or spec section;
* the interpretations you see;
* the vector or test that is blocked;
* why the answer changes the implementation or the format.

That lets the coordinator decide once instead of reopening the same discussion in every
module.

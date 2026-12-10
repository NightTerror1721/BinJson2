# 0001 — Repository layout: shared spec, C# solution, sibling tests

* Status: accepted
* Date: 2026-12-10
* Owners: coordinator
* Affects: repository layout, C# build, Unity packaging, tooling

## Context

The original repository had two separate C# trees:

* `CSharp/BinJson2/` — the Unity package: `Runtime/`, `Tests/`, `Docs/`, asmdefs and
  `.meta` files;
* `CSharp/BinJson2~/` — a folder ignored by Unity, holding the `.csproj` files, the
  reference Python tools and a README.

The `~` suffix was necessary because Unity ignores it and because building inside the
package would put `bin/`/`obj/` where Unity compiles every `.cs` below the asmdef. The
result was hard to read: the tests were inside the library, the build projects were in a
separate "tilde" project, and the format specification and vectors were owned by C# even
though a C++ port must consume them too.

## Decision

1. The format material moves to the repository root:
   * `spec/FORMAT.md`, `spec/baseline.md`, `spec/vectors/`;
   * shared tools move to `tools/` (`bj2ref.py`, `gen_selftest.py`, `xxh64.py`).
2. The C# side becomes one solution at `CSharp/BinJson2.sln`:
   * library project `CSharp/BinJson2/` (sources, asmdef, csproj, README);
   * sibling test project `CSharp/BinJson2.Tests/` (tests, asmdef, csproj).
3. The `.csproj` files live next to their sources. `CSharp/Directory.Build.props` redirects
   `bin/` and `obj/` to the repository-level `artifacts/`, outside the Unity package
   folders.
4. Unity `.meta` files are not tracked in this repository. Unity generates them when the
   folders are imported into a project.
5. The now-empty `CSharp/BinJson2~` wrapper is removed.
6. `CPP/` gets its own CMake project and a buildable version skeleton; it consumes
   `spec/` from the root.

## Consequences

* Tests are a sibling assembly. To run them in Unity, copy both `BinJson2` and
  `BinJson2.Tests` into `Assets`.
* The library package no longer contains `Docs/` or `Tests/`; it is smaller and independent.
* The repository no longer carries Unity `.meta` files; a consumer project generates its
  own on import.
* `dotnet build/test` works from `CSharp/` or from a solution path, with output in
  `artifacts/`.
* Documentation links inside the C# README use `../../spec/`; the C++ README uses
  `../spec/`.
* The reference tools are no longer C#-owned.
* Building inside the package folder no longer creates Unity-visible generated sources.
* Historical C# docs (F5/F6 game-side phases) remain in the library README as context, but
  are not part of the library.

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| Keep `CSharp/BinJson2~` as the build wrapper | It keeps two apparent projects, hides the shared tools and makes the C++ port a second consumer of a C#-owned spec. |
| Use `src/` + `tests/` at the CSharp root | Cleaner for .NET, but the library folder is also a Unity package root with an asmdef; a `src/` wrapper adds a path level without removing the Unity constraint. |
| Put tests inside the package but in a separate asmdef | That is the old layout; the user asked to separate the projects and the package should stay minimal. |
| Duplicate a Unity package under `unity/` | Two copies of the sources drift; the single source must be compiled by both Unity and the SDK. |
| Leave `bin/`/`obj/` inside the package | Unity compiles generated `.cs` under the asmdef; duplicate types and build errors follow. |

## Verification

* `dotnet test CSharp/BinJson2.sln` passes.
* `ctest` passes in the C++ skeleton.
* `CSharp/BinJson2/BinJson2.asmdef` is unchanged and independent.
* `CSharp/BinJson2.Tests/BinJson2.Tests.asmdef` still references `BinJson2`.
* No `.meta` files are tracked anywhere in the repository.
* `artifacts/` contains the .NET output; no `bin/`/`obj/` exists inside a package folder.

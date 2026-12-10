# Using the C# library from Unity

The C# project is designed to work both as a normal .NET Standard 2.1 library and as a
Unity assembly.

## Requirements

* Unity 2021.3 or newer (the library uses C# 9 language features).
* No packages, no engine APIs, no unsafe code.

`CSharp/BinJson2/BinJson2.asmdef` has:

* no references;
* `noEngineReferences: true`;
* `autoReferenced: true`.

That makes the library independent of Unity and usable from any assembly.

## Installation

### Copy into Assets

Copy the whole `CSharp/BinJson2` folder into the project's `Assets` folder.

To run the NUnit tests in the Unity Test Runner, also copy the `CSharp/BinJson2.Tests`
folder into `Assets`. Its asmdef is Editor-only (`includePlatforms: ["Editor"]`) and
references `BinJson2`.

This repository does not track Unity `.meta` files. Unity generates them on import. If a
consuming project needs stable GUIDs across machines, keep the generated `.meta` files in
that project or in its own package repository.

### Local package

If you install the folder as a local UPM package, the package root is `CSharp/BinJson2`.
The test project is a sibling and is not part of that package; copy it separately if you
want the Unity Test Runner tests.

## Generated output and Unity

Unity compiles every `.cs` file below an asmdef folder. A normal `dotnet build` would create
`bin/` and `obj/` inside the package, and Unity would compile the generated `obj` sources
again. To prevent that, `CSharp/Directory.Build.props` redirects both paths to the
repository-level `artifacts/` folder.

If you copy the package away from this repository, do not copy `bin/` or `obj/`; they
should not exist in the first place.

## Unity `.meta` files

Unity uses the GUID in each `.meta` file, but this repository intentionally does not track
them. When the package is imported, Unity generates a fresh set. Do not add `.meta` files
to a commit.

If GUID stability matters for a consuming Unity project, keep those generated files in that
project or publish the package from a dedicated Unity package repository. `spec/`, `tools/`,
`docs/` and `CPP/` are not Unity assets and should never contain `.meta` files.

## What stays outside Unity

The game-side integrations from the original project are not part of this repository:

* game-specific type registries (Unity vectors, quaternions, colours);
* the old `BJsonValue` bridge;
* save/level container kinds and content versions;
* editor windows and batch conversion tools.

Those are consumers of the library. Keep `BinJson2` engine-independent; register engine
types from the application with `BJTypeRegistry`.

# BinJson2

[![CI](https://github.com/NightTerror1721/BinJson2/actions/workflows/ci.yml/badge.svg)](https://github.com/NightTerror1721/BinJson2/actions/workflows/ci.yml)

BinJson2 is a compact, validated, self-describing binary format for the JSON data model,
plus the libraries needed to read and write it.

The repository contains two implementations that must stay behaviourally identical:

* **C#** — the original, completed reference implementation, usable from Unity
  (`CSharp/BinJson2`).
* **C++23** — a modern port of the same library (`CPP/`), checked against the same
  specification and conformance vectors.

The format specification and the test vectors are language-independent and live outside
both implementations, so neither one can silently redefine the format.

## Repository map

| Path | Purpose |
|------|---------|
| `spec/FORMAT.md` | Normative format specification |
| `spec/vectors/` | Conformance vectors every implementation must pass |
| `spec/baseline.md` | Measurements of the legacy BinJson used as the starting point |
| `CSharp/` | C# reference implementation, solution and tests |
| `CPP/` | C++23 port (currently a buildable skeleton) |
| `tools/` | Reference encoder and generated-file tools (Python, standard library only) |
| `docs/` | Project documentation, architecture, decisions and agent memory |
| `AGENTS.md` | Rules and workflow for the coordinator and subagents |

## Status

* **C#**: the library is complete through phase F4 (core, DOM, JSON text, containers,
  files, typed arrays and registered types) and its NUnit suite passes
  (`556 passed, 2 intentionally skipped`).
* **C++23**: build skeleton, common types and coding standard in place; the port starts at
  the format primitives and the conformance runner.
* **Format**: `spec/FORMAT.md` is the source of truth. C# is the behavioural reference
  where the specification is silent.

## Quick start

C#:

```powershell
cd CSharp
dotnet build BinJson2.sln
dotnet test BinJson2.sln
```

C++:

```powershell
cmake -S CPP -B CPP/build -DCMAKE_BUILD_TYPE=Debug
cmake --build CPP/build --config Debug
ctest --test-dir CPP/build -C Debug --output-on-failure
```

Regenerate the shared vectors and the embedded C# copy (only after changing the
generator or the format):

```powershell
python tools/bj2ref.py
python tools/gen_selftest.py
```

## Agents

The repository is set up for a coordinator and five specialist subagents
(`.opencode/agents/`):

| Agent | Role |
|-------|------|
| `coordinator` | Plan, task IDs, delegation, integration and final review |
| `csharp-keeper` | C# library, tests and Unity compatibility |
| `cpp-porter` | C++23 port and C++ tests |
| `spec-vectors` | Format specification, independent generator and vectors |
| `qa-parity` | Independent build/test/parity verification |
| `docs-memory` | Documentation, ADRs, glossary and memory |

`opencode.json` selects `coordinator` as the default agent. Each agent reads the same
[`AGENTS.md`](AGENTS.md) contract before acting; the ownership and escalation tables are in
section 5 of that file.

## Start here

1. [`AGENTS.md`](AGENTS.md) — who owns what, source-of-truth order, task workflow.
2. [`docs/README.md`](docs/README.md) — documentation index.
3. [`docs/memory/status.md`](docs/memory/status.md) — current state and next actions.
4. [`spec/FORMAT.md`](spec/FORMAT.md) — the format itself.

## License

MIT. See [`LICENSE`](LICENSE).

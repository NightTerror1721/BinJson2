# BinJson 2 — C++23 port

This folder will contain the modern C++23 implementation of BinJson 2. It is a port of
the completed C# reference implementation, checked against the language-independent
specification and vectors in [`../spec/`](../spec/).

The current tree is a buildable skeleton: library target, common type aliases in
`include/binjson2/core/types.hpp`, version header and two CTest tests. The format
implementation is added module by module. C++ is behaviourally equivalent to the C#
reference, not structurally identical: it chooses its own modules, data structures and API
to be as fast and memory-efficient as practical, without losing a feature or changing the
format. See:

* [`../spec/FORMAT.md`](../spec/FORMAT.md) — normative format.
* [`../docs/architecture/cpp.md`](../docs/architecture/cpp.md) — planned module layout.
* [`../docs/architecture/cpp-style.md`](../docs/architecture/cpp-style.md) — naming, class
  design, SOLID, Clean Code and the common types header.
* [`../docs/porting/parity-matrix.md`](../docs/porting/parity-matrix.md) — what is ported.
* [`../AGENTS.md`](../AGENTS.md) — ownership and workflow.

## Build and test

```powershell
cmake -S CPP -B CPP/build -DCMAKE_BUILD_TYPE=Debug
cmake --build CPP/build --config Debug
ctest --test-dir CPP/build -C Debug --output-on-failure
```

Or, with CMake presets:

```powershell
cd CPP
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

C++23 is required. The port must not depend on the C# code at run time; C# is a behavioural
model and conformance oracle, not a linked library and not a required source layout.
Performance is a first-class goal: conformance first, then measure and optimize the C++ hot
paths.

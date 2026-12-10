# Porting log

Chronological progress of the C++ port. The feature-level status is in
[`../porting/parity-matrix.md`](../porting/parity-matrix.md); this file records what each
session actually did.

## 2026-12-10 — foundation

**Outcome:** C++ project skeleton builds; no format module ported yet.

| Module | C# source | C++ target | Status | Notes |
|--------|-----------|------------|--------|-------|
| Build/version | `BinJson2.csproj` | `CPP/CMakeLists.txt`, `version.hpp` | done | CMake + CTest; 2/2 tests |
| Common types | n/a | `include/binjson2/core/types.hpp` | done | `Byte`, spans, `Size`, `Offset`, fixed-width aliases; `binjson2.types` |
| Varint/zigzag | `BJVarint.cs` | `src/internal/varint.*` | not started | First target after the API/error ADRs |
| UTF-8/hex/buffers | `Internal/` | `src/internal/` | not started | |
| xxHash64 | `XxHash64.cs` | `src/internal/xxhash64.*` | not started | Cross-check with `tools/xxh64.py` |
| HMAC/Deflate | `BJHmac.cs`, container | `src/internal/hmac.*`, `src/container/` | not started | Deflate backend undecided (Q-004) |
| Writer/reader core | `Writing/`, `Reading/` | `include/binjson2/io/` | not started | Depends on error model (Q-001) |
| DOM/JSON | `Dom/`, `Json/` | `include/binjson2/dom/`, `json/` | not started | |
| Container/files | `Container/`, `Files/` | `include/binjson2/container/`, `files/` | not started | |
| Types | `Types/`, `Conversion/` | `include/binjson2/types/` | not started | |
| Diagnostics/legacy | `Diagnostics/`, `Legacy/` | `include/binjson2/diagnostics/`, `legacy/` | not started | |

**Next:** ADR 0004 is the architecture principle (behavioural parity, independent C++
design). Then ADR 0005 (error model), ADR 0006 (API shape), `PORT-001` (varint/zigzag) and
`QA-001` (test JSON reader).

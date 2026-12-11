# 0007 — Deflate backend: vendored miniz 2.2.0

* Status: accepted
* Date: 2026-12-11
* Approved: 2026-12-11 (coordinator)
* Owners: cpp-porter (proposal), coordinator (approval)
* Affects: build, C++ implementation, third-party dependency

## Context

The container stores its body either verbatim or as **raw Deflate** (RFC 1951: bit stream,
no zlib header and no Adler-32 footer). `spec/FORMAT.md`:

* §9.1 — flag bit 0 `Deflate` means "the stored body is raw Deflate of the decoded body"; §9.2
  — the stored body is exactly *stored body length* bytes; without `Deflate` both lengths are
  equal.
* §9.4 step 7 — decompression is **bounded to the declared decoded length**; producing more
  bytes, fewer bytes, or invalid Deflate is `DecompressionFailed`.
* §9.1/§9.4 make `stored` and `decoded` independent fields only for a compressed body, and
  the `DecodedBytes` limit checks both before anything is decompressed or allocated.

The C# reference (`BJContainer`) defines the behaviour the port must match:

* The writer wraps `System.IO.Compression.DeflateStream` around the output buffer with
  `CompressionLevel` = `Optimal`, `Fastest`, `NoCompression` or `SmallestSize`. The framework
  implementation uses raw Deflate (window bits `-15`), and these correspond to the zlib-lineage
  Deflate levels 6, 1, 0 and 9.
* `BJCompression` is `None`, `Deflate` or `Auto`. `Auto` compresses only when the decoded body
  is larger than `BJEncodeOptions.AutoMinBytes` (4096) and keeps the compressed body only when
  `compressedLength <= decoded - decoded / 10`, i.e. when it saves at least 10 %. Otherwise the
  body is stored verbatim.
* The reader reads exactly *decoded* bytes, then probes one extra output byte: fewer bytes,
  more bytes, and invalid data are all `DecompressionFailed` at the body offset (32 or 64).
  Trailing compressed bytes after the final block are ignored, because `DeflateStream` stops
  reading at the end of the Deflate stream.

The shared vectors `deflate` and `all_flags` are **decode-only**: `tools/bj2ref.py`
(`deflate_raw`) compresses with Python `zlib.compressobj(9, zlib.DEFLATED, -15)`, so the
compressed bytes are one particular compressor's output. The conformance property is that the
stored body inflates to exactly the declared decoded length and that the decompressed document
equals the vector (AGENTS.md: decode-only vectors may differ in compressed bytes, never in the
decompressed document).

The C++ port has no compression yet and cannot take a dependency without an ADR. Requirements:
C++23, MSVC and GCC, warning-clean first-party code, no network at build time, untrusted input
must never drive an unbounded allocation, and no feature loss (the writer must really compress;
stored-only output would make `Auto` always fall back and grow every `Deflate` file).

## Decision

Vendor **miniz 2.2.0** as the single dependency of the C++ port, under
`CPP/third_party/miniz/`, and wrap it in a tiny internal backend.

### Vendored files

The official release archive is the vendored artifact:
`https://github.com/richgel999/miniz/releases/download/2.2.0/miniz-2.2.0.zip`
(tag `2.2.0`, header reports `MZ_VERSION "10.2.0"`, MIT license).

| File | SHA-256 |
|------|---------|
| `miniz.c` | `222E87F608D26206EA9F2FDD08FB3B166F7711EC066BFDA2CF4B87BB8A84D0C0` |
| `miniz.h` | `29A084BA8827330BADADBD9AFE437489C4635C2E1567D472DE9A223A7B7F1255` |
| `LICENSE` | `0115478D567121238CF6CC1C0C361926CF07A49D9E4C9E66DA97FAC6A01646B3` |

`CPP/third_party/miniz/README.md` repeats the source, hashes, defines and the update rule.
The release amalgamation is required: the files at the GitHub tag `2.2.0`
(`.../2.2.0/miniz.c`, `.../2.2.0/miniz.h`) are the modular sources, `miniz.h` includes the
CMake-generated `miniz_export.h` that the tag does not ship, and `miniz.c` calls `tdefl`,
`tinfl` and `mz_zip` symbols defined in other files. Only the release pair is the promised
"one `.c` + one `.h`" library.

### Build

* `CMakeLists.txt` enables `C` (the library itself stays C++23) and builds
  `CPP/third_party/miniz/miniz.c` as the private static target `binjson2_miniz` with
  `MINIZ_NO_ARCHIVE_APIS`, `MINIZ_NO_STDIO`, `MINIZ_NO_ZLIB_COMPATIBLE_NAMES`, and
  `C_STANDARD 99`, `C_EXTENSIONS OFF`.
* `binjson2` links it `PRIVATE`, so neither the miniz headers nor their include directory
  reach a consumer; no public header may include miniz.
* Vendored code is built with its own upstream-default flags; `binjson2_warnings` is not
  applied to it. It is never edited to satisfy the project warning policy, and its warnings
  are never silenced in first-party code.

### Wrapper (`CPP/src/internal/deflate.hpp` / `.cpp`, `binjson2::detail`)

* `enum class CompressionLevel : UInt8 { None = 0, Fastest = 1, Optimal = 6, SmallestSize = 9 };`
  — the enumerators are the zlib/miniz levels, so they are passed through.
* `ByteVector deflateRaw(Bytes input, CompressionLevel level)` — raw Deflate
  (`-MZ_DEFAULT_WINDOW_BITS`, memLevel 8, default strategy); output buffer sized with
  `mz_deflateBound` and grown only if that bound were ever insufficient, never truncated.
  Level and size (`< 4 GiB`; the container caps a body at 2 GiB) are preconditions; allocation
  failure may throw `std::bad_alloc`.
* `Result<ByteVector> inflateRaw(Bytes input, Size decodedLength, Int64 bodyOffset)` — raw
  Deflate only; allocates at most `decodedLength + 1` bytes because the caller has already
  checked the declared length against the `DecodedBytes` limit. Invalid data, fewer bytes and
  more bytes than declared are `ErrorCode::DecompressionFailed` at `bodyOffset` with path
  `$`. Empty input with a zero decoded length is the empty document (the C# `DeflateStream`
  returns it without reading; miniz reports a data error, so the wrapper answers it directly).
  Trailing compressed input after the final block is ignored, like `DeflateStream`.
* No container code and no public API: `PORT-010` will add the header/HMAC/section layer and
  call these two functions.

### Policy

* **Compressed bytes are not canonical.** Only the decompressed document, the header fields
  and the accept/reject decision are. Tests compare decoded bytes, never compressed bytes; the
  decode-only vectors are used exactly that way.
* `Auto` measures the saving on its own encoder's output, so a body close to the 10 % boundary
  can be stored compressed by one implementation and verbatim by the other. Both files are
  valid and decode identically; this is a documented byte-level divergence, not a document
  difference. Byte-identical `Auto` output across implementations is **not** promised. If it
  is ever required, the threshold must be redefined in an implementation-independent way in
  `FORMAT.md`, which is a format change (ADR + vectors + both implementations).
* Decoding is bounded by the declared length before allocation; a corrupt stream cannot make
  the reader reserve more than `decodedLength + 1`.
* Supported levels are exactly the four C# `CompressionLevel` values. The vector generator uses
  level 9; either side may emit different bytes.

## Consequences

* The build is hermetic and offline: two vendored files, one static target, no `find_package`
  and no network at configure time. GCC and MSVC build it without special flags.
* The C++ port gains a real compressor, so `Deflate` and `Auto` keep their meaning instead of
  degrading to uncompressed storage.
* A third-party review surface exists and must be handled deliberately: the snapshot is pinned
  by hash, the MIT license is vendored, and version changes require a new ADR plus a re-run of
  `binjson2.deflate` and the container vectors.
* Compressed bytes and the `Auto` decision are outside the byte-parity contract. Reviewers
  must not "fix" a compressed-size difference and must not compare compressed bytes in a
  differential test.
* `inflateRaw` reproduces the exact `DecompressionFailed` decision and offset of the reference
  for invalid, short and extra output, including the empty-document corner case. One uncovered
  case is deliberately stricter: a raw stream that ends without a final block but happens to
  produce the declared decoded length is rejected per §9.4 step 7, while the C# reference
  accepts it. The C# bug and the missing regression vector are `SPEC-001`; do not weaken the
  C++ backend to match it.

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| System zlib via `find_package(ZLIB)` | Not hermetic: Windows/MSVC commonly has no zlib development package, versions and patches differ per machine, and a consumer (including a Unity plugin build) would need the same dependency. Reproducible builds and the "no runtime dependency" rule win over the saved source bytes. |
| `FetchContent` a pinned zlib/miniz | Network at configure time, failing offline builds; the downloaded bytes are only as stable as the pin and the hash check still needs a policy. It also forces a C build step on every fresh configure. Vendoring the same bytes is simpler and equally reviewable. |
| Hand-written inflate + stored-block deflate | Inflate is a security-sensitive decoder that would need its own fuzzing and review. A stored-block-only deflate emits `n + 5 * ceil(n / 65535)` bytes, so `Auto` would never save 10 % and `Deflate` would grow files: an observable feature loss. More first-party code than the miniz wrapper, with worse compression. |
| Vendor the GitHub tag's split sources (`miniz.c`, `miniz.h`, `miniz_tdef.*`, ...) | More files, a missing `miniz_export.h`, and a build-time shim; the release amalgamation is the supported single-file distribution. |
| Vendor a larger library (zlib-ng, libdeflate) | More code to review, more build surface, and no requirement that justifies it; miniz's raw-Deflate support and levels cover the format. |

## Verification

* `binjson2.deflate`: round trips at all four levels for 0, 1, 4096 and 1 MiB bytes plus 1 MiB
  of compressible text; compressed output never carries a zlib header; known-answer raw streams
  from Python `zlib.compressobj(level, zlib.DEFLATED, -15)` (stored, fixed-Huffman and
  dynamic-Huffman blocks, plus trailing bytes); corrupt, truncated, zlib-wrapped, short-output
  and extra-output failures with the exact `DecompressionFailed` offset; empty-document edges.
* The same test inflates the `deflate` and `all_flags` container vectors from
  `spec/vectors/containers.json` to exactly the declared decoded length and compares the
  decoded document (the bare value for `deflate`; every section value, name and version, with
  the body consumed exactly, for `all_flags`), and checks that the `deflate_garbage` and
  `deflate_longer` cases of `invalid.json` fail with `DecompressionFailed` at offset 32.
* The full suite is 15/15 CTest targets in Debug and Release on GCC 15.2 and MSVC 19.50,
  warning-clean for the wrapper.
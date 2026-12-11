# miniz 2.2.0 (vendored)

miniz is the Deflate/zlib implementation used by the C++ container codec, chosen in
[ADR 0007](../../../docs/decisions/0007-deflate-backend.md). It is the **only**
third-party dependency of the C++ port.

## Source

| Field | Value |
|-------|-------|
| Project | miniz — https://github.com/richgel999/miniz |
| Release | `2.2.0` (the header reports `MZ_VERSION "10.2.0"`) |
| Artifact | `miniz-2.2.0.zip` (single-file amalgamation) |
| URL | https://github.com/richgel999/miniz/releases/download/2.2.0/miniz-2.2.0.zip |
| License | MIT (`LICENSE`, copied verbatim from the release) |

Files and SHA-256 of the bytes in this directory:

```text
222E87F608D26206EA9F2FDD08FB3B166F7711EC066BFDA2CF4B87BB8A84D0C0  miniz.c
29A084BA8827330BADADBD9AFE437489C4635C2E1567D472DE9A223A7B7F1255  miniz.h
0115478D567121238CF6CC1C0C361926CF07A49D9E4C9E66DA97FAC6A01646B3  LICENSE
```

The release amalgamation is the distributable pair: `miniz.h` starts with
`#define MINIZ_EXPORT` and `miniz.c` is self-contained. Do not replace it with the files at
the GitHub tag `2.2.0` (`https://raw.githubusercontent.com/richgel999/miniz/2.2.0/miniz.c`
and `.../miniz.h`): those are the modular sources, `miniz.h` includes the CMake-generated
`miniz_export.h` that the tag does not ship, and `miniz.c` calls `tdefl`/`tinfl`/`mz_zip`
symbols that live in other files. That pair does not build as a two-file library.

## How the port compiles it

`CMakeLists.txt` builds `CPP/third_party/miniz/miniz.c` as the private static target
`binjson2_miniz` with:

```text
MINIZ_NO_ARCHIVE_APIS
MINIZ_NO_STDIO
MINIZ_NO_ZLIB_COMPATIBLE_NAMES
```

That keeps the ZIP/stdio/zlib-name surface out of the build; only the zlib-style
`mz_deflate*`/`mz_inflate*` entry points are used, and always with
`-MZ_DEFAULT_WINDOW_BITS` for raw Deflate (no zlib header, RFC 1951).

The target is linked `PRIVATE` into `binjson2`, so no miniz header or include directory
reaches a consumer of the library. Vendored code is built with its own default warnings,
never with the project's `binjson2_warnings` policy.

## Do not edit

This directory is a snapshot of upstream. Do not reformat, patch, rename or "fix" warnings
in `miniz.c` or `miniz.h`, and do not add local changes on top. To change version or
configuration, write an ADR, replace the files, update the hashes above, and re-run the C++
suite (`binjson2.deflate` is the backend conformance test).

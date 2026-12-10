# Gotchas

Traps that already caused a bug, a near miss or a review comment. Add one when it costs
time; do not turn this into a general tutorial.

## Repository and tooling

* **Windows PowerShell 5.1 bulk edits corrupt non-ASCII text.** `Get-Content` without an
  explicit `-Encoding` uses the ANSI code page when a file has no BOM. A bulk
  `-replace`/`Set-Content` round trip turns UTF-8 sequences into mojibake. Use an
  encoding-aware editor/tool (the `edit`/`write` tools, Python with `encoding='utf-8'`, or
  PowerShell 7 with `-Encoding utf8NoBOM`). If it happens, reverse it by encoding the text
  to the ANSI code page and decoding as UTF-8, then check every non-ASCII file.
* **Do not add a UTF-8 BOM to C#/Python/Markdown by accident.** The C# compiler tolerates
  it, but it pollutes diffs and some tools treat it as content. Keep files UTF-8 without
  BOM.
* **PowerShell `-replace` can change more than intended.** A global `Docs/FORMAT.md` ->
  `spec/FORMAT.md` replacement also changes relative links inside `CSharp/BinJson2/README.md`,
  where `../../spec/FORMAT.md` is the correct path.
* **The vector JSON is generated.** `spec/vectors/*.json` contains a `generator` field;
  changing the tool path changes the file even if the data is identical. Regenerate rather
  than hand-editing the metadata.

## C# / Unity

* **Unity compiles every `.cs` below an asmdef.** `bin/`/`obj/` inside
  `CSharp/BinJson2/` or `CSharp/BinJson2.Tests/` would be compiled twice. They are
  redirected to `artifacts/`; do not undo that or create them there.
* **Unity `.meta` files are not tracked here.** Unity generates them on import, so a fresh
  checkout gets fresh GUIDs. Do not commit them; if a consuming Unity project needs stable
  GUIDs, keep the generated files in that project or in a dedicated package repository.
* **`BJReader` is a `ref struct`.** Pass it by `ref` to helper methods. C# 9 does not allow
  a `stackalloc` span to reach a reader method (`ReadInt32ArrayInto`/`ReadBlockInto` exist
  for that reason).
* **The test project is a sibling, not a child.** The test asmdef references `BinJson2` by
  name. Do not move it back inside the library folder; the library package should not ship
  tests.
* **`BJSelfTestVectors.cs` is generated.** `SelfTestTests.EmbeddedVectorsMatchTheFiles`
  fails if it is stale. Run `python tools/gen_selftest.py`.
* **The vector locator uses ancestors.** It looks for `spec/vectors`, a copied `vectors/`
  folder next to the test assembly, then legacy paths. If you move the tests, update
  `Support/Vectors.cs` and the test csproj copy rule.
* **Unity ignores folders ending in `~`.** That is why the old `BinJson2~` worked. It is
  gone; the new protection is the `artifacts/` redirect, not a tilde.

## Format and parity

* **Deflate bytes are not canonical.** `deflate`/`all_flags` vectors are decode-only. Do
  not compare compressed bytes across implementations; compare the decompressed document.
* **A key makes the MAC mandatory.** A file with an integrity key and no MAC is rejected
  (`HmacKeyRequired`); do not "fall back" to unsigned.
* **Limits are checked before allocation.** A reader that allocates from a length first
  can be attacked. Preserve the check order in C++.
* **Float width and negative zero matter.** `f32` and `f64` are distinct values; use the
  documented bit patterns. Do not round-trip through `double` for an `f32`.
* **Key order is observable.** Objects preserve insertion order; the key table is
  per-document. A hash map iteration order is not a substitute.
* **Integer range is wider than `long`.** Values go from -2^63 to 2^64-1; do not assume
  `int64_t` covers the positive end.
* **Canonical text is a test notation, not JSON.** Do not parse it as JSON; it exists to
  compare values and types unambiguously.
* **A fix without a vector is incomplete.** If a bug is not in `spec/vectors/`, the next
  implementation can reintroduce it.

## C++

* **Host endianness is not the format.** Use explicit little-endian loads/stores; do not
  `memcpy` a struct or reinterpret bytes.
* **`std::expected` vs exceptions is not decided yet.** Do not bake one into the public API
  before ADR 0004; a later switch would touch every signature.
* **No third-party dependency without an ADR.** The only likely exception is Deflate; HMAC
  and hashing may need a small, reviewed implementation.
* **A test that copies expected bytes into source stops being a conformance test.** Read
  `spec/vectors/*.json` directly.

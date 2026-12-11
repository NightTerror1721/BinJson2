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
* **Do not terminate `devenv.exe` or MSBuild to probe tool versions.** It can close the
  user's open Visual Studio session and is never necessary: use `vswhere`, `msbuild -version`,
  `cmake --help` or the existing CMake cache. If a probe hangs, stop and report it.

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
* **Validate the payload, not the tag.** A `FixStr` tag is `0x80..0x9F`, so validating a whole
  encoded value as UTF-8 always fails on the tag and can hide a valid payload bug. Strip the
  tag and validate the string bytes; the same applies to any per-field vector check.
* **Guid text is not the wire order.** .NET `Guid.TryWriteBytes` writes the first three groups
  little-endian: `00112233-4455-6677-8899-aabbccddeeff` becomes
  `33 22 11 00 55 44 77 66 88 99 aa bb cc dd ee ff`. Do not hex-decode the text left to right.
* **xxHash and HMAC cover different header ranges.** xxHash64 is seed 0 over header bytes 0…23
  plus the stored body; HMAC-SHA256 is over header bytes 0…31 (the checksum included) plus the
  stored body. The MAC is over the *stored* body, so it verifies before Deflate. Use
  `fixedTimeEquals`, never `==`, for the MAC.
* **Compressed bytes are not canonical.** Raw Deflate output depends on the compressor and its
  level; `deflate`/`all_flags` are decode-only vectors. Compare the decompressed document, never
  the compressed bytes. `Auto` decides from its own output, so a body near the 10 % boundary may
  be compressed by one implementation and stored verbatim by the other; both are valid.
* **Deflate trailing bytes are ignored.** `DeflateStream` reads exactly the declared decoded
  length and probes one extra byte; compressed bytes after the final block are not an error.
  The backend mirrors that, so do not "tighten" it to require full input consumption.
* **The container verification order is the contract.** Header, kind, lengths (before reading
  or allocating the body), xxHash64, HMAC, decompression, sections, values. A reordered check
  changes the code, limit or offset; the 23 container invalid vectors pin this.
* **Sections are independent roots.** Each section has its own key and string tables; a
  section reader starts at the section's body offset (`Reader` baseOffset) so its errors are
  absolute. Duplicate names, invalid characters, zero length and trailing bytes are all
  container errors, not value errors.
* **`IntegrityKey::unverified()` skips only the MAC.** The xxHash64 is still checked, and it
  can never encode. A key on an unsigned file is `HmacKeyRequired` at offset 5; a signed file
  without a key is `HmacKeyRequired` at 32.
* **A verbatim container `Document` views the caller's file.** Keep the file alive; a
  decompressed body is owned by the document. Moving the document is safe, but the input
  buffer lifetime is not extended.
* **Struct layouts are ordered and packed, with distinct name rules.** Fields are little-endian
  without padding; `bool8` is `00`/`01`; field names are `[A-Za-z0-9_]` 1..64 not starting with
  a digit, while registry type names are `[a-z0-9_]` 1..32 and cannot be the reserved JSON
  form names. Sizes and offsets come from the field order, never from C++ struct layout.
* **A sealed registry is shared by pointer.** `TypeRegistry` is neither copyable nor movable;
  `find()` returns stable references. Read/write with the same registry or the size checks
  differ; an unknown struct/extension id is preserved raw, not an error.
* **The DOM aliases and freezes like C#.** Copying a `Value` shares its array/object payload, so
  mutation through one copy is visible through every alias. `freeze()` is recursive and
  irreversible and marks before visiting (a cycle terminates); `deepClone()` breaks mutable
  sharing but shares immutable payloads. A self-containing DOM leaks with `shared_ptr`, which
  is the one documented memory divergence.
* **Text JSON is lossy for NaN/infinity and has a documented input subset.** `NonFinite::Throw`
  and depth > 1000 are preconditions; use `AsString`/`AsNull` for a total writer. `$time`
  fractions round to 7 ticks before flooring to milliseconds, time fields need two digits, and
  offsets stop at ±14:00. The `$time`/`$guid` input grammar is the `Q-013` ISO subset, not every
  `DateTime.TryParse`/Unicode-whitespace form C# accepts; the writer output is always inside it.
* **Typed converters and type tokens are non-owning.** A registry stores the address of a
  `Converter<T>` and a per-`T` token; the converter and registry must outlive every DOM value
  and typed call. `registerStruct<T>` requires a trivially-copyable `T` with `sizeof(T) ==
  layout.size()` on a little-endian host; that is a registration precondition, not a data
  check. Use `Value::TimePoint` (`sys_time<milliseconds>`) for the full .NET timestamp range;
  `asSystemClock` is bounded by the platform clock.
* **A file read result owns the bytes its Document views.** `FileDocument` holds the file
  buffer and the `Document` together; moving it is safe because the vector buffer keeps its
  address. Keep the `FileDocument` alive while using the document. The atomic write invariant is
  "one good copy survives" (`x`, `.bak1`, `.bak2` or `.tmp`), not lock-based mutual exclusion:
  one file must have one writer, exactly like C#.
* **HMAC key lengths are not fixed.** The container key is 32 bytes, but HMAC hashes keys
  longer than 64 bytes first and zero-pads shorter ones. Do not hard-code a 32-byte key in the
  primitive; enforce 32 bytes at the `IntegrityKey` boundary.
* **Textual `f32` is rounded to 32 bits, not kept as `double`.** `0.1` becomes
  `0x3DCCCCCD`, and the overflow boundary is `FLT_MAX + 2^103`, matching Python
  `struct.pack('<f', x)`. Validating against `FLT_MAX` alone rejects values Python accepts.
* **A fix without a vector is incomplete.** If a bug is not in `spec/vectors/`, the next
  implementation can reintroduce it.

## C++

* **Host endianness is not the format.** Use explicit little-endian loads/stores; do not
  `memcpy` a struct or reinterpret bytes.
* **Vector JSON integers must not go through `double`.** `uint_max` is
  `18446744073709551615`; a `double` round trip silently changes it. The test-support reader
  keeps the lexeme and uses `std::from_chars` into `UInt64`/`Int64`. Keep it that way.
* **`Byte` is numeric (`std::uint8_t`).** ADR 0006 / `PORT-000`: the format is byte
  arithmetic, so do not reintroduce `std::byte` or `std::to_integer` in codec code.
* **A non-minimal varint is valid.** `80 00` is 0 and readers must accept it; writers must
  still emit the shortest form. Never reject a redundant group to "normalize" the input.
* **The writer owns copies of keys and interned strings.** A `StringView` argument is only
  valid for the call, so the key/string table stores `std::string`; the vector is the index
  source of truth and the hash slots are a private lookup detail. Never derive output indices
  from hash iteration order.
* **An unknown container count is patched, not written long.** Reserve one tag plus five
  varint bytes, then rewrite the header and move the content back so the final bytes are
  canonical; a nested unknown container must still produce the known-count bytes.
* **A failed varint read does not move the position.** `tryReadVarint` leaves `position` and
  `value` unchanged on `Truncated`/`Overflow`, like the C# ref/out parameters. Advancing the
  cursor before the check reports the wrong offset.
* **The reader's check order is the contract.** Limits are checked before the remaining bytes
  (`LimitExceeded` beats `Truncated`), depth is checked at the tag before consuming it, and
  nodes count at the C# position (after the scalar for null/bool/int, at the start for
  containers/floats/strings). Reordering a check changes the code, limit or offset.
* **Reader views point into the input.** `readStringView`, `readBinaryView`, typed-array,
  struct, block and extension views are valid only while the input buffer (and the `Reader`)
  stay alive; the key and string tables store the same views. Copy before releasing the input.
* **`validateUtf8=false` is not just a speed switch.** With invalid bytes, C# decodes leniently
  to U+FFFD and can reject a duplicate key that C++ accepts as raw bytes. The C++ reader trusts
  the data and preserves the bytes; the boundary is `Q-009` and only applies to trusted data
  that violates the trusted contract.
* **`BINJSON2_ASSERT` vanishes with `NDEBUG`.** ADR 0005 maps programmer misuse to a debug
  assert plus a documented precondition. Misuse has no release-time error channel, so a test
  that expects an assert must not be run in Release and must not rely on it for data safety.
  A local used only by the assertion becomes an unused-variable warning (`-Wunused-variable`,
  MSVC C4189) in Release; this already happened in `writeVarint`. Build both configurations.
* **The local MinGW GCC 15.2 has no `libubsan`/`libasan`.** `-fsanitize=undefined` fails at
  link. Sanitizer runs need MSVC or Clang; a green MinGW `ctest` is not sanitizer coverage.
* **No third-party dependency without an ADR.** The only likely exception is Deflate; HMAC
  and hashing may need a small, reviewed implementation.
* **A test that copies expected bytes into source stops being a conformance test.** Read
  `spec/vectors/*.json` directly.

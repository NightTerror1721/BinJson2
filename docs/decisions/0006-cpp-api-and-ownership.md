# 0006 — C++ public API shape and ownership

* Status: accepted
* Date: 2026-12-10
* Approved: 2026-12-10 (coordinator)
* Owners: `cpp-porter` (proposal), coordinator (approval)
* Affects: the public API, build shape, ownership model and test policy of `CPP/`
* Answers: `Q-002` (library shape) and `Q-003` (memory and ownership)
* Depends on: [ADR 0004](0004-cpp-architecture.md), [ADR 0005](0005-cpp-error-model.md)

## Context

ADR 0004 fixes the goal: C++ is behaviourally equivalent to the C# reference, not
structurally identical, and performance is a first-class requirement. ADR 0005 fixes the
error model (`Result<T> = std::expected<T, Error>`, no exceptions for data). This ADR fixes
the remaining shape questions before the first reader/writer module is written, so the
port does not have to rewrite its signatures after `PORT-001`.

The C# API is a reference for *behaviour*, not for structure: it exposes owner-allocated
DOM nodes, `ReadOnlySpan<byte>` inputs, `byte[]` outputs, a ref-struct reader with
`Dispose`, a sealed type registry and class-based options. C++ can choose spans, value
semantics, arenas and compile-time dispatch where that is faster and clearer.

## Decision

### 1. Shape

* A compiled library, target `binjson2`, alias `binjson2::binjson2`, C++23, no third-party
  dependency.
* Public headers under `CPP/include/binjson2/<module>/`; implementation under
  `CPP/src/<module>/`. Test-only code under `CPP/tests/`.
* Not header-only. A compiled target keeps compile times and the public surface small, lets
  internals change without recompiling every consumer, and is already the CMake shape. ABI
  stability is not promised (`SharedLib`/versioned symbols are out of scope).
* Public headers compile standalone and include only what they use. `#pragma once`
  everywhere.

### 2. Input and output

* **Read input**: a non-owning `Bytes` (`std::span<const Byte>`). The caller owns the buffer
  and keeps it alive for as long as any view from the reader or DOM is used.
* **Read output**: zero-copy views (`StringView`, `Bytes`) where the format allows it, or an
  owning DOM for callers that need one. No intermediate copy is forced on streaming callers.
* **Write output**: either a caller-provided `MutableBytes` (bounded; the caller guarantees
  enough room) or an owned `ByteVector` that the writer grows and returns. The writer also
  exposes a `Bytes writtenBytes() const` view for callers that can consume the buffer before
  taking it.
* **No `std::istream`/`std::ostream` in the core.** File, socket and stream adapters belong
  to the I/O edge (ADR for the file-system seam, `Q-005`).

### 3. `Byte`: `std::byte` vs `std::uint8_t`

`types.hpp` used to define `Byte = std::byte`. That was safe but cost one
`std::to_integer` per codec operation, because the format is numeric byte manipulation:
tag ranges, `b & 0x7F`, `b < 0x80`, varint shifts, table lookups, little-endian loads.

| Aspect | `std::byte` (before `PORT-000`) | `std::uint8_t` (chosen) |
|--------|-----------------------|------------------------------|
| Turn a byte into a number | `std::to_integer<UInt8>(b)` | already a number |
| Range test | `tag >= Byte{0x40} && tag <= Byte{0x7F}` or convert | `tag >= 0x40 && tag <= 0x7F` |
| Mask/shift | `std::to_integer<UInt64>(b & Byte{0x7F}) << sh` | `static_cast<UInt64>(b & 0x7F) << sh` |
| `Bytes` from `std::vector<std::uint8_t>` | needs a cast or `reinterpret_cast` | implicit |
| `Bytes` from `std::string` | `reinterpret_cast` | `reinterpret_cast` (same) |
| Accidental arithmetic | impossible (a feature) | allowed; integer promotion applies |
| Accidental text use | impossible | possible; needs a cast to print as a number |
| Object size / aliasing / codegen | 1 byte, `unsigned char`, identical | 1 byte, `unsigned char`, identical |

**Recommendation: `Byte = std::uint8_t`.** Rationale:

1. Codegen is identical; the choice is ergonomics and bug surface, not speed. A byte is
   already `unsigned char` under both aliases, so aliasing and `reinterpret_cast` rules do
   not change.
2. The per-byte codec is arithmetic. Hundreds of `std::to_integer` conversions add noise,
   hide the format operation being implemented, and make comparisons with tag constants
   awkward.
3. The type-safety argument for `std::byte` is mostly "do not confuse binary with text".
   The API already separates `Bytes` from `StringView` and `ByteVector` from `String`, and a
   `Number`/`Value` tag separates binary from string values. The remaining risk is
   formatting a byte as a character, which is a diagnostics-only path.
4. Interoperability: `std::vector<std::uint8_t>`, C libraries, memory-mapped files and the
   test-support JSON reader all speak `unsigned char`; `std::span<const std::uint8_t>` is
   directly constructible from them.

Migration: completed as `PORT-000` on 2026-12-10, before `PORT-001`. `types.hpp` defines
`Byte = std::uint8_t`, `test_types.cpp` asserts `Byte` is `UInt8`, and no `std::byte` or
`std::to_integer` remains under `CPP/`.

### 4. Integer model (−2^63 … 2^64−1)

The C# DOM stores `long _bits` plus `BJNumberKind.Int64/UInt64/Float32/Float64`; the format's
integer range does not fit in `std::int64_t`. C++ uses the same model with an **unsigned**
bit container, so no signed overflow is ever possible:

```cpp
enum class NumberKind : UInt8 {
    None = 0,
    Int64,   // -2^63 .. 2^63-1
    UInt64,  // 2^63 .. 2^64-1 only (smaller values normalize to Int64)
    Float32,
    Float64,
};

class Number final {
public:
    Number() = default;

    static Number fromInt64(Int64 value) noexcept;
    static Number fromUInt64(UInt64 value) noexcept; // Int64 kind when the value fits
    static Number fromFloat32(Float32 value) noexcept;
    static Number fromFloat64(Float64 value) noexcept;

    [[nodiscard]] NumberKind kind() const noexcept;
    [[nodiscard]] UInt64 bits() const noexcept;

    [[nodiscard]] Result<Int64> asInt64() const;   // NumberOutOfRange for UInt64 kind
    [[nodiscard]] Result<UInt64> asUInt64() const; // NumberOutOfRange for a negative Int64
    [[nodiscard]] Result<Float32> asFloat32() const;
    [[nodiscard]] Result<Float64> asFloat64() const;

private:
    Number(UInt64 bits, NumberKind kind) noexcept;

    UInt64 _bits = 0;
    NumberKind _kind = NumberKind::None;
};
```

Rules, matching `BJValue`:

* `fromUInt64(v)` stores `Int64` when `v <= INT64_MAX`, otherwise `UInt64`. The writer's
  canonical choice depends on the numeric value, not the kind, so `uint_big` and `uint_max`
  encode as `04` varint exactly like C#.
* Float bits use `std::bit_cast<UInt32/UInt64>`; NaN payloads are preserved because the bits
  are copied, never computed.
* `asInt64`/`asUInt64`/`asFloat32`/`asFloat64` report `NumberOutOfRange` exactly where C#
  throws it, and `TypeMismatch` when the value is not a number at all.
* Zigzag is applied to `UInt64` two's-complement bits: `(bits << 1) ^ (0 - (bits >> 63))`,
  the unsigned equivalent of the C# `(n << 1) ^ (n >> 63)`. No signed shift overflow.

### 5. String and binary ownership

| Context | Representation | Lifetime |
|---------|----------------|----------|
| Reading, streaming | `StringView` / `Bytes` into the input | the input buffer |
| Reading, DOM | owned `String` / `ByteVector` | the DOM value |
| Writing | `StringView` / `Bytes` input, copied into the output buffer | call |

* The reader's string table holds views into the input for the duration of the read. A DOM
  builder copies them into owned strings; a streaming caller keeps the input alive and uses
  the views directly.
* The DOM owns its strings and binary. `Value::asString()` returns a `StringView` into the
  owned storage, so it is valid while the DOM value is alive and is invalidated by mutation
  of that value, like `std::vector::data`.
* **Interning is a table concern, not a DOM concern.** C# shares immutable `string`
  instances through the runtime; C++ value semantics make that unnecessary. The writer
  interns by emitting `StringDef`/`StringRef`; the reader resolves references through the
  table. The DOM stores the value, so equality stays by value and object lifetime stays
  obvious. Do not introduce `std::shared_ptr<const String>` for the DOM.
* Object fields are stored in a contiguous ordered vector (`std::vector<Field>`), preserving
  the encoded order, which the format requires. Lookup builds a private index only when a
  caller needs it; two objects with the same fields in a different order compare equal.

### 6. Reader shape: move-only cursor, no mandatory DOM

```cpp
class Reader final {
public:
    explicit Reader(Bytes input, ReadLimits limits = {});
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;
    Reader(Reader&&) noexcept = default;
    Reader& operator=(Reader&&) noexcept = default;
    ~Reader() = default;

    [[nodiscard]] Result<Token> peek();
    [[nodiscard]] Result<Int64> readInt64();
    [[nodiscard]] Result<StringView> readStringView();
    [[nodiscard]] Result<Bytes> readBinaryView();
    [[nodiscard]] Status readValue(ValueSink& sink); // one codec, many sinks
    [[nodiscard]] Status finish();                   // TrailingBytes

    [[nodiscard]] Size position() const noexcept;
    [[nodiscard]] const ReadLimits& limits() const noexcept;

private:
    Bytes _input{};
    Size _position = 0;
    ReadLimits _limits{};
    std::optional<Error> _error; // sticky, see ADR 0005
};
```

* Move-only: the cursor, the sticky error and the open-container state must not be copied
  (a copy would corrupt the position, exactly the trap the C# `ref struct` prevents).
* `ValueSink` is the seam between the single codec and the optional DOM. It can be a
  template parameter (no virtual dispatch per value) with an abstract fallback for
  type-erased callers. `DomSink` implements it and produces the owning tree; a
  `JsonSink` will reuse the same traversal for text JSON.
* The DOM is **not** on the hot path of a streaming read: a caller that only needs one
  field reads values in order and allocates nothing.
* All limits (`spec/FORMAT.md` §11) are fields of `ReadLimits`; `default(ReadLimits)`
  equivalent is `ReadLimits{}` and means `Pack`. Validation happens in the constructor and
  returns/asserts like the C# constructor.

### 7. Key and string tables

* Both tables are **insertion-ordered flat vectors**; index equality is the format's index.
* Writer key table: `std::vector<StringView>` for order plus an open-addressing
  `std::vector<UInt32>` slot index for "already defined?" lookups. Rehashing is
  deterministic and never observed.
* Writer string table: `std::vector<StringView>` in first-occurrence order plus the same
  kind of slot index, only when interning is enabled.
* Reader key table: `std::vector<StringView>` addressed by encoded index, plus a flat
  duplicate-definition set. Reader string table: `std::vector<StringView>` addressed by
  encoded index; `StringDef` appends, `StringRef` reads.
* **Never iterate a hash map to produce output or to assign indices.** `std::unordered_map`
  iteration order is unspecified and would produce non-canonical bytes or flaky errors. The
  map is a private lookup detail; the vector is the source of truth.

### 8. Test policy

* No third-party test framework. `CPP/tests/support/test_support.hpp` provides a static
  test registry, `BINJSON2_CHECK`, `BINJSON2_REQUIRE`, `BINJSON2_CHECK_MSG` and
  `BINJSON2_REQUIRE_MSG`, file:line reporting, a summary and a non-zero exit code.
* `CPP/tests/support/json.{hpp,cpp}` parses the vector files strictly (order-preserving
  objects, exact integers up to 2^64−1, surrogate pairs, line/column errors) and is itself
  tested by `binjson2.json`.
* `CPP/tests/support/vectors.{hpp,cpp}` finds `spec/vectors` through `BINJSON2_VECTORS` or by
  walking up from the CMake-supplied `BINJSON2_REPO_ROOT`.
* Each test executable links the support library; CTest names are `binjson2.<area>`
  (`version`, `types`, `errors`, `json`, `vectors`, later `values`, `containers`, `invalid`).
* Tests consume `spec/vectors/*.json` directly. Expected bytes are never pasted into C++
  source.

### 9. Compile-checked examples

Reader:

```cpp
[[nodiscard]] binjson2::Result<binjson2::Int32> readLevelHeader(binjson2::Bytes data)
{
    binjson2::Reader reader{data};
    const auto level = reader.readInt32();
    if (!level)
    {
        return std::unexpected(level.error());
    }
    const auto name = reader.readStringView(); // view into data; valid while data lives
    if (!name)
    {
        return std::unexpected(name.error());
    }
    if (const auto status = reader.finish(); !status) // TrailingBytes
    {
        return std::unexpected(status.error());
    }
    return *level;
}
```

Writer:

```cpp
[[nodiscard]] binjson2::ByteVector encodePoint(binjson2::Float32 x, binjson2::Float32 y)
{
    binjson2::Writer writer{}; // canonical options
    writer.beginObject(2);
    writer.writeKey("x");
    writer.writeFloat32(x);
    writer.writeKey("y");
    writer.writeFloat32(y);
    writer.endObject();
    return writer.takeBytes();
}
```

Both snippets were compiled against the planned declarations (`-fsyntax-only`, GCC 15.2,
`-Wall -Wextra -Wpedantic`); see Verification.

## Consequences

* The public API is small, value-based and explicit about lifetimes. Views are cheap but
  tied to the input buffer or the DOM value; the headers say so.
* The writer never fails with a data error, so it is `void`-based (ADR 0005 §8). Only
  allocation can throw.
* The DOM is a layer over the same codec, so text JSON, binary JSON and diagnostics share
  one traversal instead of duplicating format rules.
* `Byte` is `std::uint8_t` (`PORT-000`). Do not reintroduce `std::byte` or
  `std::to_integer` in new code.
* No ABI promise: consumers rebuild against the library.

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| Header-only library | Simpler distribution, but every consumer recompiles the codec, internals become public, and error/limit tables duplicate in every TU. |
| `std::byte` kept forever | Safe but verbose; the format is numeric. Recommendation is `std::uint8_t`. |
| `std::variant` DOM nodes | Natural but node-heavy; a tagged `Value` with a compact payload and an arena for children keeps allocation count down and allows a later contiguous representation. The final DOM storage choice is left to the DOM module; the number/string/binary ownership rules above already apply. |
| Owning `String` for every read | Simple, but copies every string even when the caller only compares it; views cover both cases. |
| Hash-map-backed key/string tables | Unordered iteration would change bytes or introduce flaky output; flat vectors preserve insertion order. |
| Exceptions at the API boundary | Rejected by ADR 0005. |

## Verification

Build and tests (GCC 15.2.0, Ninja, CMake 4.2.1):

```powershell
cmake -S CPP -B CPP/build/ninja-gcc -G Ninja -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Debug
cmake --build CPP/build/ninja-gcc
ctest --test-dir CPP/build/ninja-gcc --output-on-failure
# 6/6 tests passed: binjson2.version, types, errors, json, vectors, varint
```

The same tree builds warning-free with MSVC (Visual Studio 18 2026, `/W4 /permissive-`),
including the test-only `_dupenv_s` path that replaces `std::getenv`:

```powershell
cd CPP
cmake --build --preset debug
ctest --preset debug
# 6/6 tests passed
```

The two examples were compiled from a scratch translation unit that declares the planned
reader/writer surface and adds the snippets verbatim (file under the git-ignored
`CPP/build/`, deleted afterwards):

```powershell
g++ -std=c++23 -Wall -Wextra -Wpedantic -I CPP/include -fsyntax-only `
    CPP/build/ninja-gcc/adr-snippets/adr0006_snippets.cpp
# exit 0, no warnings
```

## Review note

Approved by the coordinator on 2026-12-10:

* `Byte = std::uint8_t` is accepted and landed as `PORT-000` on 2026-12-10, before
  `PORT-001`.
* The DOM storage representation (tagged value + arena vs `std::variant`) is deferred to the
  DOM module ADR; this ADR fixes ownership and lifetime, not the container.
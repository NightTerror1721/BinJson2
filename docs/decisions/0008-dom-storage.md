# 0008 — DOM storage and ownership

* Status: accepted
* Date: 2026-12-11
* Owners: `cpp-porter` (proposal), coordinator (approval)
* Affects: `CPP/include/binjson2/dom/`, `CPP/src/dom/`, `Document::readRoot`/`readSection`
* Answers: `Q-003` (DOM node storage)
* Depends on: [ADR 0004](0004-cpp-architecture.md), [ADR 0005](0005-cpp-error-model.md),
  [ADR 0006](0006-cpp-api-and-ownership.md)
* Implementation: [`CPP/include/binjson2/dom/`](../../CPP/include/binjson2/dom/),
  [`CPP/src/dom/`](../../CPP/src/dom/), [`CPP/tests/test_dom.cpp`](../../CPP/tests/test_dom.cpp)

## Context

The C# reference exposes an owning DOM that is used by text JSON, diagnostics, converters and
callers that need a tree. Its observable behaviour is not just "a tree of values":

* `BJArray` and `BJObject` are class references. A `BJValue` copy shares them, so mutating the
  array through one copy is visible through every alias, and an array can contain itself.
* `Freeze` is recursive and irreversible; every reachable container becomes read-only. The
  flag is set before children are visited, so a cycle terminates.
* `DeepClone` returns a tree that shares no mutable container; `BJValueComparer` defines deep
  equality (object field order ignored, floats by bits, integers and floats distinct) and a
  consistent hash.
* Objects keep insertion order because the encoding does, but compare order-independently.

The streaming reader must stay zero-copy and allocation-free for callers that only need one
field; the DOM is a separate, optional layer (ADR 0006). `Q-003` asks which storage the C++
DOM uses. C++ is behaviourally equivalent, not structurally identical (ADR 0004), so the
answer must preserve the alias, freeze and equality semantics even if the representation
differs.

`spec/FORMAT.md` section 3.1 fixes the logical types. Sections 3.2 and 12 fix canonical bytes
and errors; the DOM adds no format rule of its own.

## Decision

### 1. A tagged value handle with shared containers

`Value` is a 32-byte value-semantics handle:

```cpp
class Value final {
    UInt64 _bits = 0;                   // integer/timestamp value, float bits, or bool 0/1
    Kind _kind = Kind::Null;            // the 14 logical types of section 3.1
    NumberKind _numberKind = NumberKind::None;
    std::shared_ptr<void> _reference{}; // heap payload, only for the kinds that need one
};
```

* `Value()` is null. Scalars (null, bool, integer, float, timestamp) live entirely in the
  handle and allocate nothing.
* `_kind` mirrors the logical types: null, bool, integer, float, string, binary, array,
  object, typed array, struct, block, extension, guid, timestamp. Integer and float are one
  kind each; `NumberKind` keeps the Int64/UInt64 and Float32/Float64 payload distinction
  (ADR 0006 section 4).
* `_bits` is the raw payload. Float factories and accessors use `std::bit_cast`, so NaN
  payloads and -0 survive; integers use two's-complement bits so no signed overflow can occur.
* `_reference` is a `std::shared_ptr<void>` whose static type is fixed by `_kind` (the control
  block keeps the real deleter). The invariant is maintained only by the factories and is
  asserted by the casts in the `.cpp`.
* Copying a `Value` copies the handle: scalar payloads are copied, heap payloads are shared by
  refcount. That is exactly the C# `readonly struct` behaviour and is what makes aliasing
  observable and testable.

`uint64(v)` stores the Int64 kind when `v <= INT64_MAX`, the UInt64 kind otherwise, matching
`BJValue.FromUInt64`. The writer chooses tag `04` from the numeric value, not the kind.

### 2. Mutable, shared Array and Object

`Array` and `Object` are ordinary classes with a `bool _frozen` and contiguous storage:

| Type | Storage | Lookup | Mutation |
|------|---------|--------|----------|
| `Array` | `std::vector<Value>` | index | `add`, `insert`, `set`, `removeAt`, `clear`, `reserve` |
| `Object` | `std::vector<Object::Field>` (`String key`, `Value value`) | linear scan | `add`, `tryAdd`, `set`, `remove`, `clear`, `append`, `reserve` |

* Objects preserve insertion order. `set` replaces in place or appends. `add` asserts a new
  key; `tryAdd` reports it; `append` is the DOM-reader path and requires a key the reader has
  already proved unique, so building an N-field object is O(N), not O(N^2).
* `at(key)` returns a reference to a shared immutable null for a missing key, matching the C#
  indexer's "missing reads as null". `at(index)`/`valueAt(index)`/`keyAt(index)` assert a
  valid index.
* The C# lazy `Dictionary<string,int>` index above eight fields is **not** ported. It is a
  private optimization with no observable behaviour, and the port keeps the DOM off the hot
  path; `PERF-001` can add a flat index if a measured workload needs it.
* `freeze()` sets `_frozen` first and then visits children, so a self-containing array
  terminates exactly like the C# order. Mutation after freeze is a programmer error:
  `BINJSON2_ASSERT`, documented precondition, undefined in release (ADR 0005 section 7).
* `deepClone()` allocates new arrays/objects with exact capacity and clones recursively. The
  public `Value::deepClone()` starts at depth 0. Depth over 1000 (or a cycle) is the C#
  `InvalidOperationException` and maps to the same precondition.

### 3. Immutable payloads

| Payload | Representation | Why |
|---------|----------------|-----|
| string | `shared_ptr<String>` (immutable; only `StringView` leaves the DOM) | value equality, no interning in the DOM (ADR 0006 section 5) |
| binary | `shared_ptr<ByteVector>` (immutable; only `Bytes` leaves the DOM) | copy-in at construction; sharing is unobservable |
| guid | `shared_ptr<Guid>` (16 bytes in `Guid.TryWriteBytes` order) | fixed small payload, section 8 |
| typed array | `shared_ptr<TypedArray>` with a `std::variant` of typed vectors | compact, type-tagged, immutable |
| struct | `shared_ptr<StructValue>`: type id, owned record, optional `const RegisteredType*` | raw preservation and layout access |
| block | `shared_ptr<Block>`: type id, record size, count, owned records, optional type | raw preservation |
| extension | `shared_ptr<Extension>`: type id, owned payload, optional type | raw preservation; converters are `PORT-012b` |

`TypedArray` stores bools one byte per element (the wire form packs bits and the writer packs
them), integers as `Int64`, floats with their exact bits, strings as UTF-8 and guids as 16
bytes. `boolValues`/`int64Values`/`float*Values`/`stringValues`/`guidValues` are the C#
`As*Span` methods and report `TypeMismatch` for a different element type.

Guid text parsing/formatting is deliberately not here; it belongs to text JSON (`PORT-009`).
The .NET `DateTime` accessors are not ported because C++ has no `DateTime`; the logical
timestamp is the `Int64` millisecond value of section 8.

### 4. Equality, hash, clone and freeze

The recursion lives in `src/dom/tree_ops.*`, shared by `Value`, `Array` and `Object`, so the
rules exist once:

* kind must match; null is only null; bool/timestamp compare bits; integer/float compare
  `NumberKind` **and** bits (3 != 3.0, f32 1.5 != f64 1.5, -0 != 0, same NaN payload equal);
* strings and binary compare bytes; guids compare bytes;
* arrays compare element-wise in order, with the same-object shortcut first (a cyclic alias
  compares equal without recursing);
* objects compare order-independently: every field of the left object must exist in the right
  object with an equal value, and the counts match;
* typed arrays compare element type and element bits; structs/blocks/extensions compare type
  id, shape and bytes, never the registered-type pointer.

`hash()` is equality-consistent: object field order is ignored (sum of per-field hashes), only
the first 16 typed-array elements are mixed, and immutable payloads mix their bytes. It is a
diagnostic and container key, not a format value.

`deepClone` shares immutable payloads and copies mutable containers. C# clones the binary
array, but the C# API only exposes `ReadOnlyMemory<byte>`, so sharing an immutable buffer is
observationally identical and avoids a copy.

`freeze` only touches arrays and objects; scalars and immutable payloads are already
read-only. A `Value` has no frozen flag of its own.

### 5. Registry ownership

A `StructValue`, `Block` or `Extension` that was read with a `TypeRegistry` keeps a
**non-owning** `const RegisteredType*` into the registry's stable `std::deque`. The registry
must outlive every DOM value that references it; the header states this. Without a registry,
the value is opaque (`type() == nullptr`) and written back unchanged, as sections 7.2/7.3
require. `TypeRegistry` itself remains non-copyable and non-movable (ADR 0006/`PORT-012`), so
the pointer cannot be invalidated by copying the registry.

### 6. Reader and writer boundaries

* `readValue(Reader&)` peeks the tag and calls the matching reader entry point. Every limit,
  error code, limit kind and offset is the reader's; the DOM adds no check, and the first
  failing check is unchanged. Strings/binary are copied into owned storage; the streaming
  reader stays the zero-copy path.
* `decodeValue(data, limits, types)` is the bare-value convenience (`TrailingBytes` included).
* `writeValue(Writer&, const Value&)` and `encodeValue` write through the canonical writer.
  Arrays/objects use their exact counts, keys keep their order, and structs/blocks/extensions
  use the raw entry points with the same registry size checks. A typed array's element stream
  is packed in the DOM writer because `Writer::writeTypedArrayRaw` takes the already-encoded
  element data by contract; no second implementation of the value tags is introduced.
* `Document::readRoot()`/`readSection(name)` compose the existing Document readers with
  `readValue`. They return `Result<Value>`; missing-section misuse stays a precondition.

The JSON text mapping is explicitly **not** decided here; `PORT-009` will define it over this
storage.

## Consequences

* Aliasing, freeze, deep equality and deep clone keep the C# semantics, so converters, text
  JSON and differential tests can share one tree type.
* A DOM node is 32 bytes, a scalar tree allocates nothing per node, and every heap payload is
  one allocation. An array/object costs one allocation for its vector plus one handle per
  element.
* Concurrency: a `Value` handle is not thread-safe for mutation, exactly like the C# classes.
  Immutable payloads may be shared across threads; frozen containers may be read concurrently
  (the port has no lazy index that mutates during a read, unlike the C# `BJObject` index).
* Cycles: the C# class graph may contain itself and the DOM preserves that (the cycle test is
  part of the parity suite; `freeze` terminates, while clone/equals/encode treat it as a
  programmer error). With `std::shared_ptr` a cycle is not reclaimed automatically, so a DOM
  that contains itself leaks when the last external handle is dropped. This is the one memory
  divergence; it affects only a self-referential value, which the reference cannot serialize
  either. A future arena mode (`PERF-001`) could reclaim it.
* Recursive freeze/equality/clone use the C stack. Input trees come from the reader, whose
  depth limit is capped at 1000 (`ReadLimits::MaxDepthCap`); hand-built deeper or cyclic trees
  are the documented programmer error.
* Registry lifetime is explicit and non-owning; a DOM tree can outlive the reader but not the
  registry it attached types from.

## Alternatives considered

| Alternative | Why not |
|-------------|---------|
| Pure `std::variant` owning tree | Natural and compact for a parse-only tree, but it cannot express the C# class semantics: no aliasing (two Values cannot share one mutable array), no cycles (the C# test and `Freeze` rely on them), and `freeze` would have to reinterpret the whole tree. It also cannot keep a parent array alive when a child array is extracted. Behavioural parity would be lost. |
| Arena / index handles (`Value { Arena*, NodeId }`) | Very compact and cache-friendly for a document that is built once and thrown away, and worth evaluating for a batch decode mode. It cannot be a public value type: every `Value` copy would need an arena reference count, extract-and-outlive is hard, freeze/clone/equality must translate handles, and a lifetime bug becomes stale-index corruption. It also forces one allocator policy on every caller. Deferred as a possible `PERF-001` optimization behind the same API, not as the default. |
| `shared_ptr<const Payload>` with a polymorphic base | Adds a vtable (or a `dynamic_cast`) and a second allocation for the base unless the payload inherits; `shared_ptr<void>` already preserves the correct deleter and casts statically. |
| `std::shared_ptr<const String>` payloads | Immutability is already enforced by the API (`StringView`/`Bytes` out, no mutation entry point); a `const` payload would need `const_pointer_cast` for containers and buys nothing. Losing `const` on the pointer is deliberate, not a licence to mutate. |
| Interning DOM strings (ADR 0006 alternative) | Value semantics make sharing unnecessary; the reader's table is a decode concern. Equality stays by value. |
| `std::variant` for the container storage only | Considered for typed arrays (and used there); for `Value` it would make the handle larger and require visitor boilerplate for every accessor without removing the shared containers. |
| Hash index in `Object` from nine fields | Observable behaviour is identical; it is a private C# optimization. Adding it without a measured need trades memory and code for an unproven gain. |

## Verification

The layer is covered by `binjson2.dom` (15 tests) plus the unchanged codec suites:

```powershell
cmake -S CPP -B CPP/build/port008-gcc-debug -G Ninja -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Debug
cmake --build CPP/build/port008-gcc-debug
ctest --test-dir CPP/build/port008-gcc-debug --output-on-failure
# 18/18 tests passed
```

The same result is reported for GCC Release and for MSVC Debug/Release (`/W4 /permissive-`,
zero `warning C*`). `binjson2.dom` prints:

```text
values.json through the DOM: 55/55 cases matched
invalid.json value roots through the DOM: 27/27 cases matched
containers.json through the DOM: 4 roots, 4 sections
```

All 55 canonical `values.json` values decode and re-encode byte-identically, with and without
the vector registry; all 27 value-root `invalid.json` cases report the reader's code and
limit through the DOM; every `containers.json` root and section re-encodes to its exact body.
`binjson2.reader`, `binjson2.writer`, `binjson2.container` and `binjson2.registry` are
unchanged and still pass.

## Review note

Proposed by `cpp-porter` on 2026-12-11 and accepted by the coordinator the same day after the
independent `qa-parity` verification (1000 random trees, 117k accessor probes, aliasing/freeze
checks, 416 malformed documents; no format or parity defect). The review found one observable
gap fixed before acceptance: a float32 payload is now sign-extended like the C# `long` bits, so
the failed `tryGet*` out values match. `Q-003` is resolved by this acceptance.

# C++ coding standard

These rules apply to the C++23 port in `CPP/`. The finished C# reference keeps its existing
C#/Unity conventions; renaming the reference library is out of scope. When C# and C++ touch
the same concept, the format behaviour is shared but the naming style is language-specific.

## 1. Naming

| Element | Rule | Example |
|---------|------|---------|
| Files and directories | `snake_case` | `common_types.hpp`, `reader.cpp`, `container/` |
| Namespaces | lowercase, no underscores | `binjson2`, `binjson2::io`, `binjson2::detail` |
| Types: class, struct, union, enum, alias, template parameter | `PascalCase` | `Reader`, `ErrorCode`, `UInt32`, `Allocator` |
| Functions and methods | `camelCase` | `readValue`, `writeString`, `isAtEnd` |
| Local variables and parameters | `camelCase` | `byteCount`, `maxDepth` |
| Private/protected data members | `_camelCase` | `_position`, `_limits` |
| Public data members | `camelCase`; avoid them unless the type is a passive aggregate | `size` |
| Constants (`constexpr`, `inline constexpr`, `static constexpr`) | `PascalCase` | `LibraryVersion`, `MaxDepth` |
| Enumerators of `enum class` | `PascalCase` | `ErrorCode::InvalidTag` |
| Macros | `UPPER_SNAKE_CASE` with the `BINJSON2_` prefix | `BINJSON2_ASSERT`, `BINJSON2_DEPRECATED` |
| Boolean queries | `camelCase`, usually `is` / `has` / `can` | `isValid`, `hasNext`, `canRead` |
| Getters/setters | noun for a getter, `setX` for a setter; avoid `get` prefixes | `size()`, `data()`, `setLimit()` |

Additional rules:

* Enums are always `enum class`, never unscoped enums. The enum type and its enumerators use
  `PascalCase`.
* Constants are `constexpr` or `inline constexpr`, not macros. Macros are reserved for
  compile-time configuration or diagnostics; if a macro is unavoidable, it uses the
  `BINJSON2_` prefix.
* Type aliases use `PascalCase` (`using Byte = std::uint8_t;`), never `_t` suffixes.
* Do not encode the type in a variable name (`value`, not `iValue` or `intValue`).
* Domain abbreviations are allowed when they are unambiguous: `utf8`, `hmac`, `xxhash64`,
  `varint`, `guid`, `fourcc`.

## 2. Files, headers and namespaces

* Every C++ source, header and test file uses `snake_case`.
* Public headers live in `CPP/include/binjson2/<module>/`; private headers and sources live in
  `CPP/src/<module>/`. A `detail` header that a public class embeds by value (for example
  `include/binjson2/detail/key_set_stack.hpp`) may live under `include/binjson2/detail/`
  because the definition must be visible to the public header. It is implementation detail,
  not documented API; consumers must not include it directly.
* Use `#pragma once` in every header.
* Include order: the matching header first (for a `.cpp`), then standard library headers,
  then project headers. Separate groups with a blank line.
* Never write `using namespace` in a header. In a `.cpp`, a namespace alias is preferred over
  a broad `using namespace`.
* Close namespaces with a comment: `} // namespace binjson2`.
* Keep the public namespace `binjson2`. Internal helpers go in `binjson2::detail` or a
  module namespace; do not expose `detail` types in public signatures.
* Prefer forward declarations in headers when a full definition is not needed.

## 3. Class design

The default is the **Rule of Zero**: own resources through standard types and let the compiler
generate the special members. When a class owns a resource or must control copying/moving,
make the full set explicit (**Rule of Five**) or delete what must not exist.

Every class must make its intent visible in the declaration:

```cpp
class Reader final {
public:
    Reader() = default;
    explicit Reader(Bytes input, ReadLimits limits = {});
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;
    Reader(Reader&&) noexcept = default;
    Reader& operator=(Reader&&) noexcept = default;
    ~Reader() = default;

    [[nodiscard]] bool isAtEnd() const noexcept;
    [[nodiscard]] Size position() const noexcept;

private:
    Bytes _input{};
    Size _position = 0;
    ReadLimits _limits{};
};
```

Rules:

* Constructors: `explicit` for every constructor that can be called with one argument.
* Destructor: `= default` unless it releases a resource; then it must be `noexcept` and the
  class must define or delete copy/move consistently.
* Copy/move: `= default` or `= delete`, never left implicit for resource-owning types.
  Move operations are `noexcept`.
* Data members: use default member initializers (`Size _position = 0;`).
* Declaration order inside a class: public type aliases/constants, constructors, destructor,
  copy/move operations, assignment, operators, public methods, protected section, private
  helpers, private data. Keep it consistent across the codebase.
* Prefer `struct` only for passive aggregates with no invariant. If it has a constructor,
  invariant or behaviour, use `class` and keep data private.
* Mark leaf classes `final` when inheritance is not part of the design.
* A polymorphic base needs a virtual destructor. Overrides use `override`; further
  specialization uses `final`.
* `[[nodiscard]]` on pure queries and factory functions whose result must not be ignored.
* `const` correctness: every member that does not mutate state is `const`; pass inputs by
  value for cheap scalars, by `const&`/`std::string_view`/`std::span` for views, and by value
  for sinks.
* Operators: define only when the operation is natural and unsurprising. Prefer
  `operator==` defaulted where possible. Avoid implicit conversion operators; use
  `explicit operator bool` when a validity test is useful.
* No raw owning pointers, no `new`/`delete` in application code. Use `std::unique_ptr`,
  `std::vector` and spans. A raw pointer is a non-owning observer.
* No public mutable data. Expose a narrow method or a view instead.

## 4. Functions and implementation

* One function, one job. If a function needs a comment to explain its middle section, split it.
* Prefer guard clauses and early returns over deep nesting.
* No magic numbers: name limits, tag bytes, sizes and flags as `constexpr` constants.
* Keep parsing/encoding logic in one place. A second implementation of the same rule is a
  bug waiting to happen.
* Comments explain **why**, not **what**. A `TODO` includes a backlog ID.
* Mark functions `noexcept` when they cannot fail or when failure is handled internally.
* Use `constexpr`/`consteval` for compile-time tables and fixed constants.
* Do not optimize by hiding allocations or limits. If a function allocates, its contract
  says so; if it is hot, measure before changing it.
* Delete dead code. Do not keep commented-out implementations.

## 5. Values, ownership and errors

* The format's fixed-width fields use the common aliases in
  `include/binjson2/core/types.hpp` (`UInt8`, `Int32`, `Float32`, ...), not raw `int`/`long`.
* Use `Size` for sizes/indexes, `Offset` for file/body offsets, `Bytes`/`MutableBytes` for
  non-owning byte ranges, `ByteVector` for owning byte buffers, and `StringView` for
  non-owning text.
* Do not depend on host endianness or alignment. Load and store little-endian values
  explicitly.
* Check limits before allocation. A length read from input is untrusted until checked.
* The C++ error model is still an open decision (`Q-001`): do not commit to exceptions or
  `std::expected` in a public signature before ADR approval. Whatever is chosen, the reader
  must report the same error code, limit and offset as the reference.

## 6. SOLID

These are design constraints for the port, not slogans.

### Single Responsibility

Each type has one reason to change. Separate the responsibilities that change for different
reasons: decoding, encoding, read state, key/string tables, registry, file system and
container. The exact C++ boundaries may differ from C#: a C++ module may combine or split
C# classes when that produces a faster, clearer design, as long as responsibilities do not
collapse into a god class. A class that parses, allocates, validates and logs is still four
classes.

### Open/Closed

New application types are added through the registry and converter extension points, not by
editing a central `switch` in the reader/writer. Core format code is closed to application
types but open to registered types.

### Liskov Substitution

An implementation of a seam (file system, converter, compression backend) must honour the
documented contract, including failures. Do not strengthen preconditions, weaken
postconditions or throw a different class of error than the interface promises.

### Interface Segregation

Prefer small, purpose-specific interfaces. The file-system seam should expose only the
operations the library needs; the converter seam should not force unrelated methods on a
type. Do not create a "god" interface just to share a few helpers.

### Dependency Inversion

Core format code depends on abstractions for file access, compression and application
types. Platform APIs stay at the edges. The C++ core must not include Unity, .NET or
game-specific headers.

## 7. Clean Code

* Use intention-revealing names. `readVarint` is better than `readV`; `remainingBytes` is
  better than `n`.
* Keep functions short and at one level of abstraction. A public method should read like the
  format section it implements.
* Prefer composition over inheritance. Use inheritance for genuine substitution, not for
  code reuse.
* Avoid temporal coupling and hidden state. A reader's position changes only through its
  documented read operations.
* Make invalid states unrepresentable: validate in the constructor/factory, use
  `enum class`, and avoid parallel boolean flags.
* Handle errors at the boundary where they can be reported with context (code, limit,
  offset, path). Do not swallow them or replace them with generic failures.
* Write tests as executable documentation: one behaviour per test, boundary values, malformed
  input and a vector-backed conformance case.
* Apply the Boy Scout rule: leave the file cleaner than you found it, but do not reformat
  unrelated code.
* Measure before optimizing. Correctness, determinism and safety come first.

## 8. Common types header

`CPP/include/binjson2/core/types.hpp` is the shared vocabulary for basic and frequently used
types. Include it instead of repeating `<cstdint>`/`<span>` aliases.

| Alias | Underlying type | Use |
|-------|-----------------|-----|
| `Byte` | `std::uint8_t` | One numeric byte (ADR 0006) |
| `Bytes` | `std::span<const Byte>` | Non-owning read-only byte range |
| `MutableBytes` | `std::span<Byte>` | Non-owning writable byte range |
| `ByteVector` | `std::vector<Byte>` | Owning byte buffer |
| `String` | `std::string` | Owning text |
| `StringView` | `std::string_view` | Non-owning text |
| `Size` | `std::size_t` | Size/index |
| `Offset` | `std::uint64_t` | File/body offset |
| `Int8`/`UInt8` | `std::int8_t`/`std::uint8_t` | 8-bit format fields |
| `Int16`/`UInt16` | `std::int16_t`/`std::uint16_t` | 16-bit format fields |
| `Int32`/`UInt32` | `std::int32_t`/`std::uint32_t` | 32-bit format fields |
| `Int64`/`UInt64` | `std::int64_t`/`std::uint64_t` | 64-bit format fields |
| `Float32` | `float` | 32-bit IEEE value |
| `Float64` | `double` | 64-bit IEEE value |

The header asserts the expected sizes. Do not add a broad `using namespace` or a type that
hides ownership (for example, do not alias `Bytes` to an owning vector).

## 9. Review checklist

Before a C++ change is accepted, check:

* Names follow this document; files are `snake_case`, types `PascalCase`, functions/variables
  `camelCase`, private members `_camelCase`, constants `PascalCase`, macros `BINJSON2_*`.
* Every class declares constructors, destructor, copy/move and operators deliberately
  (`= default`, `= delete`, or a documented implementation).
* No public mutable data; no raw owning pointers; no implicit conversions.
* `const`/`noexcept`/`[[nodiscard]]` are correct.
* The change respects SOLID boundaries and does not duplicate parsing/encoding rules.
* Limits are checked before allocation; endianness is explicit.
* A vector-backed test covers the behaviour, plus boundary/malformed cases.
* The public header compiles standalone and the C++ tests pass.

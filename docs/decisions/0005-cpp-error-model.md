# 0005 — C++ error model: `std::expected` at the boundary, sticky error inside

* Status: accepted
* Date: 2026-12-10
* Approved: 2026-12-10 (coordinator)
* Owners: `cpp-porter` (proposal), coordinator (approval)
* Affects: every public reader, writer and DOM signature; error codes, limits and offsets;
  the C++ conformance harness
* Answers: `Q-001` (error model)
* Implementation: [`CPP/include/binjson2/core/errors.hpp`](../../CPP/include/binjson2/core/errors.hpp),
  [`CPP/src/core/errors.cpp`](../../CPP/src/core/errors.cpp),
  [`CPP/tests/test_errors.cpp`](../../CPP/tests/test_errors.cpp)

## Context

The C# reference reports bad data with one exception type, `BJFormatException`, carrying a
stable code, a limit kind, a byte offset, a JSON-style path, an English detail and (for text
JSON) a line and column. Errors in the *calling code* — writing a value without a key,
closing an array that is not open, mutating a frozen DOM — throw `InvalidOperationException`
instead. After a data exception the reader must not be used again. The reader's exact check
order is part of the format's safety contract: the first failing check wins, with its code,
limit and offset.

The user has chosen `std::expected` for the public C++ API: no exception crosses the library
boundary for a data error. `std::expected<T, Error>` makes the failure explicit, keeps every
data failure out of the exception channel (allocation remains the only throwing source, §9),
and lets tests compare errors as values.

The hard requirement is behavioural, not stylistic: for every malformed input, C++ must stop
at the *same check* as C# and report the *same code*, *same limit* and *same offset*. The
internal propagation strategy must not reorder checks, lose the offset, or add hot-path cost
on the success path.

## Decision

### 1. `ErrorCode`

`enum class ErrorCode : UInt8` with exactly the 32 `BJErrorCode` values, in the same order,
`None = 0`, `LegacyFormat = 31`. Numeric values are public contract because they appear in
tests, logs and (potentially) other bindings. `ErrorCodeCount = 32`.

```cpp
enum class ErrorCode : UInt8 {
    None = 0,
    Truncated, BadMagic, UnsupportedContainerVersion, UnknownFlags, ReservedNotZero,
    LengthMismatch, HashMismatch, HmacMismatch, HmacKeyRequired, DecompressionFailed,
    KindMismatch, BadTag, ReservedTag, VarintOverflow, InvalidUtf8, KeyIndexOutOfRange,
    DuplicateKeyDefinition, DuplicateKey, StringIndexOutOfRange, BadElementType,
    TypedArrayLengthMismatch, UnknownType, CustomTypeMismatch, StructSizeMismatch, BadSection,
    LimitExceeded, TrailingBytes, TypeMismatch, NumberOutOfRange, JsonSyntax, LegacyFormat,
};
```

`codeName(code)` returns the C# spelling (`"Truncated"`, `"LimitExceeded"`, …) from a
`constexpr` table; an out-of-range value returns an empty view. The spelling is exactly the
`error` string of `spec/vectors/invalid.json`, so the conformance harness resolves vector
errors without a second mapping table (enforced by `binjson2.vectors`).

### 2. `LimitKind`

`enum class LimitKind : UInt8`, 10 values, `None = 0`, mirroring `BJLimitKind`:
`DecodedBytes, Depth, StringBytes, BinaryBytes, ContainerCount, Keys, Strings, Nodes,
Sections`. `LimitKindCount = 10`, `limitName()` mirrors it.

### 3. `Error`

A value type: copyable, movable, comparable (defaulted `operator==` for tests).

| Field | Type | Meaning |
|-------|------|---------|
| `code` | `ErrorCode` | what failed |
| `limit` | `LimitKind` | which limit, only for `LimitExceeded` |
| `offset` | `Int64` | byte offset in the read data for binary errors, UTF-16 code-unit index for text JSON (ADR 0009); `-1` = not applicable |
| `path` | `String` | `$.levels[3].x`; empty = not applicable |
| `detail` | `String` | English, for logs |
| `line`, `column` | `Int32` | 1-based for text-JSON errors, `0` otherwise |

`to_string()` reproduces the C# message shape exactly:

```text
Code[/Limit][ at offset N][ (path)]: detail
```

so a differential test can compare C++ and C# messages verbatim. Line and column are
deliberately *not* in the message (C# does the same); `line()`/`column()` expose them.

Allocation policy: `path` and `detail` are built **only when an error is created**. The
success path of a reader formats nothing. Typical paths (`$`, `$.x`, `$.levels[3].x`) fit in
the small-string buffer of `std::string` and do not allocate; error-only allocation is an
accepted cost.

### 4. Public result type

```cpp
template <class T>
using Result = std::expected<T, Error>;

using Status = Result<void>;
```

Every public fallible operation is `[[nodiscard]]`. Typed DOM access (`asInt64`,
`asString`, …) also returns `Result<T>` and reports `TypeMismatch` / `NumberOutOfRange`
exactly where C# throws those codes.

### 5. Internal propagation: sticky error + `bool`

A reader (and any decoder-internal object) holds:

```cpp
std::optional<Error> _error;
```

Internal operations return `bool`, a sentinel index, or a small result struct — never
`Result`. The rules are:

1. `fail(...)` records the error **only if none is recorded yet** (first failing check wins).
2. Every internal op returns immediately when an error is already recorded.
3. The offset is captured **at the failing check**, not at the public boundary, mirroring the
   C# `throw Error(ctx, code, detail, _pos)` call sites.
4. The path is formatted inside `fail()` from the open-frame stack.
5. The public method converts to `Result` in exactly one place:

```cpp
[[nodiscard]] Result<Int32> readFixInt()
{
    Int32 value = 0;
    if (!decodeInto(value))
    {
        return unexpectedError(); // copies the recorded Error
    }
    return value;
}

void fail(ErrorCode code, String detail, Int64 offset, LimitKind limit = LimitKind::None)
{
    if (!_error)
    {
        _error.emplace(code, std::move(detail), offset, String{}, limit);
    }
}
```

Properties this gives us, all directly from `spec/FORMAT.md` §10–12 and the C# reader:

* **Same check order.** There is no unwinding and no re-entry: the C++ statement sequence is
  the C# sequence. A check that C# performs after allocating is still performed in the same
  place.
* **Same offset.** The failing check passes its own offset, so a caller cannot accidentally
  report the boundary offset.
* **No hot-path cost.** The success path is a `bool` return and one branch. No `expected`
  object is constructed, no error storage is touched, no exception frame is created.
* **No macro soup.** No early-return macro is needed because most internal ops do not return
  a value that must be unwrapped; sentinels and out-parameters cover them.
* **Repeated calls are deterministic.** `unexpectedError()` copies `*_error` instead of
  moving it, so calling a failed operation twice returns the same error. The reader is still
  documented as unusable after a data error, exactly like C#.

### 6. Alternatives considered

| Alternative | Why not |
|-------------|---------|
| `BINJSON2_TRY(expr)` early-return macro | Every internal helper must itself return `Result` (the macro expands to `return std::unexpected(...)`), so each checked step builds and destroys an `expected`; value-returning checks need a second `BINJSON2_TRY_ASSIGN` macro; the macro only works inside `Result`-returning functions, so the `bool` fast path disappears; and it hides `return` inside a macro, which the style guide forbids unless unavoidable. |
| Monadic `.and_then(...)` chains | Each step needs a lambda, the offset must be captured at the failing check but lambdas make the current position implicit, and ordered side-effectful checks (limits, table updates, depth push/pop) do not compose functionally. Error construction is duplicated per step and the result is harder to read than the format section it implements. |
| Exceptions internally, `catch` at the boundary | A thrown `BJFormatException` equivalent loses the "return the same `Error` value" property, allocates on every failure, and makes `noexcept` and `-fno-exceptions` consumers impossible. It also makes the reader's state after failure depend on unwinding. |
| `Result<T>` everywhere, including internal ops | Correct but 2–4× more code per check and a measurable success-path cost in the per-byte codec; no behavioural benefit. |

The macro variant was compiled to keep the comparison honest; see
[Verification](#verification).

### 7. Programmer error (the `InvalidOperationException` family)

C# throws `InvalidOperationException` / `ArgumentException` for misuse: reader calls out of
order, writing a value without a key, closing a container that is not open, mutating a frozen
DOM, a null registry, options out of range, an unknown type id when a registry is required,
a converter that does not write exactly one value. These are **not data errors** and must not
invent an `ErrorCode`.

C++ maps them to a documented **precondition**:

* `BINJSON2_ASSERT(condition)` (defined in `errors.hpp`) asserts in debug builds; a build can
  override the macro to record a violation in tests.
* Release builds do not report misuse through `Result`; the behaviour is undefined and the
  caller has broken the contract, as with `std::vector::operator[]` or `std::optional::value`.
* Preconditions are stated in the header of each operation and covered by tests that use the
  overridable macro hook where useful.

Rationale: a `Result` that can contain "you called this wrong" would force every correct
caller to handle a failure that cannot happen and would let application code treat a bug as
recoverable data damage. `Error` stays a pure format-error type.

### 8. Writer failures

The C# writer never throws `BJFormatException`; every writer failure is an argument or
operation error. Therefore:

* writer operations are `void` and never return `Result`;
* invalid options (`internMinBytes > internMaxBytes`, `maxDepth <= 0`, …) are a precondition,
  asserted in debug and documented; `WriterOptions::isValid()` is available for tests and
  for callers that validate untrusted configuration before use;
* an unknown type id, a struct size mismatch or a converter that writes nothing is
  programmer error (assert + precondition), not a format error;
* `Writer::takeBytes()` and any allocation may still throw `std::bad_alloc` (see below).

This keeps the writer API free of a failure channel that would always be "impossible" in
correct programs, and it matches the C# behaviour class-for-class.

### 9. `noexcept` and the `std::bad_alloc` caveat

* `noexcept`: `codeName`, `limitName`, all `Error` accessors, `hasOffset`/`hasPath`, move
  operations, destructors, and trivial state queries.
* **Not** `noexcept`: anything that can allocate — `Error` construction with a non-empty
  detail/path, `Error::to_string()`, every `Result`-returning operation, writer output.
* Out-of-memory is **not** a `FormatError`. Catching `std::bad_alloc` and converting it to an
  `Error` would mislabel an environment failure as data damage and diverge from C# (which
  cannot catch it either). Allocation failure therefore propagates as an exception, even
  though no data path throws. This requires exceptions to be enabled in the build; with
  `-fno-exceptions`, allocation failure terminates the process, which is documented.
* The library never throws for a *data* error: the only exceptions a caller can observe are
  `std::bad_alloc` (and, in tests, the harness's own errors).

### 10. Line and column

Text-JSON failures carry 1-based `line` and `column` and use `ErrorCode::JsonSyntax`.
Binary-format errors leave both at `0`. `offset` is the byte position for binary errors; for
text JSON it is the UTF-16 code-unit index into the text, which is what the C#
`BJFormatException.Offset` carries (ADR 0009 refines this for text only).

## Consequences

* Call sites are explicit: `if (!result) { ... }` or `*result`; no `try`/`catch` for data.
* A reader is dead after a data error (same contract as C#); the error is copied out, not
  stolen, so repeated calls stay deterministic.
* `Error` is a value, so tests compare `code`, `limit`, `offset` and `path` directly and the
  conformance runner can assert the vector's expected code without string parsing beyond
  `codeName`.
* The header requires `<expected>`: GCC 12+, Clang 16+ (with libc++ 16 + libstdc++ 12), MSVC
  19.33+. This becomes the toolchain floor and belongs in `Q-007`.
* Misuse in release builds is undefined rather than reported. This is a deliberate
  trade-off: misuse is a bug, not recoverable input.
* Every future reader module must follow the `fail()`/`bool` pattern; a module that returns
  `Result` internally would change check order accidentally.

## Verification

`errors.hpp` compiled into `binjson2` and exercised by `binjson2.errors`:

```powershell
cmake -S CPP -B CPP/build/ninja-gcc -G Ninja -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Debug
cmake --build CPP/build/ninja-gcc
ctest --test-dir CPP/build/ninja-gcc --output-on-failure
# 6/6 tests passed, including binjson2.errors
```

The ADR snippets were compiled warning-free and run (scratch TU under the git-ignored
`CPP/build/`, deleted afterwards):

```powershell
g++ -std=c++23 -Wall -Wextra -Wpedantic -I CPP/include `
    CPP/build/ninja-gcc/adr-snippets/adr0005_snippets.cpp `
    CPP/build/ninja-gcc/libbinjson2.a -o CPP/build/ninja-gcc/adr-snippets/adr0005_snippets.exe
# exit 0, no warnings
./CPP/build/ninja-gcc/adr-snippets/adr0005_snippets.exe
# adr0005 snippets OK
```

The snippet asserts the first-failure-wins rule: two recorded failures yield
`"Truncated at offset 5: first"`.

## Review note

Approved by the coordinator on 2026-12-10. The misuse policy (debug assert plus documented
precondition, no data-error channel for programmer mistakes) is accepted. If a build must
report misuse instead, `BINJSON2_ASSERT` can be overridden per build without changing
`Error`.
# Architecture

## Principles

1. **The specification is the contract.** Both implementations are checked against
   `spec/FORMAT.md` and `spec/vectors/`; neither defines the format alone.
2. **Deterministic bytes.** Canonical writer choices are fixed: varint form, float width,
   key-table order, string interning, container layout. Any change is a format decision.
3. **Safe readers.** Every length and count is checked against read limits before memory is
   allocated. Validation order is part of the observable behaviour.
4. **One value model, several views.** Streaming reader/writer, DOM, text JSON, containers
   and files all describe the same logical model; conversions must not change types.
5. **Registered types are application data.** The library knows no engine types. Structs,
   blocks and extensions are declared by the application through the registry.
6. **Independent assemblies.** The C# library has no packages and no engine references; the
   C++ library has no dependency on C# or Unity.

## Implementations

* [`csharp.md`](csharp.md) — the reference implementation, folder by folder.
* [`cpp.md`](cpp.md) — the planned C++23 port and its open design decisions.
* [`cpp-style.md`](cpp-style.md) — naming, class design, SOLID, Clean Code and the common
  types header for the C++ port.

## Porting

The C++ port is bottom-up and evidence-driven. See
[`../porting/README.md`](../porting/README.md) for the order and
[`../porting/parity-matrix.md`](../porting/parity-matrix.md) for current coverage.

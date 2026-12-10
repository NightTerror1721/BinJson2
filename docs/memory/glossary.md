# Glossary

| Term | Meaning | Where |
|------|---------|-------|
| **Bare value** | One encoded value without a container/header | `FORMAT.md` section 3 |
| **Container** | 32-byte header + body (MAC + payload), optionally with sections | `FORMAT.md` section 9 |
| **Document** | An opened container: root value/sections, header and raw access | `BJDocument` |
| **Header** | Fixed 32-byte prefix: magic, version, flags, kind, content version, body length, checksum | `FORMAT.md` section 9.1 |
| **Kind / FourCC** | Four-character application-defined container kind (`RQSV`, etc.) | `BJFourCC` |
| **Body** | The bytes after the header; may be MAC-authenticated and/or Deflate-compressed | `FORMAT.md` section 9.2 |
| **Section** | A named, versioned independent root inside a container | `FORMAT.md` section 9.3 |
| **Key table** | Per-document table of object keys; keys are referenced by index | `FORMAT.md` section 4 |
| **String table** | Per-document table of repeated string values when interning is enabled | `FORMAT.md` section 5 |
| **Interning** | Writing a repeated string once and referring to it by index | `BJWriterOptions` |
| **Typed array** | Compact array of one element type (int/bool/float/string/guid) | `FORMAT.md` section 6 |
| **Registered type** | Application-declared struct or extension, identified by a numeric type id | `BJTypeRegistry` |
| **Struct layout** | Ordered, packed, little-endian field list with fixed sizes | `FORMAT.md` section 7.1 |
| **Block** | An array of records of one registered struct type, stored compactly | `FORMAT.md` section 7.2 |
| **Extension** | An opaque payload with a registered type id; the payload is an independent root | `FORMAT.md` section 7.3 |
| **Converter** | Application code that turns a type into an extension payload and back | `BJConverter<T>` |
| **Registry** | Sealed map of type id -> registered struct/extension | `BJTypeRegistry.Seal()` |
| **DOM** | In-memory tree of values (object, array, typed array, struct, block, extension, scalar) | `Runtime/Dom/` |
| **Canonical writer** | Writer choices that make output deterministic: varint form, float width, key order, interning, container layout | `FORMAT.md` section 3.2 |
| **Behavioural parity** | Same bytes, accept/reject decisions, errors, limits and features; not the same source/class layout | ADR 0004 |
| **Structural parity** | A 1:1 correspondence with the C# files/classes; explicitly not required for C++ | ADR 0004 |
| **Common types header** | C++ header with the shared aliases for bytes, spans, text, sizes and fixed-width fields | `CPP/include/binjson2/core/types.hpp` |
| **Canonical text** | Text notation used by the self-test to compare values, not a file format | `BJCanonical.cs` |
| **Varint** | LEB128 unsigned variable-length integer | `FORMAT.md` section 2.1 |
| **Zigzag** | Signed-to-unsigned mapping used with varints | `FORMAT.md` section 2.2 |
| **xxHash64** | 64-bit non-cryptographic hash used by the header checksum | `XxHash64` |
| **HMAC-SHA256** | Optional message authentication over the body, keyed by a 32-byte integrity key | `FORMAT.md` section 9.2 |
| **Integrity key** | 32-byte HMAC key; if configured, a file without a MAC is rejected | `BJIntegrityKey` |
| **Read limits** | Caps for depth, string bytes, decoded bytes, container count, etc., checked before allocation | `FORMAT.md` section 11 |
| **LimitExceeded** | Error code for a value/count over a configured read limit | `BJErrorCode` |
| **Decode-only vector** | Vector whose compressed bytes are not reproducible (Deflate), so only decoding is checked | `spec/vectors/README.md` |
| **Legacy v1** | The old BinJson format imported/exported for transition | `FORMAT.md` section 14 |
| **Fallback read** | Trying the main file, then backups and a temp file, reporting which copy worked | `BJFile.ReadWithFallback` |
| **ReadAny** | Reading either a BinJson 2 container or a legacy v1 file | `BJFile.ReadAny` |

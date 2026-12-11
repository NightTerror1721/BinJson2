#pragma once

// Typed converters (the C# BJConverter<T>): the seam that lets a registered extension carry a
// C++ type that cannot encode itself, plus the default DOM mapping of that type.
//
// A converter writes and reads exactly one complete bare BinJson 2 value (the extension
// payload). It is stored by address in the TypeRegistry, which does not own it: the converter
// must outlive the registry, and the registry must outlive every DOM value, reader, writer and
// typed call that uses it (ADR 0010). A converter passed as a temporary is a lifetime bug.
//
// A converter is shared by every thread that uses the registry, so it must be stateless or
// thread-safe (the C# contract). Its write/read pair is the typed seam; the default toValue
// and fromValue map a value through the payload encoding exactly like the C# BJConverter<T>:
// a default Writer (canonical, no registry), Trusted read limits, and exactly one value plus
// finish. A payload that needs a registry to be understood is an extension payload and is
// accessed through Extension instead.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/dom/dom_reader.hpp>
#include <binjson2/dom/dom_writer.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/io/read_limits.hpp>
#include <binjson2/io/reader.hpp>
#include <binjson2/io/writer.hpp>

#include <expected>
#include <utility>

namespace binjson2 {

template <class T>
class Converter {
public:
    Converter() = default;
    // Reference semantics, like a C# converter object: the registry stores the address of this
    // instance, so copying it would make the registered converter ambiguous.
    Converter(const Converter&) = delete;
    Converter& operator=(const Converter&) = delete;
    Converter(Converter&&) = delete;
    Converter& operator=(Converter&&) = delete;
    virtual ~Converter() = default;

    // Writes exactly one complete value at the current position of `writer`.
    virtual void write(Writer& writer, const T& value) const = 0;

    // Reads exactly one complete value. A format failure is returned as Result and the reader
    // is dead afterwards (ADR 0005).
    [[nodiscard]] virtual Result<T> read(Reader& reader) const = 0;

    // The value as a DOM tree: the default writes it and decodes the payload with Trusted
    // limits and no registry (the C# BJConverter<T>.ToValue).
    [[nodiscard]] Result<Value> toValue(const T& value) const
    {
        Writer writer{};
        write(writer, value);
        return decodeValue(writer.writtenBytes(), ReadLimits::Trusted);
    }

    // The value from a DOM tree: the default writes the tree and reads it back with Trusted
    // limits and no registry; trailing bytes are TrailingBytes (the C# FromValue).
    [[nodiscard]] Result<T> fromValue(const Value& value) const
    {
        const ByteVector bytes = encodeValue(value);
        Reader reader{bytes, ReadLimits::Trusted};
        Result<T> decoded = read(reader);
        if (!decoded)
        {
            return std::unexpected(decoded.error());
        }
        if (const Status status = reader.finish(); !status)
        {
            return std::unexpected(status.error());
        }
        return std::move(*decoded);
    }
};

} // namespace binjson2

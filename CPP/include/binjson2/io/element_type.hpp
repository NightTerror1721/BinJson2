#pragma once

// Element types of a typed array (spec/FORMAT.md, section 6). The stored byte mirrors the
// encoded elementType field, so a reader can cast the wire byte straight to this enum.
//
// It lives in its own header because both the writer and the reader name it; neither module
// owns the other.

#include <binjson2/core/types.hpp>

namespace binjson2 {

enum class ElementType : UInt8 {
    Bool = 0x01,
    Int = 0x02,
    Float32 = 0x03,
    Float64 = 0x04,
    String = 0x05,
    Guid = 0x06,
};

} // namespace binjson2

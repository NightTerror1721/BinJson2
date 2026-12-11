#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace binjson2 {

// Bytes and text. A byte is numeric because the format is numeric byte manipulation; see
// docs/decisions/0006-cpp-api-and-ownership.md, section 3.
using Byte = std::uint8_t;
using Bytes = std::span<const Byte>;
using MutableBytes = std::span<Byte>;
using ByteVector = std::vector<Byte>;
using String = std::string;
using StringView = std::string_view;

// Sizes and offsets used by the binary format.
using Size = std::size_t;
using Offset = std::uint64_t;

// Fixed-width format fields. Use these instead of raw int/long in the encoder and reader.
using Int8 = std::int8_t;
using Int16 = std::int16_t;
using Int32 = std::int32_t;
using Int64 = std::int64_t;
using UInt8 = std::uint8_t;
using UInt16 = std::uint16_t;
using UInt32 = std::uint32_t;
using UInt64 = std::uint64_t;
using Float32 = float;
using Float64 = double;

// A millisecond-resolution instant on the system clock. This is the canonical type of a
// timestamp (spec/FORMAT.md, section 8): the format's unit is whole milliseconds and this type
// covers the whole .NET DateTime range (years 1..9999) on every compiler, unlike
// std::chrono::system_clock::time_point whose duration is implementation-defined (1 ns in
// libstdc++, whose int64 range ends in year 2262, and 100 ns in MSVC). See ADR 0010 and
// Value::fromTimePoint/asTimePoint.
using TimePoint = std::chrono::sys_time<std::chrono::milliseconds>;

static_assert(sizeof(Byte) == 1);
static_assert(sizeof(Int8) == 1);
static_assert(sizeof(Int16) == 2);
static_assert(sizeof(Int32) == 4);
static_assert(sizeof(Int64) == 8);
static_assert(sizeof(UInt8) == 1);
static_assert(sizeof(UInt16) == 2);
static_assert(sizeof(UInt32) == 4);
static_assert(sizeof(UInt64) == 8);
static_assert(sizeof(Float32) == 4);
static_assert(sizeof(Float64) == 8);
static_assert(sizeof(Offset) == 8);

} // namespace binjson2

#pragma once

#include <cstddef>
#include <cstdint>

namespace vise::luau {

// Longest text a native's `str` return is read as; longer text is cut here.
inline constexpr std::size_t max_native_string_bytes = 4096u;

struct CStringRead {
    // False when there is no string to read: a null or impossible address, or memory that
    // stops being readable before a terminator turns up.
    bool ok = false;
    // Bytes copied, terminator not included. Equal to the room given when the text was cut.
    std::size_t length = 0;
};

// Copies the NUL-terminated string at `address` into `out` (at most `capacity` bytes, no
// terminator written) and never faults: the address comes from a native's return cell, so
// it may be null, stale, or not a pointer at all. Guard pages are not touched. Implemented
// for Windows and Linux; elsewhere nothing is readable.
CStringRead read_c_string(std::uint64_t address, char* out, std::size_t capacity) noexcept;

} // namespace vise::luau

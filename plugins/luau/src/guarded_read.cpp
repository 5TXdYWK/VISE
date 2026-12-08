#include "guarded_read.hpp"

#include <algorithm>
#include <cstring>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <sys/types.h>
#include <sys/uio.h>
#include <unistd.h>
#endif

namespace vise::luau {

#if defined(_WIN32) || defined(__linux__)

namespace {

// User-mode addresses data can live at. The first 64 KiB are never mapped on either
// platform, which also turns small integers mistaken for pointers into "nothing there".
constexpr std::uint64_t lowest_address = 0x10000u;
constexpr std::uint64_t highest_address = 0x00007FFFFFFEFFFFull;

// Copies up to `want` bytes starting at `cursor` and returns how many it copied: at least
// one, or zero when the first byte is not readable. It stops early at the end of the
// readable run it started in, so callers ask again for the rest.
#if defined(_WIN32)
std::size_t copy_some(std::uintptr_t cursor, char* out, std::size_t want) noexcept
{
    constexpr DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                               PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                               PAGE_EXECUTE_WRITECOPY;
    // Ask first: a guard page must not be touched (the read would take the guard away
    // from the thread that owns it), and this bounds the copy to one region.
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<const void*>(cursor), &mbi, sizeof(mbi)) == 0)
        return 0u;
    if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0u ||
        (mbi.Protect & readable) == 0u) {
        return 0u;
    }
    const std::uintptr_t region_end =
        reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    if (region_end <= cursor)
        return 0u;

    // Copy through the kernel, which fails instead of faulting if the region went away
    // between the question and the copy.
    const std::size_t count = std::min(want, static_cast<std::size_t>(region_end - cursor));
    SIZE_T copied = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(cursor), out, count,
                           &copied) ||
        copied != count) {
        return 0u;
    }
    return count;
}
#else
std::size_t copy_some(std::uintptr_t cursor, char* out, std::size_t want) noexcept
{
    // One page at a time: the kernel copies a request whole or not at all, so a request that
    // crossed into an unmapped page would lose the readable bytes before it.
    constexpr std::size_t page = 0x1000u;
    const std::size_t count =
        std::min(want, page - static_cast<std::size_t>(cursor & (page - 1u)));
    const iovec local{out, count};
    const iovec remote{reinterpret_cast<void*>(cursor), count};
    const ssize_t copied = process_vm_readv(getpid(), &local, 1, &remote, 1, 0);
    if (copied < 0 || static_cast<std::size_t>(copied) != count)
        return 0u;
    return count;
}
#endif

} // namespace

CStringRead read_c_string(std::uint64_t address, char* out, std::size_t capacity) noexcept
{
    if (!out || capacity == 0u || address < lowest_address || address > highest_address)
        return {};

    auto cursor = static_cast<std::uintptr_t>(address);
    std::size_t total = 0;
    while (total < capacity) {
        const std::size_t count = copy_some(cursor, out + total, capacity - total);
        if (count == 0u)
            return {};
        if (const void* end = std::memchr(out + total, 0, count))
            return {true, static_cast<std::size_t>(static_cast<const char*>(end) - out)};
        total += count;
        cursor += count;
    }
    return {true, capacity};
}

bool read_bytes(std::uint64_t address, void* out, std::size_t size) noexcept
{
    if (!out || size == 0u || address < lowest_address || address > highest_address ||
        size > highest_address - address + 1u) {
        return false;
    }

    auto cursor = static_cast<std::uintptr_t>(address);
    auto* to = static_cast<char*>(out);
    std::size_t total = 0;
    while (total < size) {
        const std::size_t count = copy_some(cursor, to + total, size - total);
        if (count == 0u)
            return false;
        total += count;
        cursor += count;
    }
    return true;
}

#else

CStringRead read_c_string(std::uint64_t, char*, std::size_t) noexcept
{
    return {};
}

bool read_bytes(std::uint64_t, void*, std::size_t) noexcept
{
    return false;
}

#endif

} // namespace vise::luau

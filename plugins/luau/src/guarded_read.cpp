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

// User-mode addresses a string can live at. The first 64 KiB are never mapped on either
// platform, which also turns small integers mistaken for pointers into "no string".
constexpr std::uint64_t lowest_address = 0x10000u;
constexpr std::uint64_t highest_address = 0x00007FFFFFFEFFFFull;

// Finds the terminator in the `count` bytes just copied to `out + total`.
bool terminated(const char* out, std::size_t total, std::size_t count, std::size_t& length) noexcept
{
    const void* end = std::memchr(out + total, 0, count);
    if (!end)
        return false;
    length = static_cast<std::size_t>(static_cast<const char*>(end) - out);
    return true;
}

} // namespace

#endif

#if defined(_WIN32)

CStringRead read_c_string(std::uint64_t address, char* out, std::size_t capacity) noexcept
{
    if (!out || capacity == 0u || address < lowest_address || address > highest_address)
        return {};

    constexpr DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                               PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                               PAGE_EXECUTE_WRITECOPY;
    const HANDLE self = GetCurrentProcess();
    auto cursor = static_cast<std::uintptr_t>(address);
    std::size_t total = 0;
    while (total < capacity) {
        // Ask first: a guard page must not be touched (the read would take the guard away
        // from the thread that owns it), and this bounds the copy to one region.
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<const void*>(cursor), &mbi, sizeof(mbi)) == 0)
            return {};
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0u ||
            (mbi.Protect & readable) == 0u) {
            return {};
        }
        const std::uintptr_t region_end =
            reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (region_end <= cursor)
            return {};

        // Copy through the kernel, which fails instead of faulting if the region went away
        // between the question and the copy.
        const std::size_t count =
            std::min(capacity - total, static_cast<std::size_t>(region_end - cursor));
        SIZE_T copied = 0;
        if (!ReadProcessMemory(self, reinterpret_cast<const void*>(cursor), out + total, count,
                               &copied) ||
            copied != count) {
            return {};
        }
        std::size_t length = 0;
        if (terminated(out, total, count, length))
            return {true, length};
        total += count;
        cursor += count;
    }
    return {true, capacity};
}

#elif defined(__linux__)

CStringRead read_c_string(std::uint64_t address, char* out, std::size_t capacity) noexcept
{
    if (!out || capacity == 0u || address < lowest_address || address > highest_address)
        return {};

    // One page at a time: the kernel copies a request whole or not at all, so a request that
    // crossed into an unmapped page would lose the readable bytes before it.
    constexpr std::size_t page = 0x1000u;
    const pid_t self = getpid();
    auto cursor = static_cast<std::uintptr_t>(address);
    std::size_t total = 0;
    while (total < capacity) {
        const std::size_t count =
            std::min(capacity - total, page - static_cast<std::size_t>(cursor & (page - 1u)));
        const iovec local{out + total, count};
        const iovec remote{reinterpret_cast<void*>(cursor), count};
        const ssize_t copied = process_vm_readv(self, &local, 1, &remote, 1, 0);
        if (copied < 0 || static_cast<std::size_t>(copied) != count)
            return {};
        std::size_t length = 0;
        if (terminated(out, total, count, length))
            return {true, length};
        total += count;
        cursor += count;
    }
    return {true, capacity};
}

#else

CStringRead read_c_string(std::uint64_t, char*, std::size_t) noexcept
{
    return {};
}

#endif

} // namespace vise::luau

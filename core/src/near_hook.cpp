#include <vise/near_hook.hpp>

#include <algorithm>
#include <cstring>
#include <string_view>

#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
#  define VISE_NEAR_HOOK_WIN64 1
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  define VISE_NEAR_HOOK_WIN64 0
#endif

namespace vise::core {
namespace {

void set_error(std::string* out_error, std::string_view message)
{
    if (out_error != nullptr)
        out_error->assign(message);
}

#if VISE_NEAR_HOOK_WIN64

constexpr std::size_t block_size = 4096u;
constexpr std::size_t stub_offset = 0u;
constexpr std::size_t trampoline_offset = 32u;
// A little under 2 GB either way, so every byte of the block is in rel32 range.
constexpr std::uintptr_t near_range = 0x7FF00000u;

void write_abs_jmp64(uint8_t* dst, std::uintptr_t address) noexcept
{
    // FF 25 00 00 00 00 <u64> : jmp qword ptr [rip + 0]
    dst[0] = 0xFFu;
    dst[1] = 0x25u;
    dst[2] = 0x00u;
    dst[3] = 0x00u;
    dst[4] = 0x00u;
    dst[5] = 0x00u;
    const uint64_t addr64 = static_cast<uint64_t>(address);
    std::memcpy(dst + 6u, &addr64, sizeof(addr64));
}

std::uintptr_t align_down(std::uintptr_t v, std::uintptr_t a) noexcept
{
    return v - (v % a);
}

std::uintptr_t align_up(std::uintptr_t v, std::uintptr_t a) noexcept
{
    return align_down(v + a - 1u, a);
}

void* try_alloc_at(std::uintptr_t addr) noexcept
{
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<void*>(addr), &mbi, sizeof(mbi)) == 0)
        return nullptr;
    if (mbi.State != MEM_FREE || mbi.RegionSize < block_size)
        return nullptr;
    return VirtualAlloc(reinterpret_cast<void*>(addr), block_size, MEM_RESERVE | MEM_COMMIT,
                        PAGE_READWRITE);
}

// Allocates block_size bytes within near_range of `target`: first below it,
// nearest first, then above it.
void* alloc_near(std::uintptr_t target) noexcept
{
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const std::uintptr_t gran = std::max<std::uintptr_t>(si.dwAllocationGranularity, 4096u);
    const auto app_min = reinterpret_cast<std::uintptr_t>(si.lpMinimumApplicationAddress);
    const auto app_max = reinterpret_cast<std::uintptr_t>(si.lpMaximumApplicationAddress);
    const std::uintptr_t lo = std::max<std::uintptr_t>(target > near_range ? target - near_range : 0u,
                                                       align_up(app_min, gran));
    const std::uintptr_t hi = std::min<std::uintptr_t>(target + near_range, app_max);

    std::uintptr_t addr = align_down(target, gran);
    while (addr >= lo + gran) {
        addr -= gran;
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<void*>(addr), &mbi, sizeof(mbi)) == 0)
            break;
        if (mbi.State == MEM_FREE) {
            if (void* p = try_alloc_at(addr))
                return p;
        } else {
            // Skip the rest of this allocation in one step.
            const auto alloc_base = reinterpret_cast<std::uintptr_t>(mbi.AllocationBase);
            if (alloc_base != 0u && alloc_base < addr)
                addr = align_up(alloc_base, gran);
        }
    }

    addr = align_up(target, gran);
    while (addr + block_size <= hi) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<void*>(addr), &mbi, sizeof(mbi)) == 0)
            break;
        if (mbi.State == MEM_FREE) {
            if (void* p = try_alloc_at(addr))
                return p;
            addr += gran;
        } else {
            const auto region_end =
                reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
            addr = std::max(align_up(region_end, gran), addr + gran);
        }
    }
    return nullptr;
}

// Replaces the 8-byte aligned word at `word_addr` if it still holds `expected`.
bool swap_code_word(std::uintptr_t word_addr, uint64_t expected, uint64_t desired) noexcept
{
    DWORD old_prot = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(word_addr), 8u, PAGE_EXECUTE_READWRITE, &old_prot))
        return false;
    const auto prior = static_cast<uint64_t>(InterlockedCompareExchange64(
        reinterpret_cast<volatile LONG64*>(word_addr), static_cast<LONG64>(desired),
        static_cast<LONG64>(expected)));
    DWORD restore_prot = 0;
    (void)VirtualProtect(reinterpret_cast<void*>(word_addr), 8u, old_prot, &restore_prot);
    (void)FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(word_addr), 8u);
    return prior == expected;
}

#endif // VISE_NEAR_HOOK_WIN64

} // namespace

NearHook::~NearHook() noexcept
{
    (void)uninstall();
}

bool NearHook::install(void* target,
                       void* detour,
                       void* context,
                       std::span<const uint8_t> expected_prologue,
                       std::size_t move_len,
                       std::string* out_error,
                       std::atomic<void*>* out_trampoline)
{
    if (out_error != nullptr)
        out_error->clear();

    if (installed_) {
        set_error(out_error, "near hook is already installed");
        return false;
    }
    if (target == nullptr) {
        set_error(out_error, "near hook target must not be null");
        return false;
    }
    if (detour == nullptr) {
        set_error(out_error, "near hook detour must not be null");
        return false;
    }
    if (move_len < min_move_len || move_len > max_move_len) {
        set_error(out_error, "near hook move_len must be between 5 and 16 bytes");
        return false;
    }
    if (expected_prologue.size() < move_len || expected_prologue.size() > 64u) {
        set_error(out_error, "near hook expected_prologue must be move_len to 64 bytes");
        return false;
    }

#if VISE_NEAR_HOOK_WIN64
    const auto target_addr = reinterpret_cast<std::uintptr_t>(target);
    const std::uintptr_t word_addr = target_addr & ~static_cast<std::uintptr_t>(7u);
    const std::size_t word_offset = target_addr - word_addr;
    if (word_offset + patch_len > 8u) {
        set_error(out_error, "near hook target's first 5 bytes must lie within one aligned 8-byte word");
        return false;
    }

    const auto* target_bytes = static_cast<const uint8_t*>(target);
    if (std::memcmp(target_bytes, expected_prologue.data(), expected_prologue.size()) != 0) {
        set_error(out_error, "near hook target prologue does not match expected bytes");
        return false;
    }

    void* block = alloc_near(target_addr);
    if (block == nullptr) {
        set_error(out_error, "no free memory within 2 GB of the near hook target");
        return false;
    }
    auto* block_bytes = static_cast<uint8_t*>(block);
    const auto stub_addr = reinterpret_cast<std::uintptr_t>(block_bytes + stub_offset);
    const auto disp64 = static_cast<int64_t>(stub_addr) - static_cast<int64_t>(target_addr + patch_len);
    if (disp64 < INT32_MIN || disp64 > INT32_MAX) {
        (void)VirtualFree(block, 0, MEM_RELEASE);
        set_error(out_error, "near hook stub is out of rel32 range");
        return false;
    }

    // Stub: mov rdx, context ; jmp [rip+0] -> detour
    uint8_t* stub = block_bytes + stub_offset;
    stub[0] = 0x48u;
    stub[1] = 0xBAu;
    const uint64_t ctx64 = static_cast<uint64_t>(reinterpret_cast<std::uintptr_t>(context));
    std::memcpy(stub + 2u, &ctx64, sizeof(ctx64));
    write_abs_jmp64(stub + 10u, reinterpret_cast<std::uintptr_t>(detour));

    // Trampoline: the moved instructions, then jmp [rip+0] -> target + move_len
    uint8_t* tramp = block_bytes + trampoline_offset;
    std::memcpy(tramp, target_bytes, move_len);
    write_abs_jmp64(tramp + move_len, target_addr + move_len);

    DWORD block_old_prot = 0;
    if (!VirtualProtect(block, block_size, PAGE_EXECUTE_READ, &block_old_prot)) {
        (void)VirtualFree(block, 0, MEM_RELEASE);
        set_error(out_error, "VirtualProtect failed for near hook stub");
        return false;
    }
    (void)FlushInstructionCache(GetCurrentProcess(), block, block_size);

    uint64_t original_word = 0;
    std::memcpy(&original_word, reinterpret_cast<const void*>(word_addr), sizeof(original_word));
    uint8_t word_bytes[8];
    std::memcpy(word_bytes, &original_word, sizeof(word_bytes));
    word_bytes[word_offset] = 0xE9u; // jmp rel32
    const auto disp32 = static_cast<int32_t>(disp64);
    std::memcpy(word_bytes + word_offset + 1u, &disp32, sizeof(disp32));
    uint64_t patched_word = 0;
    std::memcpy(&patched_word, word_bytes, sizeof(patched_word));

    void* const previous_trampoline =
        out_trampoline != nullptr ? out_trampoline->load(std::memory_order_acquire) : nullptr;
    if (out_trampoline != nullptr)
        out_trampoline->store(tramp, std::memory_order_release);

    if (!swap_code_word(word_addr, original_word, patched_word)) {
        if (out_trampoline != nullptr)
            out_trampoline->store(previous_trampoline, std::memory_order_release);
        (void)VirtualFree(block, 0, MEM_RELEASE);
        set_error(out_error, "near hook target changed while it was being patched");
        return false;
    }

    target_ = target;
    block_ = block;
    trampoline_ = tramp;
    original_word_ = original_word;
    patched_word_ = patched_word;
    installed_ = true;
    return true;
#else
    (void)context;
    (void)out_trampoline;
    set_error(out_error, "near hook is only supported on Windows x64");
    return false;
#endif
}

bool NearHook::uninstall() noexcept
{
    if (!installed_ || target_ == nullptr)
        return false;

#if VISE_NEAR_HOOK_WIN64
    const auto target_addr = reinterpret_cast<std::uintptr_t>(target_);
    const std::uintptr_t word_addr = target_addr & ~static_cast<std::uintptr_t>(7u);
    if (!swap_code_word(word_addr, patched_word_, original_word_))
        return false;

    // block_ stays allocated on purpose: see the class comment.
    target_ = nullptr;
    block_ = nullptr;
    trampoline_ = nullptr;
    original_word_ = 0;
    patched_word_ = 0;
    installed_ = false;
    return true;
#else
    return false;
#endif
}

void* NearHook::trampoline() const noexcept
{
    return trampoline_;
}

bool NearHook::installed() const noexcept
{
    return installed_;
}

} // namespace vise::core

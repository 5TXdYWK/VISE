#include "native_invoker.hpp"

#include "game_features.hpp"
#include "logger.hpp"
#include "process_memory.hpp"

#include <vise.hpp>

#include <Windows.h>
#include <TlHelp32.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>
#include <span>
#include <string>

namespace native_invoker {
namespace {

constexpr DWORD kGameTimestamp = 0x6AF783D4;
constexpr DWORD kGameImageSize = 0x0B06D000;
constexpr std::size_t kMaxQueuedActions = 256;
constexpr std::size_t kActionsPerScriptTick = 64;

// Minimal ABI-compatible mirror of vise_core_status_info_t for dynamic lookup
// via GetModuleHandleW(L"vise_core.dll") + GetProcAddress("vise_core_get_status").
struct ViseCoreStatusInfo {
    std::uint32_t size;
    std::int32_t state;
    std::uint32_t loaded_plugins;
    std::uint32_t failed_plugins;
    std::uint64_t matched_image_base;
    std::uint64_t tick_count;
    std::uint32_t luau_watch_active;
    std::uint32_t reserved;
};
constexpr std::uint32_t kViseCoreStatusImageBaseEnd = 32u;

std::atomic<const vise_host_api_v1*> g_host{nullptr};
std::atomic<bool> g_ready{false};

std::mutex g_queue_mutex;
std::mutex g_execution_mutex;
std::deque<std::function<void()>> g_queue;
std::array<std::function<void()>, kActionsPerScriptTick> g_drain_batch;

std::mutex g_status_mutex;
std::wstring g_status = L"VISE native bridge is not initialized.";

std::mutex g_game_image_mutex;
std::uintptr_t g_game_image_base{};

void bridged_handler_sentinel(CallContext*) noexcept {}

void set_status(std::wstring text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1,
        nullptr, 0, nullptr, nullptr);
    if (size > 1) {
        std::string utf8(static_cast<std::size_t>(size), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1,
            utf8.data(), size, nullptr, nullptr);
        utf8.resize(static_cast<std::size_t>(size - 1));
        gta6master_log::write(utf8);
    }
    std::lock_guard lock(g_status_mutex);
    g_status = std::move(text);
}

bool matches_game_image(std::uintptr_t base) noexcept {
    IMAGE_DOS_HEADER dos{};
    if (process_memory::read(base,
            std::span<char>(reinterpret_cast<char*>(&dos), sizeof(dos))) != nullptr) {
        return false;
    }
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 || dos.e_lfanew > 0xF00) {
        return false;
    }
    IMAGE_NT_HEADERS64 nt{};
    if (process_memory::read(base + static_cast<std::size_t>(dos.e_lfanew),
            std::span<char>(reinterpret_cast<char*>(&nt), sizeof(nt))) != nullptr) {
        return false;
    }
    return nt.Signature == IMAGE_NT_SIGNATURE &&
        nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
        nt.FileHeader.TimeDateStamp == kGameTimestamp &&
        nt.OptionalHeader.SizeOfImage == kGameImageSize;
}

std::uintptr_t query_vise_core_image_base() noexcept {
    const HMODULE core_module = GetModuleHandleW(L"vise_core.dll");
    if (!core_module) return 0;

    using GetStatusFn = int(VISE_CALL*)(ViseCoreStatusInfo*);
    const auto get_status = reinterpret_cast<GetStatusFn>(
        GetProcAddress(core_module, "vise_core_get_status"));
    if (!get_status) return 0;

    ViseCoreStatusInfo info{};
    info.size = sizeof(info);
    if (get_status(&info) && info.size >= kViseCoreStatusImageBaseEnd &&
        info.matched_image_base != 0u) {
        return static_cast<std::uintptr_t>(info.matched_image_base);
    }
    return 0;
}

std::uintptr_t scan_mapped_game_image() noexcept {
    const HANDLE snapshot = CreateToolhelp32Snapshot(
        TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (snapshot == INVALID_HANDLE_VALUE) return 0;

    MODULEENTRY32W module{};
    module.dwSize = sizeof(module);
    std::uintptr_t found{};
    for (BOOL more = Module32FirstW(snapshot, &module); more; more = Module32NextW(snapshot, &module)) {
        const auto base = reinterpret_cast<std::uintptr_t>(module.modBaseAddr);
        if (!matches_game_image(base)) continue;
        if (found) {
            found = 0;
            break;
        }
        found = base;
    }
    CloseHandle(snapshot);
    return found;
}

void drain_queue() noexcept {
    std::size_t batch_size = 0;
    {
        std::lock_guard lock(g_queue_mutex);
        while (batch_size < g_drain_batch.size() && !g_queue.empty()) {
            g_drain_batch[batch_size++] = std::move(g_queue.front());
            g_queue.pop_front();
        }
    }
    for (std::size_t i = 0; i < batch_size; ++i) {
        try {
            g_drain_batch[i]();
        } catch (...) {
            set_status(L"A queued game action failed.");
        }
        g_drain_batch[i] = {};
    }
}

} // namespace

bool attach_host(const vise_host_api_v1* host) noexcept {
    g_host.store(host, std::memory_order_release);
    const bool has_natives = host != nullptr && vise::Host(host).has_natives();
    g_ready.store(has_natives, std::memory_order_release);
    if (has_natives) {
        set_status(L"VISE ABI 1.1 native bridge ready.");
    } else {
        set_status(L"VISE host connected (natives unavailable in offline host).");
    }
    return has_natives;
}

void detach_host() noexcept {
    g_ready.store(false, std::memory_order_release);
    g_host.store(nullptr, std::memory_order_release);
    {
        std::lock_guard lock(g_queue_mutex);
        g_queue.clear();
    }
    {
        std::lock_guard lock(g_execution_mutex);
        for (auto& callback : g_drain_batch) callback = {};
    }
    {
        std::lock_guard lock(g_game_image_mutex);
        g_game_image_base = 0;
    }
    set_status(L"VISE native bridge stopped.");
}

void on_script_tick(double /*dt_seconds*/) noexcept {
    if (!g_ready.load(std::memory_order_acquire)) return;
    std::lock_guard lock(g_execution_mutex);
    if (!g_ready.load(std::memory_order_acquire)) return;
    drain_queue();
    game_features::tick();
}

bool invoke_raw(std::uint64_t hash, CallContext& context) noexcept {
    if (hash == 0u || !context.valid() || !g_ready.load(std::memory_order_acquire)) {
        return false;
    }
    const auto* host = g_host.load(std::memory_order_acquire);
    if (!host || !host->invoke_native) return false;

    const auto arg_count = context.argument_count();
    if (arg_count < 0 || static_cast<std::uint32_t>(arg_count) > VISE_NATIVE_MAX_ARGS) {
        return false;
    }

    vise_native_ctx_v1 call_ctx{};
    call_ctx.size = sizeof(vise_native_ctx_v1);
    call_ctx.arg_count = static_cast<std::uint32_t>(arg_count);
    call_ctx.return_count = 0u;
    call_ctx.flags = 0u;
    if (call_ctx.arg_count > 0u) {
        std::memcpy(call_ctx.args, context.argument_data(),
            static_cast<std::size_t>(call_ctx.arg_count) * sizeof(std::uint64_t));
    }

    const vise_status_t invoke_status = host->invoke_native(host->ctx, hash, &call_ctx);
    if (invoke_status != VISE_OK) return false;

    const std::uint32_t return_count = (std::min)(call_ctx.return_count, VISE_NATIVE_MAX_RETURNS);
    if (return_count > 0u) {
        std::memcpy(context.return_data(), call_ctx.returns,
            static_cast<std::size_t>(return_count) * sizeof(std::uint64_t));
    }
    return true;
}

Handler find_handler(std::uint64_t hash) noexcept {
    if (hash == 0u || !ready()) return nullptr;
    return &bridged_handler_sentinel;
}

bool initialize() {
    const auto* host = g_host.load(std::memory_order_acquire);
    if (!host) return false;
    return attach_host(host);
}

bool shutdown() {
    detach_host();
    return true;
}

bool ready() noexcept {
    if (!g_ready.load(std::memory_order_acquire)) return false;
    const auto* host = g_host.load(std::memory_order_acquire);
    return host != nullptr && host->invoke_native != nullptr;
}

std::uintptr_t game_image_base() {
    std::lock_guard lock(g_game_image_mutex);
    if (g_game_image_base != 0) return g_game_image_base;

    std::uintptr_t base = query_vise_core_image_base();
    if (!base) base = scan_mapped_game_image();
    g_game_image_base = base;
    return g_game_image_base;
}

std::size_t handler_count() noexcept {
    return ready() ? 1u : 0u;
}

std::wstring status() {
    std::lock_guard lock(g_status_mutex);
    return g_status;
}

bool queue(std::function<void()> callback) {
    if (!callback || !ready()) return false;
    bool full = false;
    {
        std::lock_guard lock(g_queue_mutex);
        if (!ready()) return false;
        full = g_queue.size() >= kMaxQueuedActions;
        if (!full) g_queue.push_back(std::move(callback));
    }
    if (full) set_status(L"The game action queue is full. Try again in a moment.");
    return !full;
}

} // namespace native_invoker

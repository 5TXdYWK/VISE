// VISE C++20 Native Mod Template
// Demonstrates ABI 1.1 plugin lifecycle (vise.hpp) with compile-time verified
// GTA VI 1.0.2.1 native hashes (vise_natives.hpp).
//
// Hotkeys (live runtime with "natives" capability):
//   F4 : Log live game clock and player coordinates
//   F8 : Snap game clock to Golden Hour (18:30)
//
// Safe on offline hosts (e.g. vise-sdk-host.exe): logs once and stays idle
// when the "natives" capability is not active.

#include <vise.hpp>
#include <vise_natives.hpp>

#include <array>
#include <cstdio>
#include <cstdint>
#include <string_view>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

constexpr int kVkF4 = 0x73;
constexpr int kVkF8 = 0x77;

struct ModState {
    vise::Host host{nullptr};
    vise_handle_t tick_handle{};
    bool logged_initial_status = false;
    bool f4_was_down = false;
    bool f8_was_down = false;
};

ModState g_state{};

bool is_key_down(int vk) noexcept
{
#ifdef _WIN32
    using GetAsyncKeyStateFn = SHORT(WINAPI*)(int);
    const HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    if (!user32)
        return false;
    const auto fn =
        reinterpret_cast<GetAsyncKeyStateFn>(::GetProcAddress(user32, "GetAsyncKeyState"));
    return fn != nullptr && (fn(vk) & 0x8000) != 0;
#else
    (void)vk;
    return false;
#endif
}

bool key_just_pressed(int vk, bool& was_down) noexcept
{
    const bool down = is_key_down(vk);
    const bool edge = down && !was_down;
    was_down = down;
    return edge;
}

vise::NativeHandle get_local_player_ped(const vise::Host& host) noexcept
{
    vise::NativeCall call{};
    call.push_i32(0); // Local single-player index
    if (host.invoke_native(vise::natives::PLAYER::GET_PLAYER_PED, call) != VISE_OK)
        return {};
    return call.return_handle();
}

bool get_entity_coords(const vise::Host& host, vise::NativeHandle entity, vise::Vec3& out_pos) noexcept
{
    vise::NativeCall call{};
    call.push_handle(entity);
    call.push_bool(true);
    if (host.invoke_native(vise::natives::ENTITY::GET_ENTITY_COORDS, call) != VISE_OK)
        return false;
    out_pos = call.return_vec3();
    return true;
}

bool get_clock_hm(const vise::Host& host, int32_t& out_hours, int32_t& out_minutes) noexcept
{
    vise::NativeCall hours_call{};
    vise::NativeCall minutes_call{};
    if (host.invoke_native(vise::natives::CLOCK::GET_CLOCK_HOURS, hours_call) != VISE_OK)
        return false;
    if (host.invoke_native(vise::natives::CLOCK::GET_CLOCK_MINUTES, minutes_call) != VISE_OK)
        return false;
    out_hours = hours_call.return_i32();
    out_minutes = minutes_call.return_i32();
    return true;
}

bool set_clock_time(const vise::Host& host, int32_t hour, int32_t minute, int32_t second) noexcept
{
    // GTA VI 1.0.2.1 CLOCK::SET_CLOCK_TIME signature: (i32, i32, i32, bool) -> void
    vise::NativeCall call{};
    call.push_i32(hour);
    call.push_i32(minute);
    call.push_i32(second);
    call.push_bool(false);
    return host.invoke_native(vise::natives::CLOCK::SET_CLOCK_TIME, call) == VISE_OK;
}

void log_live_snapshot(const vise::Host& host) noexcept
{
    int32_t hours = 0;
    int32_t minutes = 0;
    const bool has_clock = get_clock_hm(host, hours, minutes);

    const vise::NativeHandle ped = get_local_player_ped(host);
    vise::Vec3 pos{};
    const bool has_pos = ped.valid() && get_entity_coords(host, ped, pos);

    std::array<char, 192> buf{};
    int written = 0;
    if (has_clock && has_pos) {
        written = std::snprintf(buf.data(), buf.size(),
                                "cpp-native-mod: clock=%02d:%02d | pos=(%.2f, %.2f, %.2f)",
                                hours, minutes, pos.x, pos.y, pos.z);
    } else if (has_clock) {
        written = std::snprintf(buf.data(), buf.size(),
                                "cpp-native-mod: clock=%02d:%02d | player ped not ready",
                                hours, minutes);
    } else {
        written = std::snprintf(buf.data(), buf.size(),
                                "cpp-native-mod: natives active (waiting for world state)");
    }

    if (written > 0) {
        const auto len = static_cast<std::size_t>(written) < buf.size()
                             ? static_cast<std::size_t>(written)
                             : buf.size() - 1u;
        host.log(VISE_LOG_INFO, std::string_view(buf.data(), len));
    }
}

void VISE_CALL on_tick(void* /*user*/, double dt_seconds)
{
    if (dt_seconds <= 0.0)
        return;

    if (!g_state.host.has_natives()) {
        if (!g_state.logged_initial_status) {
            g_state.logged_initial_status = true;
            g_state.host.log(VISE_LOG_INFO,
                             "cpp-native-mod: tick active (offline mode, natives unavailable)");
        }
        return;
    }

    if (!g_state.logged_initial_status) {
        g_state.logged_initial_status = true;
        log_live_snapshot(g_state.host);
    }

    if (key_just_pressed(kVkF4, g_state.f4_was_down))
        log_live_snapshot(g_state.host);

    if (key_just_pressed(kVkF8, g_state.f8_was_down)) {
        if (set_clock_time(g_state.host, 18, 30, 0)) {
            g_state.host.log(VISE_LOG_INFO, "cpp-native-mod: clock set to 18:30 (Golden Hour)");
        } else {
            g_state.host.log(VISE_LOG_WARN, "cpp-native-mod: CLOCK::SET_CLOCK_TIME failed");
        }
    }
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    const vise::Host api(host);
    if (const auto status = api.check(); status != VISE_OK)
        return status;
    if (g_state.host)
        return VISE_ERR_ALREADY_REGISTERED;
    if (!api.has_capability("script_tick"))
        return VISE_ERR_NOT_SUPPORTED;
    if (const auto status = vise::fill_info(info, "cpp-native-mod", "0.1.0", "VISE");
        status != VISE_OK) {
        return status;
    }

    vise_handle_t handle{};
    if (const auto status = api.register_tick(&on_tick, nullptr, &handle); status != VISE_OK)
        return status;

    g_state.host = api;
    g_state.tick_handle = handle;
    g_state.logged_initial_status = false;
    g_state.f4_was_down = false;
    g_state.f8_was_down = false;

    std::array<char, 128> init_msg{};
    const int written = std::snprintf(
        init_msg.data(), init_msg.size(),
        "cpp-native-mod: initialized (catalog build %s, %zu natives)",
        vise::natives::kBuild, vise::natives::kNativeCount);
    if (written > 0) {
        const auto len = static_cast<std::size_t>(written) < init_msg.size()
                             ? static_cast<std::size_t>(written)
                             : init_msg.size() - 1u;
        api.log(VISE_LOG_INFO, std::string_view(init_msg.data(), len));
    }
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    if (!g_state.host || g_state.host.get() != host)
        return;

    if (vise_handle_valid(g_state.tick_handle) &&
        g_state.host.unregister_tick(g_state.tick_handle) == VISE_OK) {
        g_state.host.log(VISE_LOG_INFO, "cpp-native-mod: shutdown complete");
    }

    g_state = ModState{};
}

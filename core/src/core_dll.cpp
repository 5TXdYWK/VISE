#include <vise/core_config.hpp>
#include <vise/core_runtime.h>
#include <vise/fault_guard.hpp>
#include <vise/inline_hook.hpp>
#include <vise/native_registry.hpp>
#include <vise/offline_core.hpp>
#include <vise/process_scanner.hpp>
#include <vise/profile.hpp>
#include <vise.hpp>
#include <vise_luau.h>

#if defined(VISE_CORE_HAS_DX12_OVERLAY) && VISE_CORE_HAS_DX12_OVERLAY
#  include <vise/dx12_imgui_overlay.hpp>
#  include <imgui.h>
#endif

#include <offline_plugin_manager.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>
#if defined(_MSC_VER)
#  include <intrin.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

static_assert(offsetof(vise_core_status_info_t, tick_count) == VISE_CORE_STATUS_INFO_V1_SIZE);
static_assert(sizeof(vise_core_status_info_t) == 40u);

namespace {

HMODULE g_core_module = nullptr;

std::atomic<int32_t> g_state{VISE_CORE_STOPPED};
std::atomic<uint32_t> g_loaded_plugins{0u};
std::atomic<uint32_t> g_failed_plugins{0u};
std::atomic<uint64_t> g_matched_image_base{0u};
std::atomic<uint64_t> g_tick_count{0u};
std::atomic<uint32_t> g_luau_watch_active{0u};

struct Gta6NativeCallCtx {
    uint64_t* args;
    uint64_t* result;
    int32_t arg_count;
    int32_t reserved;
};

using Gta6NativeHandlerFn = void (*)(Gta6NativeCallCtx*);
using Gta6ScriptInterpFn = void (*)(void*);

std::mutex g_core_dispatch_mutex{};

#if defined(VISE_CORE_HAS_DX12_OVERLAY) && VISE_CORE_HAS_DX12_OVERLAY

enum class TrainerActionKind : uint8_t {
    set_godmode,
    set_never_wanted,
    set_infinite_ammo,
    set_freeze_position,
    set_ragdoll_off,
    heal_player,
    teleport_waypoint,
    nudge_up,
    teleport_coords,
    repair_vehicle,
    boost_vehicle,
    stop_vehicle,
    explode_vehicle,
    set_vehicle_engine,
    set_clock_time,
    set_pause_clock,
    set_time_scale,
    set_weather,
};

struct TrainerAction {
    TrainerActionKind kind = TrainerActionKind::heal_player;
    bool flag = false;
    int32_t i0 = 0;
    float f0 = 0.0f;
    float f1 = 0.0f;
    float f2 = 0.0f;
    char text[32]{};
};

struct LiveOverlayState {
    // Immutable metadata populated before overlay install.
    std::string matched_build;
    uint32_t verified_natives = 0u;
    std::vector<std::string> loaded_plugin_names;

    // Telemetry updated on the script thread and read on the DX12 render thread.
    std::atomic<bool> has_clock{false};
    std::atomic<int32_t> clock_hour{0};
    std::atomic<int32_t> clock_minute{0};
    std::atomic<bool> has_coords{false};
    std::atomic<float> pos_x{0.0f};
    std::atomic<float> pos_y{0.0f};
    std::atomic<float> pos_z{0.0f};
    std::atomic<bool> in_vehicle{false};

    // Thread-safe action queue: DX12 render thread -> GTA VI script thread.
    std::mutex queue_mutex;
    std::vector<TrainerAction> pending_actions;

    // Human-readable feedback string shown in the menu footer.
    std::mutex status_mutex;
    std::string last_status = "Ready (press Insert to toggle)";

    // Render-thread-only UI widget state.
    bool godmode = false;
    bool never_wanted = false;
    bool infinite_ammo = false;
    bool freeze_position = false;
    bool ragdoll_off = false;
    bool engine_on = true;
    bool clock_paused = false;
    int clock_hour_slider = 12;
    float time_scale_slider = 1.0f;
    float tp_x = 0.0f;
    float tp_y = 0.0f;
    float tp_z = 30.0f;
    bool tp_coords_seeded = false;

    void enqueue(const TrainerAction& action)
    {
        std::lock_guard<std::mutex> lock(queue_mutex);
        if (pending_actions.size() < 64u)
            pending_actions.push_back(action);
    }

    void drain_into(std::vector<TrainerAction>& out)
    {
        out.clear();
        std::lock_guard<std::mutex> lock(queue_mutex);
        if (!pending_actions.empty())
            out.swap(pending_actions);
    }

    void set_status(std::string_view msg)
    {
        std::lock_guard<std::mutex> lock(status_mutex);
        last_status.assign(msg.data(), msg.size());
    }

    std::string status_copy()
    {
        std::lock_guard<std::mutex> lock(status_mutex);
        return last_status;
    }
};

struct EntityHandle {
    uint64_t lo = 0u;
    uint64_t hi = 0u;

    bool valid() const noexcept
    {
        return lo != 0u || hi != 0u;
    }
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

void push_handle(vise::core::NativeCallContext& ctx, EntityHandle handle) noexcept
{
    (void)ctx.push_u64(handle.lo);
    (void)ctx.push_u64(handle.hi);
}

void push_bool(vise::core::NativeCallContext& ctx, bool value) noexcept
{
    (void)ctx.push_u64(value ? 1u : 0u);
}

void push_u32(vise::core::NativeCallContext& ctx, uint32_t value) noexcept
{
    (void)ctx.push_u64(static_cast<uint64_t>(value));
}

void push_vec3(vise::core::NativeCallContext& ctx, Vec3 value) noexcept
{
    const uint64_t lo = static_cast<uint64_t>(std::bit_cast<uint32_t>(value.x)) |
                        (static_cast<uint64_t>(std::bit_cast<uint32_t>(value.y)) << 32u);
    const uint64_t hi = static_cast<uint64_t>(std::bit_cast<uint32_t>(value.z));
    (void)ctx.push_u64(lo);
    (void)ctx.push_u64(hi);
}

EntityHandle read_handle(const vise::core::NativeCallContext& ctx) noexcept
{
    return EntityHandle{ctx.return_u64(0u), ctx.return_u64(1u)};
}

Vec3 read_vec3(const vise::core::NativeCallContext& ctx) noexcept
{
    const uint64_t lo = ctx.return_u64(0u);
    const uint64_t hi = ctx.return_u64(1u);
    return Vec3{
        std::bit_cast<float>(static_cast<uint32_t>(lo & 0xFFFFFFFFu)),
        std::bit_cast<float>(static_cast<uint32_t>((lo >> 32u) & 0xFFFFFFFFu)),
        std::bit_cast<float>(static_cast<uint32_t>(hi & 0xFFFFFFFFu)),
    };
}

vise_status_t invoke_named(const vise::core::NativeRegistry& registry,
                           std::string_view name,
                           vise::core::NativeCallContext& ctx) noexcept
{
    const auto hash = registry.find_hash_by_name(name);
    if (!hash.has_value())
        return VISE_ERR_NOT_FOUND;
    return registry.invoke(*hash, ctx);
}

EntityHandle get_player_ped(const vise::core::NativeRegistry& registry) noexcept
{
    vise::core::NativeCallContext ctx{};
    if (invoke_named(registry, "PLAYER::PLAYER_PED_ID", ctx) != VISE_OK)
        return {};
    return read_handle(ctx);
}

EntityHandle get_player_vehicle(const vise::core::NativeRegistry& registry,
                                EntityHandle ped) noexcept
{
    if (!ped.valid())
        return {};
    if (const auto hash = registry.find_hash_by_name("PED::GET_VEHICLE_PED_IS_IN");
        hash.has_value()) {
        vise::core::NativeCallContext ctx{};
        push_handle(ctx, ped);
        push_bool(ctx, false);
        if (registry.invoke(*hash, ctx) == VISE_OK)
            return read_handle(ctx);
    }
    if (const auto hash = registry.find_hash_by_name("PED::GET_VEHICLE_PED_IS_USING");
        hash.has_value()) {
        vise::core::NativeCallContext ctx{};
        push_handle(ctx, ped);
        if (registry.invoke(*hash, ctx) == VISE_OK)
            return read_handle(ctx);
    }
    return {};
}

vise_status_t teleport_entity(const vise::core::NativeRegistry& registry,
                              EntityHandle entity,
                              float x,
                              float y,
                              float z) noexcept
{
    vise::core::NativeCallContext ctx{};
    push_handle(ctx, entity);
    push_vec3(ctx, Vec3{x, y, z});
    push_bool(ctx, false);
    push_bool(ctx, false);
    push_bool(ctx, false);
    (void)ctx.push_f32(0.0f);
    return invoke_named(registry, "ENTITY::SET_ENTITY_COORDS_NO_OFFSET", ctx);
}

void poll_live_telemetry(const vise::core::NativeRegistry& registry,
                         LiveOverlayState& state) noexcept
{
    {
        vise::core::NativeCallContext h_ctx{};
        vise::core::NativeCallContext m_ctx{};
        if (invoke_named(registry, "CLOCK::GET_CLOCK_HOURS", h_ctx) == VISE_OK &&
            invoke_named(registry, "CLOCK::GET_CLOCK_MINUTES", m_ctx) == VISE_OK) {
            state.clock_hour.store(h_ctx.return_i32(0u), std::memory_order_relaxed);
            state.clock_minute.store(m_ctx.return_i32(0u), std::memory_order_relaxed);
            state.has_clock.store(true, std::memory_order_release);
        }
    }

    const EntityHandle ped = get_player_ped(registry);
    if (!ped.valid())
        return;

    {
        vise::core::NativeCallContext pos_ctx{};
        push_handle(pos_ctx, ped);
        push_bool(pos_ctx, true);
        if (invoke_named(registry, "ENTITY::GET_ENTITY_COORDS", pos_ctx) == VISE_OK) {
            const Vec3 pos = read_vec3(pos_ctx);
            state.pos_x.store(pos.x, std::memory_order_relaxed);
            state.pos_y.store(pos.y, std::memory_order_relaxed);
            state.pos_z.store(pos.z, std::memory_order_relaxed);
            state.has_coords.store(true, std::memory_order_release);
        }
    }

    const EntityHandle veh = get_player_vehicle(registry, ped);
    state.in_vehicle.store(veh.valid(), std::memory_order_relaxed);
}

using OverlayLogFn = void (*)(void*, vise_log_level_t, std::string_view);

void execute_trainer_action(const vise::core::NativeRegistry& registry,
                            const TrainerAction& action,
                            LiveOverlayState& state,
                            OverlayLogFn log_fn,
                            void* log_ctx)
{
    const auto report = [&](vise_log_level_t level, std::string_view msg) {
        state.set_status(msg);
        if (log_fn != nullptr)
            log_fn(log_ctx, level, std::string("overlay: ") + std::string(msg));
    };

    switch (action.kind) {
    case TrainerActionKind::set_godmode: {
        const EntityHandle ped = get_player_ped(registry);
        if (!ped.valid()) {
            report(VISE_LOG_WARN, "Godmode skipped: invalid player ped");
            return;
        }
        vise::core::NativeCallContext ctx{};
        push_handle(ctx, ped);
        push_bool(ctx, action.flag);
        const vise_status_t st = invoke_named(registry, "ENTITY::SET_ENTITY_INVINCIBLE", ctx);
        if (st == VISE_OK)
            report(VISE_LOG_INFO, action.flag ? "Godmode: ON" : "Godmode: OFF");
        else
            report(VISE_LOG_WARN, std::string("Godmode failed: ") + vise_status_name(st));
        break;
    }
    case TrainerActionKind::set_never_wanted: {
        vise::core::NativeCallContext max_ctx{};
        (void)max_ctx.push_i32(action.flag ? 0 : 6);
        const vise_status_t st = invoke_named(registry, "PLAYER::SET_MAX_WANTED_LEVEL", max_ctx);
        const EntityHandle ped = get_player_ped(registry);
        if (ped.valid()) {
            vise::core::NativeCallContext ign_ctx{};
            push_handle(ign_ctx, ped);
            push_bool(ign_ctx, action.flag);
            (void)invoke_named(registry, "PLAYER::SET_POLICE_IGNORE_PLAYER", ign_ctx);
            if (action.flag) {
                vise::core::NativeCallContext clr_ctx{};
                push_handle(clr_ctx, ped);
                (void)clr_ctx.push_i32(0);
                (void)invoke_named(registry, "PLAYER::SET_PLAYER_WANTED_LEVEL", clr_ctx);
            }
        }
        if (st == VISE_OK)
            report(VISE_LOG_INFO, action.flag ? "Never Wanted: ON" : "Never Wanted: OFF");
        else
            report(VISE_LOG_WARN, std::string("Never Wanted failed: ") + vise_status_name(st));
        break;
    }
    case TrainerActionKind::set_infinite_ammo: {
        const EntityHandle ped = get_player_ped(registry);
        if (!ped.valid()) {
            report(VISE_LOG_WARN, "Infinite Ammo skipped: invalid player ped");
            return;
        }
        vise::core::NativeCallContext all_ctx{};
        push_handle(all_ctx, ped);
        push_bool(all_ctx, action.flag);
        const vise_status_t st1 =
            invoke_named(registry, "WEAPON::_SET_PED_INFINITE_AMMO_ALL", all_ctx);

        vise::core::NativeCallContext clip_ctx{};
        push_handle(clip_ctx, ped);
        push_bool(clip_ctx, action.flag);
        const vise_status_t st2 =
            invoke_named(registry, "WEAPON::_SET_PED_INFINITE_AMMO_CLIP", clip_ctx);

        if (st1 == VISE_OK || st2 == VISE_OK)
            report(VISE_LOG_INFO, action.flag ? "Infinite Ammo: ON" : "Infinite Ammo: OFF");
        else
            report(VISE_LOG_WARN, std::string("Infinite Ammo failed: ") + vise_status_name(st1));
        break;
    }
    case TrainerActionKind::set_freeze_position: {
        const EntityHandle ped = get_player_ped(registry);
        if (!ped.valid()) {
            report(VISE_LOG_WARN, "Freeze Position skipped: invalid player ped");
            return;
        }
        vise::core::NativeCallContext ctx{};
        push_handle(ctx, ped);
        push_bool(ctx, action.flag);
        const vise_status_t st = invoke_named(registry, "ENTITY::FREEZE_ENTITY_POSITION", ctx);
        if (st == VISE_OK)
            report(VISE_LOG_INFO, action.flag ? "Freeze Position: ON" : "Freeze Position: OFF");
        else
            report(VISE_LOG_WARN, std::string("Freeze Position failed: ") + vise_status_name(st));
        break;
    }
    case TrainerActionKind::set_ragdoll_off: {
        const EntityHandle ped = get_player_ped(registry);
        if (!ped.valid()) {
            report(VISE_LOG_WARN, "Ragdoll Off skipped: invalid player ped");
            return;
        }
        vise::core::NativeCallContext ctx{};
        push_handle(ctx, ped);
        push_bool(ctx, !action.flag);
        const vise_status_t st = invoke_named(registry, "PED::SET_PED_CAN_RAGDOLL", ctx);
        if (st == VISE_OK)
            report(VISE_LOG_INFO, action.flag ? "Ragdoll: DISABLED" : "Ragdoll: ENABLED");
        else
            report(VISE_LOG_WARN, std::string("Ragdoll toggle failed: ") + vise_status_name(st));
        break;
    }
    case TrainerActionKind::heal_player: {
        const EntityHandle ped = get_player_ped(registry);
        if (!ped.valid()) {
            report(VISE_LOG_WARN, "Heal skipped: invalid player ped");
            return;
        }
        int32_t max_hp = 200;
        {
            vise::core::NativeCallContext max_ctx{};
            push_handle(max_ctx, ped);
            if (invoke_named(registry, "PED::GET_PED_MAX_HEALTH", max_ctx) == VISE_OK) {
                const int32_t queried = max_ctx.return_i32(0u);
                if (queried > 0)
                    max_hp = queried;
            }
        }
        vise::core::NativeCallContext set_ctx{};
        push_handle(set_ctx, ped);
        (void)set_ctx.push_i32(max_hp);
        (void)set_ctx.push_i32(0);
        const vise_status_t st = invoke_named(registry, "ENTITY::SET_ENTITY_HEALTH", set_ctx);
        if (st == VISE_OK)
            report(VISE_LOG_INFO, "Healed player to " + std::to_string(max_hp) + " HP");
        else
            report(VISE_LOG_WARN, std::string("Heal failed: ") + vise_status_name(st));
        break;
    }
    case TrainerActionKind::teleport_waypoint: {
        const EntityHandle ped = get_player_ped(registry);
        if (!ped.valid()) {
            report(VISE_LOG_WARN, "Waypoint TP skipped: invalid player ped");
            return;
        }
        vise::core::NativeCallContext act_ctx{};
        if (invoke_named(registry, "MAP::IS_WAYPOINT_ACTIVE", act_ctx) != VISE_OK ||
            act_ctx.return_u64(0u) == 0u) {
            report(VISE_LOG_INFO, "No active map waypoint");
            return;
        }
        vise::core::NativeCallContext wp_ctx{};
        const vise_status_t wp_st = invoke_named(registry, "MAP::_GET_WAYPOINT_COORDS", wp_ctx);
        if (wp_st != VISE_OK) {
            report(VISE_LOG_WARN, std::string("Waypoint read failed: ") + vise_status_name(wp_st));
            return;
        }
        const Vec3 wp = read_vec3(wp_ctx);
        const float target_z = (wp.z > 1.0f) ? (wp.z + 1.5f) : 35.0f;
        const EntityHandle veh = get_player_vehicle(registry, ped);
        const EntityHandle target = veh.valid() ? veh : ped;
        const vise_status_t tp_st = teleport_entity(registry, target, wp.x, wp.y, target_z);
        if (tp_st == VISE_OK) {
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "Teleported to waypoint (%.1f, %.1f, %.1f)",
                          wp.x, wp.y, target_z);
            report(VISE_LOG_INFO, buf);
        } else {
            report(VISE_LOG_WARN, std::string("Waypoint TP failed: ") + vise_status_name(tp_st));
        }
        break;
    }
    case TrainerActionKind::nudge_up: {
        const EntityHandle ped = get_player_ped(registry);
        if (!ped.valid()) {
            report(VISE_LOG_WARN, "Nudge skipped: invalid player ped");
            return;
        }
        const EntityHandle veh = get_player_vehicle(registry, ped);
        const EntityHandle target = veh.valid() ? veh : ped;
        vise::core::NativeCallContext pos_ctx{};
        push_handle(pos_ctx, target);
        push_bool(pos_ctx, true);
        const vise_status_t pos_st = invoke_named(registry, "ENTITY::GET_ENTITY_COORDS", pos_ctx);
        if (pos_st != VISE_OK) {
            report(VISE_LOG_WARN, std::string("Coords read failed: ") + vise_status_name(pos_st));
            return;
        }
        const Vec3 pos = read_vec3(pos_ctx);
        const float target_z = pos.z + action.f0;
        const vise_status_t tp_st = teleport_entity(registry, target, pos.x, pos.y, target_z);
        if (tp_st == VISE_OK) {
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "Nudged +%.1fm -> (%.1f, %.1f, %.1f)",
                          action.f0, pos.x, pos.y, target_z);
            report(VISE_LOG_INFO, buf);
        } else {
            report(VISE_LOG_WARN, std::string("Nudge failed: ") + vise_status_name(tp_st));
        }
        break;
    }
    case TrainerActionKind::teleport_coords: {
        const EntityHandle ped = get_player_ped(registry);
        if (!ped.valid()) {
            report(VISE_LOG_WARN, "Teleport skipped: invalid player ped");
            return;
        }
        const EntityHandle veh = get_player_vehicle(registry, ped);
        const EntityHandle target = veh.valid() ? veh : ped;
        const vise_status_t tp_st =
            teleport_entity(registry, target, action.f0, action.f1, action.f2);
        if (tp_st == VISE_OK) {
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "Teleported to (%.1f, %.1f, %.1f)",
                          action.f0, action.f1, action.f2);
            report(VISE_LOG_INFO, buf);
        } else {
            report(VISE_LOG_WARN, std::string("Teleport failed: ") + vise_status_name(tp_st));
        }
        break;
    }
    case TrainerActionKind::repair_vehicle: {
        const EntityHandle ped = get_player_ped(registry);
        const EntityHandle veh = get_player_vehicle(registry, ped);
        if (!veh.valid()) {
            report(VISE_LOG_INFO, "Player is not in a vehicle");
            return;
        }
        vise::core::NativeCallContext ctx{};
        push_handle(ctx, veh);
        const vise_status_t st = invoke_named(registry, "VEHICLE::SET_VEHICLE_FIXED", ctx);
        if (st == VISE_OK)
            report(VISE_LOG_INFO, "Vehicle repaired");
        else
            report(VISE_LOG_WARN, std::string("Vehicle repair failed: ") + vise_status_name(st));
        break;
    }
    case TrainerActionKind::boost_vehicle: {
        const EntityHandle ped = get_player_ped(registry);
        const EntityHandle veh = get_player_vehicle(registry, ped);
        if (!veh.valid()) {
            report(VISE_LOG_INFO, "Player is not in a vehicle");
            return;
        }
        vise::core::NativeCallContext ctx{};
        push_handle(ctx, veh);
        (void)ctx.push_f32(action.f0);
        push_bool(ctx, false);
        const vise_status_t st = invoke_named(registry, "VEHICLE::SET_VEHICLE_FORWARD_SPEED", ctx);
        if (st == VISE_OK)
            report(VISE_LOG_INFO, "Vehicle boosted +45 m/s");
        else
            report(VISE_LOG_WARN, std::string("Vehicle boost failed: ") + vise_status_name(st));
        break;
    }
    case TrainerActionKind::stop_vehicle: {
        const EntityHandle ped = get_player_ped(registry);
        const EntityHandle veh = get_player_vehicle(registry, ped);
        if (!veh.valid()) {
            report(VISE_LOG_INFO, "Player is not in a vehicle");
            return;
        }
        vise::core::NativeCallContext ctx{};
        push_handle(ctx, veh);
        (void)ctx.push_f32(0.1f);
        (void)ctx.push_i32(1);
        push_bool(ctx, false);
        const vise_status_t st = invoke_named(registry, "VEHICLE::BRING_VEHICLE_TO_HALT", ctx);
        if (st == VISE_OK)
            report(VISE_LOG_INFO, "Vehicle halted");
        else
            report(VISE_LOG_WARN, std::string("Stop vehicle failed: ") + vise_status_name(st));
        break;
    }
    case TrainerActionKind::explode_vehicle: {
        const EntityHandle ped = get_player_ped(registry);
        const EntityHandle veh = get_player_vehicle(registry, ped);
        if (!veh.valid()) {
            report(VISE_LOG_INFO, "Player is not in a vehicle");
            return;
        }
        vise::core::NativeCallContext ctx{};
        push_handle(ctx, veh);
        push_bool(ctx, true);
        push_bool(ctx, false);
        const vise_status_t st = invoke_named(registry, "VEHICLE::EXPLODE_VEHICLE", ctx);
        if (st == VISE_OK)
            report(VISE_LOG_INFO, "Vehicle exploded");
        else
            report(VISE_LOG_WARN, std::string("Explode vehicle failed: ") + vise_status_name(st));
        break;
    }
    case TrainerActionKind::set_vehicle_engine: {
        const EntityHandle ped = get_player_ped(registry);
        const EntityHandle veh = get_player_vehicle(registry, ped);
        if (!veh.valid()) {
            report(VISE_LOG_INFO, "Player is not in a vehicle");
            return;
        }
        vise::core::NativeCallContext ctx{};
        push_handle(ctx, veh);
        push_bool(ctx, action.flag);
        push_bool(ctx, true);
        push_bool(ctx, false);
        const vise_status_t st = invoke_named(registry, "VEHICLE::SET_VEHICLE_ENGINE_ON", ctx);
        if (st == VISE_OK)
            report(VISE_LOG_INFO, action.flag ? "Engine: ON" : "Engine: OFF");
        else
            report(VISE_LOG_WARN, std::string("Engine toggle failed: ") + vise_status_name(st));
        break;
    }
    case TrainerActionKind::set_clock_time: {
        const int32_t hour = std::clamp(action.i0, 0, 23);
        vise::core::NativeCallContext ctx{};
        (void)ctx.push_i32(hour);
        (void)ctx.push_i32(0);
        (void)ctx.push_i32(0);
        push_bool(ctx, false);
        const vise_status_t st = invoke_named(registry, "CLOCK::SET_CLOCK_TIME", ctx);
        if (st == VISE_OK) {
            char buf[64]{};
            std::snprintf(buf, sizeof(buf), "Clock set to %02d:00", hour);
            report(VISE_LOG_INFO, buf);
        } else {
            report(VISE_LOG_WARN, std::string("Clock set failed: ") + vise_status_name(st));
        }
        break;
    }
    case TrainerActionKind::set_pause_clock: {
        vise::core::NativeCallContext ctx{};
        push_bool(ctx, action.flag);
        const vise_status_t st = invoke_named(registry, "CLOCK::PAUSE_CLOCK", ctx);
        if (st == VISE_OK)
            report(VISE_LOG_INFO, action.flag ? "Clock: PAUSED" : "Clock: RUNNING");
        else
            report(VISE_LOG_WARN, std::string("Clock pause failed: ") + vise_status_name(st));
        break;
    }
    case TrainerActionKind::set_time_scale: {
        const float scale = std::clamp(action.f0, 0.1f, 1.5f);
        vise::core::NativeCallContext ctx{};
        (void)ctx.push_f32(scale);
        const vise_status_t st = invoke_named(registry, "MISC::SET_TIME_SCALE", ctx);
        if (st == VISE_OK) {
            char buf[64]{};
            std::snprintf(buf, sizeof(buf), "Time scale -> %.2fx", scale);
            report(VISE_LOG_INFO, buf);
        } else {
            report(VISE_LOG_WARN, std::string("Time scale failed: ") + vise_status_name(st));
        }
        break;
    }
    case TrainerActionKind::set_weather: {
        const std::string_view weather_name(action.text);
        const uint32_t weather_hash = vise::core::joaat(weather_name);
        vise::core::NativeCallContext ctx{};
        push_u32(ctx, weather_hash);
        push_bool(ctx, true);
        push_bool(ctx, true);
        push_bool(ctx, true);
        (void)ctx.push_f32(0.0f);
        push_bool(ctx, false);
        push_bool(ctx, false);
        const vise_status_t st = invoke_named(registry, "MISC::SET_WEATHER_TYPE", ctx);
        if (st == VISE_OK)
            report(VISE_LOG_INFO, "Weather -> " + std::string(weather_name));
        else
            report(VISE_LOG_WARN, std::string("Weather set failed: ") + vise_status_name(st));
        break;
    }
    }
}

void drain_trainer_actions(const vise::core::NativeRegistry& registry,
                           LiveOverlayState& state,
                           OverlayLogFn log_fn,
                           void* log_ctx)
{
    std::vector<TrainerAction> batch;
    state.drain_into(batch);
    for (const auto& action : batch) {
        execute_trainer_action(registry, action, state, log_fn, log_ctx);
    }
}

void observe_plugin_ui_tab(void* ctx, vise_str_view_t tab_name) noexcept
{
    auto* count = static_cast<uint32_t*>(ctx);
    if (count != nullptr)
        ++(*count);
    if (tab_name.data != nullptr && tab_name.len > 0u) {
        ImGui::SeparatorText(std::string(tab_name.data, tab_name.len).c_str());
    }
}

void render_vise_mod_menu(vise::core::Dx12ImGuiOverlay& overlay,
                          vise::offline::Core& core,
                          LiveOverlayState& state)
{
    ImGui::SetNextWindowPos(ImVec2(28.0f, 28.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(540.0f, 410.0f), ImGuiCond_FirstUseEver);

    bool open = true;
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse;
    if (ImGui::Begin("VISE — GTA VI Mod Menu", &open, flags)) {
        ImGui::TextColored(ImVec4(0.42f, 0.75f, 1.00f, 1.00f), "VISE 0.1.0");
        ImGui::SameLine();
        ImGui::TextDisabled("| Build %s | Toggle: Insert",
                            state.matched_build.empty() ? "unknown" : state.matched_build.c_str());
        ImGui::Separator();

        if (ImGui::BeginTabBar("ViseMainTabBar")) {
            if (ImGui::BeginTabItem("Status & Coords")) {
                const auto ov_stats = overlay.stats();
                ImGui::Text("Target Build:      %s",
                            state.matched_build.empty() ? "unmatched" : state.matched_build.c_str());
                ImGui::Text("Verified Natives:  %u", state.verified_natives);
                ImGui::Text("Script Ticks:      %llu",
                            static_cast<unsigned long long>(g_tick_count.load(std::memory_order_relaxed)));
                ImGui::Text("Loaded Plugins:    %u (failed: %u)",
                            g_loaded_plugins.load(std::memory_order_relaxed),
                            g_failed_plugins.load(std::memory_order_relaxed));
                ImGui::Text("Backbuffer:        %ux%u (%u buffers, %llu frames)",
                            ov_stats.width, ov_stats.height, ov_stats.buffer_count,
                            static_cast<unsigned long long>(ov_stats.frames_rendered));

                ImGui::Separator();
                if (state.has_clock.load(std::memory_order_acquire)) {
                    ImGui::Text("Game Clock:        %02d:%02d",
                                state.clock_hour.load(std::memory_order_relaxed),
                                state.clock_minute.load(std::memory_order_relaxed));
                } else {
                    ImGui::TextDisabled("Game Clock:        waiting for script thread...");
                }

                if (state.has_coords.load(std::memory_order_acquire)) {
                    const float px = state.pos_x.load(std::memory_order_relaxed);
                    const float py = state.pos_y.load(std::memory_order_relaxed);
                    const float pz = state.pos_z.load(std::memory_order_relaxed);
                    ImGui::Text("Player Position:   X: %.2f   Y: %.2f   Z: %.2f", px, py, pz);
                    ImGui::Text("In Vehicle:        %s",
                                state.in_vehicle.load(std::memory_order_relaxed) ? "Yes" : "No");
                } else {
                    ImGui::TextDisabled("Player Position:   waiting for script thread...");
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Player")) {
                if (ImGui::Checkbox("Godmode (Invincible)", &state.godmode)) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::set_godmode;
                    a.flag = state.godmode;
                    state.enqueue(a);
                }
                if (ImGui::Checkbox("Never Wanted + Police Ignore", &state.never_wanted)) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::set_never_wanted;
                    a.flag = state.never_wanted;
                    state.enqueue(a);
                }
                if (ImGui::Checkbox("Infinite Ammo & Clip", &state.infinite_ammo)) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::set_infinite_ammo;
                    a.flag = state.infinite_ammo;
                    state.enqueue(a);
                }
                if (ImGui::Checkbox("Freeze Position", &state.freeze_position)) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::set_freeze_position;
                    a.flag = state.freeze_position;
                    state.enqueue(a);
                }
                if (ImGui::Checkbox("Ragdoll Off", &state.ragdoll_off)) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::set_ragdoll_off;
                    a.flag = state.ragdoll_off;
                    state.enqueue(a);
                }
                ImGui::Separator();
                if (ImGui::Button("Heal / Refill Health", ImVec2(200.0f, 0.0f))) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::heal_player;
                    state.enqueue(a);
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Teleport")) {
                if (!state.tp_coords_seeded && state.has_coords.load(std::memory_order_acquire)) {
                    state.tp_x = state.pos_x.load(std::memory_order_relaxed);
                    state.tp_y = state.pos_y.load(std::memory_order_relaxed);
                    state.tp_z = state.pos_z.load(std::memory_order_relaxed);
                    state.tp_coords_seeded = true;
                }

                if (ImGui::Button("Teleport to Waypoint", ImVec2(200.0f, 0.0f))) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::teleport_waypoint;
                    state.enqueue(a);
                }
                ImGui::SameLine();
                if (ImGui::Button("Nudge +3m Up", ImVec2(140.0f, 0.0f))) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::nudge_up;
                    a.f0 = 3.0f;
                    state.enqueue(a);
                }

                ImGui::Separator();
                ImGui::TextUnformatted("Custom Coordinates");
                ImGui::InputFloat("X", &state.tp_x, 1.0f, 25.0f, "%.2f");
                ImGui::InputFloat("Y", &state.tp_y, 1.0f, 25.0f, "%.2f");
                ImGui::InputFloat("Z", &state.tp_z, 1.0f, 10.0f, "%.2f");

                if (ImGui::Button("Teleport", ImVec2(140.0f, 0.0f))) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::teleport_coords;
                    a.f0 = state.tp_x;
                    a.f1 = state.tp_y;
                    a.f2 = state.tp_z;
                    state.enqueue(a);
                }
                ImGui::SameLine();
                if (ImGui::Button("Use Current Pos", ImVec2(150.0f, 0.0f)) &&
                    state.has_coords.load(std::memory_order_acquire)) {
                    state.tp_x = state.pos_x.load(std::memory_order_relaxed);
                    state.tp_y = state.pos_y.load(std::memory_order_relaxed);
                    state.tp_z = state.pos_z.load(std::memory_order_relaxed);
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Vehicle")) {
                if (ImGui::Button("Repair Vehicle", ImVec2(180.0f, 0.0f))) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::repair_vehicle;
                    state.enqueue(a);
                }
                ImGui::SameLine();
                if (ImGui::Button("Boost +45 m/s", ImVec2(180.0f, 0.0f))) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::boost_vehicle;
                    a.f0 = 45.0f;
                    state.enqueue(a);
                }

                if (ImGui::Button("Stop Vehicle", ImVec2(180.0f, 0.0f))) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::stop_vehicle;
                    state.enqueue(a);
                }
                ImGui::SameLine();
                if (ImGui::Button("Explode Vehicle", ImVec2(180.0f, 0.0f))) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::explode_vehicle;
                    state.enqueue(a);
                }

                ImGui::Separator();
                if (ImGui::Checkbox("Engine On", &state.engine_on)) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::set_vehicle_engine;
                    a.flag = state.engine_on;
                    state.enqueue(a);
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("World")) {
                ImGui::SliderInt("Time of Day (Hour)", &state.clock_hour_slider, 0, 23, "%02d:00");
                if (ImGui::Button("Apply Time", ImVec2(140.0f, 0.0f))) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::set_clock_time;
                    a.i0 = state.clock_hour_slider;
                    state.enqueue(a);
                }
                ImGui::SameLine();
                if (ImGui::Checkbox("Pause Clock", &state.clock_paused)) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::set_pause_clock;
                    a.flag = state.clock_paused;
                    state.enqueue(a);
                }

                ImGui::Separator();
                if (ImGui::SliderFloat("Slow-Mo Time Scale", &state.time_scale_slider,
                                       0.1f, 1.5f, "%.2fx")) {
                    TrainerAction a{};
                    a.kind = TrainerActionKind::set_time_scale;
                    a.f0 = state.time_scale_slider;
                    state.enqueue(a);
                }
                if (ImGui::Button("Reset 1.0x", ImVec2(120.0f, 0.0f))) {
                    state.time_scale_slider = 1.0f;
                    TrainerAction a{};
                    a.kind = TrainerActionKind::set_time_scale;
                    a.f0 = 1.0f;
                    state.enqueue(a);
                }

                ImGui::Separator();
                ImGui::TextUnformatted("Weather");
                static constexpr const char* kWeathers[] = {
                    "EXTRASUNNY", "CLEAR",   "CLOUDS", "OVERCAST",
                    "RAIN",       "THUNDER", "FOGGY",  "SNOW",
                };
                for (std::size_t i = 0u; i < 8u; ++i) {
                    if (i % 4u != 0u)
                        ImGui::SameLine();
                    if (ImGui::Button(kWeathers[i], ImVec2(118.0f, 0.0f))) {
                        TrainerAction a{};
                        a.kind = TrainerActionKind::set_weather;
                        std::snprintf(a.text, sizeof(a.text), "%s", kWeathers[i]);
                        state.enqueue(a);
                    }
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Plugins")) {
                ImGui::Text("Loaded .asi Plugins (%zu):", state.loaded_plugin_names.size());
                if (state.loaded_plugin_names.empty()) {
                    ImGui::TextDisabled("  (none)");
                } else {
                    for (const auto& name : state.loaded_plugin_names) {
                        ImGui::BulletText("%s", name.c_str());
                    }
                }

                ImGui::Separator();
                uint32_t tab_count = 0u;
                {
                    std::unique_lock<std::mutex> core_lock(g_core_dispatch_mutex, std::try_to_lock);
                    if (core_lock.owns_lock()) {
                        (void)core.dispatch_ui(&observe_plugin_ui_tab, &tab_count);
                    } else {
                        ImGui::TextDisabled("Plugin UI busy on script thread...");
                    }
                }
                if (tab_count == 0u) {
                    ImGui::TextDisabled("No C++ plugins have registered custom UI tabs.");
                }
                ImGui::EndTabItem();
            }

            ImGui::EndTabBar();
        }

        ImGui::Separator();
        const std::string footer = state.status_copy();
        ImGui::TextColored(ImVec4(0.68f, 0.84f, 0.98f, 1.00f), "Status: %s", footer.c_str());
    }
    ImGui::End();

    if (!open)
        overlay.set_visible(false);
}

#endif // VISE_CORE_HAS_DX12_OVERLAY

struct LiveScriptBridge {
    std::atomic<bool> active{false};
    std::atomic<uint32_t> in_dispatch{0u};
    std::atomic_flag dispatch_lock = ATOMIC_FLAG_INIT;
    Gta6ScriptInterpFn original_interp = nullptr;
    vise::offline::Core* core = nullptr;
#if defined(VISE_CORE_HAS_DX12_OVERLAY) && VISE_CORE_HAS_DX12_OVERLAY
    const vise::core::NativeRegistry* native_registry = nullptr;
    LiveOverlayState* overlay_state = nullptr;
    OverlayLogFn log_fn = nullptr;
    void* log_ctx = nullptr;
#endif
    std::chrono::steady_clock::duration tick_interval{};
    std::chrono::steady_clock::time_point last_tick{};
    std::chrono::steady_clock::time_point next_tick{};
    uint64_t total_ticks = 0u;
    bool initialized_clock = false;
};

LiveScriptBridge g_script_bridge{};

struct ReadTitleTlsContext {
    uint32_t thread_id = 0xFFFFFFFFu;
};

void read_title_tls_thunk(void* user)
{
    auto& ctx = *static_cast<ReadTitleTlsContext*>(user);
#if defined(_WIN64) && defined(_MSC_VER)
    const auto* tls_array = reinterpret_cast<const uintptr_t*>(__readgsqword(0x58u));
    if (!tls_array)
        return;
    const uintptr_t slot0 = tls_array[0];
    if (slot0 == 0u)
        return;
    uint32_t tid = 0xFFFFFFFFu;
    std::memcpy(&tid, reinterpret_cast<const void*>(slot0 + 0x1454u), sizeof(tid));
    ctx.thread_id = tid;
#else
    (void)ctx;
#endif
}

bool has_valid_title_thread_tls() noexcept
{
    ReadTitleTlsContext ctx{};
    const auto report = vise::core::invoke_guarded(read_title_tls_thunk, &ctx);
    return !report.faulted && ctx.thread_id != 0xFFFFFFFFu;
}

struct VerifyNativeHandlerContext {
    const uint8_t* entry = nullptr;
    uint64_t expected_hash = 0u;
    bool matched = false;
};

void verify_native_handler_thunk(void* user)
{
    auto& ctx = *static_cast<VerifyNativeHandlerContext*>(user);
    const uint8_t* p = ctx.entry;
    if (!p)
        return;

    // Locate `cmp dword ptr [rcx+10h], 0` (83 79 10 00) within the handler prologue.
    std::size_t cmp_pos = 0u;
    bool found_cmp = false;
    for (std::size_t i = 0u; i + 4u <= 32u; ++i) {
        if (p[i] == 0x83u && p[i + 1u] == 0x79u && p[i + 2u] == 0x10u && p[i + 3u] == 0x00u) {
            cmp_pos = i + 4u;
            found_cmp = true;
            break;
        }
    }
    if (!found_cmp)
        return;

    // Follow `js short` (78 rel8) or `js near` (0F 88 rel32) to the embedded hash block.
    const uint8_t* hash_block = nullptr;
    for (std::size_t i = cmp_pos; i < cmp_pos + 12u && i + 2u <= 48u; ++i) {
        if (p[i] == 0x78u) {
            const auto rel8 = static_cast<int8_t>(p[i + 1u]);
            hash_block = p + i + 2u + rel8;
            break;
        }
        if (i + 6u <= 48u && p[i] == 0x0Fu && p[i + 1u] == 0x88u) {
            int32_t rel32 = 0;
            std::memcpy(&rel32, p + i + 2u, sizeof(rel32));
            hash_block = p + i + 6u + rel32;
            break;
        }
    }
    if (!hash_block)
        return;

    // Verify `mov r64, imm64` (48 B8..BF <u64> or 49 B8..BF <u64>) matches expected_hash.
    for (std::size_t i = 0u; i + 10u <= 24u; ++i) {
        if ((hash_block[i] == 0x48u || hash_block[i] == 0x49u) &&
            hash_block[i + 1u] >= 0xB8u && hash_block[i + 1u] <= 0xBFu) {
            uint64_t imm = 0u;
            std::memcpy(&imm, hash_block + i + 2u, sizeof(imm));
            if (imm == ctx.expected_hash) {
                ctx.matched = true;
                return;
            }
        }
    }
}

bool verify_gta6_native_handler(const void* handler_addr, uint64_t expected_hash) noexcept
{
    if (!handler_addr || expected_hash == 0u)
        return false;
    VerifyNativeHandlerContext ctx{
        static_cast<const uint8_t*>(handler_addr),
        expected_hash,
        false,
    };
    const auto report = vise::core::invoke_guarded(verify_native_handler_thunk, &ctx);
    return !report.faulted && ctx.matched;
}

struct LiveNativeInvokeContext {
    Gta6NativeHandlerFn handler = nullptr;
    Gta6NativeCallCtx* call_ctx = nullptr;
};

void invoke_gta6_native_thunk(void* user)
{
    const auto& ctx = *static_cast<const LiveNativeInvokeContext*>(user);
    ctx.handler(ctx.call_ctx);
}

vise_status_t live_gta6_native_trampoline(void* user,
                                          vise::core::NativeCallContext& ctx) noexcept
{
    const auto handler = reinterpret_cast<Gta6NativeHandlerFn>(user);
    if (!handler)
        return VISE_ERR_INTERNAL;
    if (!has_valid_title_thread_tls())
        return VISE_ERR_UNAVAILABLE;

    alignas(16) uint64_t args_buf[vise::core::NativeCallContext::max_native_args]{};
    alignas(16) uint64_t res_buf[vise::core::NativeCallContext::max_native_returns]{};

    const uint32_t count =
        ctx.arg_count <= vise::core::NativeCallContext::max_native_args
            ? ctx.arg_count
            : static_cast<uint32_t>(vise::core::NativeCallContext::max_native_args);
    for (uint32_t i = 0u; i < count; ++i)
        args_buf[i] = ctx.args[i];

    Gta6NativeCallCtx native_ctx{
        args_buf,
        res_buf,
        static_cast<int32_t>(count),
        0,
    };
    LiveNativeInvokeContext invoke_ctx{handler, &native_ctx};
    const auto report = vise::core::invoke_guarded(invoke_gta6_native_thunk, &invoke_ctx);
    if (report.faulted)
        return VISE_ERR_INTERNAL;

    ctx.return_count = static_cast<uint32_t>(vise::core::NativeCallContext::max_native_returns);
    for (uint32_t i = 0u; i < ctx.return_count; ++i)
        ctx.returns[i] = res_buf[i];
    return VISE_OK;
}

void script_tick_detour(void* script_thread)
{
    auto* orig = g_script_bridge.original_interp;
    if (orig)
        orig(script_thread);

    if (!g_script_bridge.active.load(std::memory_order_acquire))
        return;

    thread_local bool in_vise_tick = false;
    if (in_vise_tick)
        return;

    if (g_script_bridge.dispatch_lock.test_and_set(std::memory_order_acquire))
        return;

    g_script_bridge.in_dispatch.fetch_add(1u, std::memory_order_acq_rel);
    if (g_script_bridge.active.load(std::memory_order_acquire) && g_script_bridge.core) {
        const auto now = std::chrono::steady_clock::now();
        if (!g_script_bridge.initialized_clock) {
            g_script_bridge.last_tick = now;
            g_script_bridge.next_tick = now;
            g_script_bridge.initialized_clock = true;
        }
        if (now >= g_script_bridge.next_tick && has_valid_title_thread_tls()) {
            const double raw_dt =
                std::chrono::duration<double>(now - g_script_bridge.last_tick).count();
            g_script_bridge.last_tick = now;
            const double dt_seconds = std::clamp(raw_dt, 0.001, 0.25);

            in_vise_tick = true;
            {
                std::lock_guard<std::mutex> core_lock(g_core_dispatch_mutex);
                (void)g_script_bridge.core->dispatch(dt_seconds);
            }
#if defined(VISE_CORE_HAS_DX12_OVERLAY) && VISE_CORE_HAS_DX12_OVERLAY
            if (g_script_bridge.native_registry != nullptr &&
                g_script_bridge.overlay_state != nullptr) {
                drain_trainer_actions(*g_script_bridge.native_registry,
                                      *g_script_bridge.overlay_state,
                                      g_script_bridge.log_fn,
                                      g_script_bridge.log_ctx);
                if (g_script_bridge.total_ticks == 0u ||
                    ((g_script_bridge.total_ticks + 1u) % 10u) == 0u) {
                    poll_live_telemetry(*g_script_bridge.native_registry,
                                        *g_script_bridge.overlay_state);
                }
            }
#endif
            in_vise_tick = false;

            ++g_script_bridge.total_ticks;
            g_tick_count.store(g_script_bridge.total_ticks, std::memory_order_relaxed);
            g_script_bridge.next_tick = now + g_script_bridge.tick_interval;
        }
    }
    g_script_bridge.in_dispatch.fetch_sub(1u, std::memory_order_acq_rel);
    g_script_bridge.dispatch_lock.clear(std::memory_order_release);
}

std::string path_to_utf8(const std::filesystem::path& path)
{
    const auto utf8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
}

std::filesystem::path utf8_to_path(std::string_view utf8)
{
    std::u8string u8;
    u8.reserve(utf8.size());
    for (char ch : utf8)
        u8.push_back(static_cast<char8_t>(static_cast<unsigned char>(ch)));
    return std::filesystem::path(u8);
}

std::string format_hex_u32(uint32_t value)
{
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string out = "0x00000000";
    for (std::size_t i = 0; i < 8u; ++i) {
        const unsigned shift = static_cast<unsigned>((7u - i) * 4u);
        out[2u + i] = digits[(value >> shift) & 0x0Fu];
    }
    return out;
}

std::string format_hex_u64(uint64_t value)
{
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string out = "0x0000000000000000";
    for (std::size_t i = 0; i < 16u; ++i) {
        const unsigned shift = static_cast<unsigned>((15u - i) * 4u);
        out[2u + i] = digits[(value >> shift) & 0x0Fu];
    }
    return out;
}

std::string_view log_level_label(vise_log_level_t level) noexcept
{
    switch (level) {
    case VISE_LOG_TRACE: return "TRACE";
    case VISE_LOG_DEBUG: return "DEBUG";
    case VISE_LOG_INFO:  return "INFO";
    case VISE_LOG_WARN:  return "WARN";
    case VISE_LOG_ERROR: return "ERROR";
    default:             return "INFO";
    }
}

std::string format_config_summary(const vise::core::CoreConfig& config)
{
    return "tick_hz=" + std::to_string(config.tick_hz) +
           " poll_interval_ms=" + std::to_string(config.poll_interval_ms) +
           " log_level=" + std::string(log_level_label(config.min_log_level)) +
           " enable_luau_watch=" + std::string(config.enable_luau_watch ? "true" : "false") +
           " enable_overlay=" + std::string(config.enable_overlay ? "true" : "false") +
           " profiles_dir='" + config.profiles_dir +
           "' plugins_dir='" + config.plugins_dir +
           "' scripts_dir='" + config.scripts_dir + "'";
}

char8_t to_ascii_lower(char8_t ch) noexcept
{
    if (ch >= u8'A' && ch <= u8'Z')
        return static_cast<char8_t>(ch - u8'A' + u8'a');
    return ch;
}

bool has_json_extension(const std::filesystem::path& path)
{
    const auto ext = path.extension().u8string();
    if (ext.size() != 5u)
        return false;

    return ext[0] == u8'.' &&
           to_ascii_lower(ext[1]) == u8'j' &&
           to_ascii_lower(ext[2]) == u8's' &&
           to_ascii_lower(ext[3]) == u8'o' &&
           to_ascii_lower(ext[4]) == u8'n';
}

bool is_native_map_filename(const std::filesystem::path& path)
{
    constexpr std::u8string_view prefix = u8"natives";
    const auto filename = path.filename().u8string();
    if (filename.size() < prefix.size())
        return false;

    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (to_ascii_lower(filename[i]) != prefix[i])
            return false;
    }
    return true;
}

bool read_native_map_file(const std::filesystem::path& path,
                          std::string& out_contents,
                          std::string& out_error)
{
    constexpr std::size_t max_native_map_bytes = 16u * 1024u * 1024u;

    std::error_code ec;
    if (std::filesystem::is_directory(path, ec)) {
        out_error = "native map path is a directory";
        return false;
    }

    std::ifstream stream(path, std::ios::in | std::ios::binary);
    if (!stream.is_open()) {
        out_error = "failed to open native map file";
        return false;
    }

    out_contents.clear();
    std::array<char, 4096> buffer{};
    while (stream) {
        stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = stream.gcount();
        if (count > 0) {
            const auto chunk_size = static_cast<std::size_t>(count);
            if (out_contents.size() > max_native_map_bytes - chunk_size) {
                out_error = "native map file exceeds maximum supported size";
                return false;
            }
            out_contents.append(buffer.data(), chunk_size);
        }
    }

    if (stream.bad()) {
        out_error = "failed to read native map file";
        return false;
    }

    return true;
}

std::optional<std::filesystem::path> module_directory(HMODULE module)
{
    if (!module)
        return std::nullopt;

    std::size_t capacity = 512u;
    while (capacity <= 32768u) {
        std::wstring buffer(capacity, L'\0');
        const DWORD written = GetModuleFileNameW(
            module, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (written == 0u)
            return std::nullopt;
        if (static_cast<std::size_t>(written) < buffer.size()) {
            buffer.resize(static_cast<std::size_t>(written));
            return std::filesystem::path(buffer).parent_path();
        }
        capacity *= 2u;
    }

    return std::nullopt;
}

class CoreRuntime {
public:
    CoreRuntime() = default;

    ~CoreRuntime()
    {
        // During abnormal process termination without an explicit shutdown,
        // avoid std::terminate from a joinable thread handle.
        if (worker_.joinable())
            worker_.detach();
    }

    CoreRuntime(const CoreRuntime&) = delete;
    CoreRuntime& operator=(const CoreRuntime&) = delete;

    int bootstrap(const wchar_t* root_dir)
    {
        std::lock_guard<std::mutex> lock(lifecycle_mutex_);
        if (active_)
            return 1;

        std::filesystem::path root_path;
        if (root_dir != nullptr && root_dir[0] != L'\0') {
            root_path = std::filesystem::path(root_dir);
        } else {
            const auto dir = module_directory(g_core_module);
            if (!dir.has_value() || dir->empty()) {
                g_state.store(VISE_CORE_FAILED, std::memory_order_release);
                return 0;
            }
            root_path = *dir;
        }

        if (!root_path.is_absolute()) {
            std::error_code abs_ec;
            const auto abs_root = std::filesystem::absolute(root_path, abs_ec);
            if (!abs_ec && !abs_root.empty())
                root_path = abs_root;
        }

        std::error_code dir_ec;
        if (!std::filesystem::is_directory(root_path, dir_ec) || dir_ec) {
            g_state.store(VISE_CORE_FAILED, std::memory_order_release);
            return 0;
        }

        if (!open_log(root_path / L"vise.log")) {
            g_state.store(VISE_CORE_FAILED, std::memory_order_release);
            return 0;
        }

        log(VISE_LOG_INFO, "vise_core bootstrap started; root=" + path_to_utf8(root_path));

        const auto config_result = vise::core::load_core_config_file(root_path / L"vise.ini");
        vise::core::CoreConfig config{};
        if (config_result.ok) {
            config = config_result.config;
            if (config_result.file_found) {
                log(VISE_LOG_INFO,
                    "loaded config from 'vise.ini': " + format_config_summary(config));
            } else {
                log(VISE_LOG_INFO,
                    "vise.ini not found; using defaults: " + format_config_summary(config));
            }
        } else {
            log(VISE_LOG_WARN,
                "failed to parse 'vise.ini' (" + config_result.error +
                    "); falling back to defaults: " + format_config_summary(config));
        }
        min_log_level_.store(static_cast<int32_t>(config.min_log_level),
                             std::memory_order_relaxed);

        struct LoadedProfilesAndMaps {
            std::vector<vise::core::Profile> profiles;
            std::vector<vise::core::NativeMapParseResult> native_maps;
        };

        auto loaded = load_profiles_and_maps(root_path / utf8_to_path(config.profiles_dir));

        g_loaded_plugins.store(0u, std::memory_order_relaxed);
        g_failed_plugins.store(0u, std::memory_order_relaxed);
        g_matched_image_base.store(0u, std::memory_order_relaxed);
        g_tick_count.store(0u, std::memory_order_relaxed);
        g_luau_watch_active.store(0u, std::memory_order_relaxed);
        g_state.store(VISE_CORE_WAITING_FOR_IMAGE, std::memory_order_release);

        {
            std::lock_guard<std::mutex> wait_lock(wait_mutex_);
            stop_requested_ = false;
        }

        try {
            worker_ = std::thread(&CoreRuntime::worker_main,
                                  this,
                                  root_path,
                                  config,
                                  std::move(loaded.profiles),
                                  std::move(loaded.native_maps));
        } catch (...) {
            log(VISE_LOG_ERROR, "failed to spawn vise_core worker thread");
            g_state.store(VISE_CORE_FAILED, std::memory_order_release);
            close_log();
            return 0;
        }

        active_ = true;
        return 1;
    }

    void shutdown()
    {
        std::lock_guard<std::mutex> lock(lifecycle_mutex_);
        if (!active_) {
            g_state.store(VISE_CORE_STOPPED, std::memory_order_release);
            return;
        }

        {
            std::lock_guard<std::mutex> wait_lock(wait_mutex_);
            stop_requested_ = true;
        }
        wait_cv_.notify_all();

        if (worker_.joinable()) {
            if (worker_.get_id() == std::this_thread::get_id()) {
                worker_.detach();
            } else {
                worker_.join();
            }
        }

        g_loaded_plugins.store(0u, std::memory_order_relaxed);
        g_failed_plugins.store(0u, std::memory_order_relaxed);
        g_matched_image_base.store(0u, std::memory_order_relaxed);
        g_tick_count.store(0u, std::memory_order_relaxed);
        g_luau_watch_active.store(0u, std::memory_order_relaxed);
        g_state.store(VISE_CORE_STOPPED, std::memory_order_release);
        active_ = false;

        log(VISE_LOG_INFO, "vise_core shutdown complete");
        close_log();
    }

private:
    bool open_log(const std::filesystem::path& path)
    {
        std::lock_guard<std::mutex> lock(log_mutex_);
        if (log_stream_.is_open())
            log_stream_.close();
        log_stream_.open(path, std::ios::out | std::ios::trunc | std::ios::binary);
        return log_stream_.is_open();
    }

    void close_log()
    {
        std::lock_guard<std::mutex> lock(log_mutex_);
        if (log_stream_.is_open()) {
            log_stream_.flush();
            log_stream_.close();
        }
    }

    void log(vise_log_level_t level, std::string_view message)
    {
        std::lock_guard<std::mutex> lock(log_mutex_);
        if (!log_stream_.is_open())
            return;

        const std::string_view label = log_level_label(level);
        log_stream_.write("[", 1);
        log_stream_.write(label.data(), static_cast<std::streamsize>(label.size()));
        log_stream_.write("] ", 2);
        if (!message.empty())
            log_stream_.write(message.data(), static_cast<std::streamsize>(message.size()));
        log_stream_.write("\n", 1);
        log_stream_.flush();
    }

#if defined(VISE_CORE_HAS_DX12_OVERLAY) && VISE_CORE_HAS_DX12_OVERLAY
    static void overlay_log_sink(void* context,
                                 vise_log_level_t level,
                                 std::string_view message)
    {
        if (!context)
            return;
        try {
            static_cast<CoreRuntime*>(context)->log(level, message);
        } catch (...) {
        }
    }
#endif

    static void plugin_log_sink(void* context,
                                vise_log_level_t level,
                                vise_str_view_t message) noexcept
    {
        if (!context)
            return;
        try {
            auto* self = static_cast<CoreRuntime*>(context);
            const int32_t threshold = self->min_log_level_.load(std::memory_order_relaxed);
            if (static_cast<int32_t>(level) < threshold)
                return;
            std::string_view view;
            if (message.data != nullptr && message.len > 0u)
                view = std::string_view(message.data, message.len);
            self->log(level, view);
        } catch (...) {
        }
    }

    struct ProfileCatalog {
        std::vector<vise::core::Profile> profiles;
        std::vector<vise::core::NativeMapParseResult> native_maps;
    };

    ProfileCatalog load_profiles_and_maps(const std::filesystem::path& profiles_dir)
    {
        ProfileCatalog catalog{};

        std::error_code ec;
        std::filesystem::directory_iterator it(profiles_dir, ec);
        if (ec) {
            log(VISE_LOG_WARN,
                "profiles directory unavailable: '" + path_to_utf8(profiles_dir) + "'");
            return catalog;
        }

        struct Candidate {
            std::u8string sort_key;
            std::filesystem::path path;
        };

        std::vector<Candidate> candidates;
        const std::filesystem::directory_iterator end;
        while (it != end) {
            const auto& entry = *it;
            std::error_code entry_ec;
            const bool regular = entry.is_regular_file(entry_ec);
            if (!entry_ec && regular && has_json_extension(entry.path())) {
                candidates.push_back(Candidate{
                    entry.path().filename().u8string(),
                    entry.path(),
                });
            }
            it.increment(ec);
            if (ec)
                break;
        }

        std::sort(candidates.begin(), candidates.end(),
                  [](const Candidate& lhs, const Candidate& rhs) {
                      if (lhs.sort_key != rhs.sort_key)
                          return lhs.sort_key < rhs.sort_key;
                      return lhs.path.u8string() < rhs.path.u8string();
                  });

        std::size_t native_map_files_loaded = 0u;
        std::size_t native_map_entries_loaded = 0u;

        for (const auto& candidate : candidates) {
            const std::string filename = path_to_utf8(candidate.path.filename());
            if (is_native_map_filename(candidate.path)) {
                std::string raw_json;
                std::string io_error;
                if (!read_native_map_file(candidate.path, raw_json, io_error)) {
                    log(VISE_LOG_WARN,
                        "failed to load native map '" + filename + "': " + io_error);
                    continue;
                }

                auto map_result = vise::core::parse_native_map_json(raw_json);
                if (map_result.error == vise::core::NativeMapError::none) {
                    ++native_map_files_loaded;
                    native_map_entries_loaded += map_result.entries.size();
                    std::string details = "loaded native map";
                    if (!map_result.build.empty())
                        details += " build='" + map_result.build + "'";
                    details += " entries=" + std::to_string(map_result.entries.size()) +
                               " from '" + filename + "'";
                    log(VISE_LOG_INFO, details);
                    catalog.native_maps.push_back(std::move(map_result));
                } else {
                    log(VISE_LOG_WARN,
                        "failed to parse native map '" + filename + "': " + map_result.message);
                }
                continue;
            }

            auto result = vise::core::load_profile_file(candidate.path);
            if (result.error == vise::core::ProfileError::none) {
                log(VISE_LOG_INFO,
                    "loaded profile build='" + result.profile.build +
                        "' executable='" + result.profile.executable +
                        "' image_size=" + std::to_string(result.profile.pe_image_size) +
                        " coff_timestamp=" + format_hex_u32(result.profile.coff_timestamp) +
                        " from '" + filename + "'");
                catalog.profiles.push_back(std::move(result.profile));
            } else {
                log(VISE_LOG_WARN,
                    "failed to load profile '" + filename + "': " + result.message);
            }
        }

        if (native_map_files_loaded > 0u) {
            log(VISE_LOG_INFO,
                "native map catalog load complete: files=" +
                    std::to_string(native_map_files_loaded) +
                    ", entries=" + std::to_string(native_map_entries_loaded));
        }

        if (catalog.profiles.empty()) {
            log(VISE_LOG_WARN,
                "no valid profiles loaded from '" + path_to_utf8(profiles_dir) + "'");
        }

        return catalog;
    }

    void worker_main(std::filesystem::path root_path,
                     vise::core::CoreConfig config,
                     std::vector<vise::core::Profile> profiles,
                     std::vector<vise::core::NativeMapParseResult> native_maps)
    {
        try {
            std::optional<vise::core::MappedImageMatch> match;
            const vise::core::Profile* matched_profile = nullptr;
            const auto poll_interval = std::chrono::milliseconds(config.poll_interval_ms);

            while (true) {
                for (const auto& profile : profiles) {
                    auto candidate = vise::core::find_mapped_pe_for_profile(profile);
                    if (candidate.has_value()) {
                        match = std::move(candidate);
                        matched_profile = &profile;
                        break;
                    }
                }

                if (match.has_value())
                    break;

                std::unique_lock<std::mutex> lock(wait_mutex_);
                if (wait_cv_.wait_for(lock, poll_interval,
                                      [this]() { return stop_requested_; })) {
                    log(VISE_LOG_INFO, "shutdown requested before target image match");
                    return;
                }
            }

            const auto matched_base = static_cast<uint64_t>(match->base_address);
            log(VISE_LOG_INFO,
                "matched target image: build='" + matched_profile->build +
                    "' executable='" + matched_profile->executable +
                    "' base=" + format_hex_u64(matched_base) +
                    " image_size=" + std::to_string(match->identity.image_size) +
                    " coff_timestamp=" + format_hex_u32(match->identity.coff_timestamp));

            vise::core::NativeRegistry native_registry{};
            std::size_t verified_natives = 0u;
            std::size_t unverified_natives = 0u;
            for (const auto& map : native_maps) {
                if (!map.build.empty() && map.build != matched_profile->build)
                    continue;
                for (const auto& entry : map.entries) {
                    if (entry.hash == 0u || !entry.rva.has_value())
                        continue;
                    if (*entry.rva >= match->identity.image_size) {
                        ++unverified_natives;
                        continue;
                    }
                    void* handler_addr =
                        reinterpret_cast<void*>(static_cast<uintptr_t>(matched_base + *entry.rva));
                    if (!verify_gta6_native_handler(handler_addr, entry.hash)) {
                        ++unverified_natives;
                        continue;
                    }
                    if (native_registry.register_native(
                            entry.hash, &live_gta6_native_trampoline, handler_addr, entry.name) ==
                        VISE_OK) {
                        ++verified_natives;
                    }
                }
            }
            if (verified_natives > 0u || unverified_natives > 0u) {
                log(VISE_LOG_INFO,
                    "live native handler verification: verified=" +
                        std::to_string(verified_natives) +
                        ", skipped=" + std::to_string(unverified_natives));
            }

            vise::offline::Core core(&CoreRuntime::plugin_log_sink, this, config.enable_overlay);
            if (verified_natives > 0u) {
                core.set_native_registry(&native_registry);
                log(VISE_LOG_INFO,
                    "native registry attached to core (count=" +
                        std::to_string(native_registry.count()) + ")");
            }
            vise::offline::PluginManager manager(core);

            const std::filesystem::path plugins_dir =
                root_path / utf8_to_path(config.plugins_dir);
            std::error_code plugins_ec;
            if (!std::filesystem::is_directory(plugins_dir, plugins_ec) || plugins_ec) {
                log(VISE_LOG_WARN,
                    "plugins directory unavailable: '" + path_to_utf8(plugins_dir) + "'");
            }

            const auto report = manager.load_directory(plugins_dir);
            for (const auto& plugin_name : manager.loaded_names()) {
                log(VISE_LOG_INFO, "loaded plugin '" + plugin_name + "'");
            }
            for (const auto& failure : report.failures) {
                log(VISE_LOG_ERROR, failure.message);
            }
            log(VISE_LOG_INFO,
                "plugin directory load complete: loaded=" + std::to_string(report.loaded) +
                    ", failed=" + std::to_string(report.failures.size()));

            if (config.enable_luau_watch) {
                const auto watch_dir =
                    manager.find_loaded_symbol<vise_luau_watch_directory_fn>(
                        "vise_luau_watch_directory");
                if (watch_dir != nullptr) {
                    std::filesystem::path scripts_dir =
                        root_path / utf8_to_path(config.scripts_dir);
                    if (!scripts_dir.is_absolute()) {
                        std::error_code abs_ec;
                        const auto abs_scripts = std::filesystem::absolute(scripts_dir, abs_ec);
                        if (!abs_ec && !abs_scripts.empty())
                            scripts_dir = abs_scripts;
                    }

                    std::error_code scripts_ec;
                    if (std::filesystem::is_directory(scripts_dir, scripts_ec) && !scripts_ec) {
                        const std::string utf8_scripts_dir = path_to_utf8(scripts_dir);
                        const vise_status_t watch_status = watch_dir(vise::view(utf8_scripts_dir));
                        if (watch_status == VISE_OK) {
                            g_luau_watch_active.store(1u, std::memory_order_relaxed);
                            log(VISE_LOG_INFO,
                                "luau directory watch active: '" + utf8_scripts_dir + "'");
                        } else {
                            log(VISE_LOG_WARN,
                                "vise_luau_watch_directory failed for '" + utf8_scripts_dir +
                                    "' (status=" + std::string(vise_status_name(watch_status)) +
                                    ")");
                        }
                    } else {
                        log(VISE_LOG_INFO,
                            "luau directory watch skipped; directory unavailable: '" +
                                path_to_utf8(scripts_dir) + "'");
                    }
                }
            }

            const auto loaded_count = static_cast<uint32_t>(
                std::min<std::size_t>(report.loaded, std::numeric_limits<uint32_t>::max()));
            const auto failed_count = static_cast<uint32_t>(
                std::min<std::size_t>(report.failures.size(),
                                      std::numeric_limits<uint32_t>::max()));

            g_loaded_plugins.store(loaded_count, std::memory_order_relaxed);
            g_failed_plugins.store(failed_count, std::memory_order_relaxed);
            g_matched_image_base.store(matched_base, std::memory_order_relaxed);
            g_tick_count.store(0u, std::memory_order_relaxed);
            g_state.store(VISE_CORE_ACTIVE, std::memory_order_release);

#if defined(VISE_CORE_HAS_DX12_OVERLAY) && VISE_CORE_HAS_DX12_OVERLAY
            LiveOverlayState overlay_state{};
            overlay_state.matched_build = matched_profile->build;
            overlay_state.verified_natives = static_cast<uint32_t>(
                std::min<std::size_t>(verified_natives, std::numeric_limits<uint32_t>::max()));
            overlay_state.loaded_plugin_names = manager.loaded_names();

            vise::core::Dx12ImGuiOverlay overlay{};
            bool overlay_installed = false;
            const auto luau_set_ui_bridge =
                manager.find_loaded_symbol<vise_luau_set_ui_bridge_fn>(
                    "vise_luau_set_ui_bridge");
            const auto luau_dispatch_ui =
                manager.find_loaded_symbol<vise_luau_dispatch_ui_fn>(
                    "vise_luau_dispatch_ui");
            vise_luau_ui_bridge_v1 luau_ui_bridge{};
            bool luau_ui_bound = false;
            if (config.enable_overlay) {
                vise::core::Dx12ImGuiOverlay::Config overlay_cfg{};
                overlay_cfg.prefer_warp = false;
                overlay_cfg.enable_f2_toggle = false;
                overlay_cfg.use_default_window = false;
                overlay.set_render_fn([&overlay, &core, &overlay_state]() {
                    render_vise_mod_menu(overlay, core, overlay_state);
                });
                if (luau_set_ui_bridge != nullptr && luau_dispatch_ui != nullptr) {
                    const auto imgui_bridge = vise::core::make_imgui_ui_draw_bridge();
                    luau_ui_bridge.size = sizeof(vise_luau_ui_bridge_v1);
                    luau_ui_bridge.ctx = imgui_bridge.ctx;
                    luau_ui_bridge.begin_window = imgui_bridge.begin_window;
                    luau_ui_bridge.end_window = imgui_bridge.end_window;
                    luau_ui_bridge.text = imgui_bridge.text;
                    luau_ui_bridge.button = imgui_bridge.button;
                    luau_ui_bridge.checkbox = imgui_bridge.checkbox;
                    luau_ui_bridge.slider_float = imgui_bridge.slider_float;
                    luau_ui_bridge.slider_int = imgui_bridge.slider_int;
                    luau_ui_bridge.separator = imgui_bridge.separator;
                    luau_ui_bridge.same_line = imgui_bridge.same_line;
                    luau_ui_bridge.push_color = imgui_bridge.push_style_color;
                    luau_ui_bridge.pop_color = imgui_bridge.pop_style_color;
                    luau_ui_bridge.draw_rect = imgui_bridge.draw_rect;
                    luau_ui_bridge.draw_text = imgui_bridge.draw_text;
                    luau_ui_bridge.draw_line = imgui_bridge.draw_line;
                    if (luau_set_ui_bridge(&luau_ui_bridge) == VISE_OK) {
                        luau_ui_bound = true;
                        overlay.set_hud_fn([&overlay, luau_dispatch_ui]() {
                            (void)luau_dispatch_ui(overlay.visible() ? 1 : 0);
                        });
                        log(VISE_LOG_INFO, "Luau custom UI/HUD bridge bound to DX12 ImGui overlay");
                    }
                }
                const HRESULT overlay_hr = overlay.install_auto_hook(overlay_cfg);
                if (SUCCEEDED(overlay_hr)) {
                    overlay_installed = true;
                    log(VISE_LOG_INFO, "DX12 ImGui overlay installed (toggle: Insert)");
                } else {
                    if (luau_ui_bound) {
                        (void)luau_set_ui_bridge(nullptr);
                        luau_ui_bound = false;
                    }
                    overlay.set_hud_fn({});
                    overlay.set_render_fn({});
                    log(VISE_LOG_WARN,
                        "DX12 ImGui overlay installation failed (hr=" +
                            format_hex_u32(static_cast<uint32_t>(overlay_hr)) +
                            "); continuing without overlay");
                }
            } else {
                log(VISE_LOG_INFO, "DX12 ImGui overlay disabled by config (enable_overlay=false)");
            }
#endif

            const auto tick_interval =
                std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                    std::chrono::duration<double>(1.0 / static_cast<double>(config.tick_hz)));

            vise::core::InlineHook script_hook{};
            bool using_script_thread_hook = false;
            if (matched_profile->script_tick.has_value() &&
                matched_profile->script_tick->rva < match->identity.image_size) {
                const auto& hook_cfg = *matched_profile->script_tick;
                void* target_addr = reinterpret_cast<void*>(
                    static_cast<uintptr_t>(matched_base + hook_cfg.rva));
                std::string hook_error;

                g_script_bridge.active.store(false, std::memory_order_relaxed);
                g_script_bridge.core = &core;
#if defined(VISE_CORE_HAS_DX12_OVERLAY) && VISE_CORE_HAS_DX12_OVERLAY
                g_script_bridge.native_registry =
                    (verified_natives > 0u) ? &native_registry : nullptr;
                g_script_bridge.overlay_state =
                    overlay_installed ? &overlay_state : nullptr;
                g_script_bridge.log_fn = &CoreRuntime::overlay_log_sink;
                g_script_bridge.log_ctx = this;
#endif
                g_script_bridge.tick_interval = tick_interval;
                g_script_bridge.total_ticks = 0u;
                g_script_bridge.initialized_clock = false;
                g_script_bridge.original_interp = nullptr;

                if (script_hook.install(target_addr,
                                        reinterpret_cast<void*>(&script_tick_detour),
                                        hook_cfg.prologue,
                                        hook_cfg.patch_len,
                                        &hook_error)) {
                    g_script_bridge.original_interp =
                        reinterpret_cast<Gta6ScriptInterpFn>(script_hook.trampoline());
                    g_script_bridge.active.store(true, std::memory_order_release);
                    using_script_thread_hook = true;
                    log(VISE_LOG_INFO,
                        "script-thread inline hook installed at " +
                            format_hex_u64(matched_base + hook_cfg.rva) +
                            " (rva=" + format_hex_u32(hook_cfg.rva) +
                            ", patch_len=" + std::to_string(hook_cfg.patch_len) + ")");
                } else {
                    log(VISE_LOG_WARN,
                        "script-thread inline hook skipped (" + hook_error +
                            "); using worker tick loop");
                }
            }

            uint64_t total_ticks = 0u;
            if (using_script_thread_hook) {
                std::unique_lock<std::mutex> lock(wait_mutex_);
                wait_cv_.wait(lock, [this]() { return stop_requested_; });

                g_script_bridge.active.store(false, std::memory_order_release);
                const auto drain_deadline =
                    std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
                while (g_script_bridge.in_dispatch.load(std::memory_order_acquire) != 0u &&
                       std::chrono::steady_clock::now() < drain_deadline) {
                    std::this_thread::yield();
                }
                (void)script_hook.uninstall();
                g_script_bridge.core = nullptr;
#if defined(VISE_CORE_HAS_DX12_OVERLAY) && VISE_CORE_HAS_DX12_OVERLAY
                g_script_bridge.native_registry = nullptr;
                g_script_bridge.overlay_state = nullptr;
                g_script_bridge.log_fn = nullptr;
                g_script_bridge.log_ctx = nullptr;
#endif
                g_script_bridge.original_interp = nullptr;
                total_ticks = g_script_bridge.total_ticks;
                log(VISE_LOG_INFO, "script-thread inline hook uninstalled");
            } else {
                auto last_tick = std::chrono::steady_clock::now();
                auto next_tick = last_tick + tick_interval;

                while (true) {
                    {
                        std::unique_lock<std::mutex> lock(wait_mutex_);
                        const auto wait_now = std::chrono::steady_clock::now();
                        const auto remaining = (next_tick > wait_now)
                                                   ? (next_tick - wait_now)
                                                   : std::chrono::steady_clock::duration::zero();
                        if (wait_cv_.wait_for(lock, remaining,
                                              [this]() { return stop_requested_; }))
                            break;
                    }

                    const auto now = std::chrono::steady_clock::now();
                    const double raw_dt = std::chrono::duration<double>(now - last_tick).count();
                    last_tick = now;

                    const double dt_seconds = std::clamp(raw_dt, 0.001, 0.25);
                    {
                        std::lock_guard<std::mutex> core_lock(g_core_dispatch_mutex);
                        (void)core.dispatch(dt_seconds);
                    }
                    ++total_ticks;
                    g_tick_count.store(total_ticks, std::memory_order_relaxed);

                    next_tick += tick_interval;
                    if (next_tick < now)
                        next_tick = now + tick_interval;
                }
            }

#if defined(VISE_CORE_HAS_DX12_OVERLAY) && VISE_CORE_HAS_DX12_OVERLAY
            if (overlay_installed) {
                overlay.uninstall();
                overlay.set_hud_fn({});
                overlay.set_render_fn({});
                overlay_installed = false;
                log(VISE_LOG_INFO, "DX12 ImGui overlay uninstalled");
            }
            if (luau_ui_bound && luau_set_ui_bridge != nullptr) {
                (void)luau_set_ui_bridge(nullptr);
                luau_ui_bound = false;
            }
#endif

            core.set_native_registry(nullptr);
            log(VISE_LOG_INFO, "tick loop stopped; total_ticks=" + std::to_string(total_ticks));
            log(VISE_LOG_INFO, "unloading plugins");
            manager.unload_all();
            g_luau_watch_active.store(0u, std::memory_order_relaxed);
            log(VISE_LOG_INFO, "vise_core worker stopped");
        } catch (...) {
            g_script_bridge.active.store(false, std::memory_order_release);
#if defined(VISE_CORE_HAS_DX12_OVERLAY) && VISE_CORE_HAS_DX12_OVERLAY
            g_script_bridge.native_registry = nullptr;
            g_script_bridge.overlay_state = nullptr;
            g_script_bridge.log_fn = nullptr;
            g_script_bridge.log_ctx = nullptr;
#endif
            log(VISE_LOG_ERROR, "unexpected exception in vise_core worker thread");
            g_luau_watch_active.store(0u, std::memory_order_relaxed);
            g_state.store(VISE_CORE_FAILED, std::memory_order_release);
        }
    }

    std::mutex lifecycle_mutex_;
    std::mutex log_mutex_;
    std::ofstream log_stream_;
    std::atomic<int32_t> min_log_level_{static_cast<int32_t>(VISE_LOG_INFO)};
    std::mutex wait_mutex_;
    std::condition_variable wait_cv_;
    bool active_ = false;
    bool stop_requested_ = false;
    std::thread worker_;
};

CoreRuntime& runtime()
{
    // Intentionally immortal on process exit: destroying a joinable std::thread
    // during DLL_PROCESS_DETACH (lpvReserved != nullptr) calls std::terminate()
    // (0xC0000409) or deadlocks the loader lock. Explicit teardown uses
    // vise_core_shutdown().
    static CoreRuntime* instance = new CoreRuntime();
    return *instance;
}

} // namespace

extern "C" {

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_core_module = hinst;
        DisableThreadLibraryCalls(hinst);
    }
    return TRUE;
}

VISE_CORE_API int VISE_CALL vise_core_bootstrap(const wchar_t* root_dir)
{
    try {
        return runtime().bootstrap(root_dir);
    } catch (...) {
        return 0;
    }
}

VISE_CORE_API void VISE_CALL vise_core_shutdown(void)
{
    try {
        runtime().shutdown();
    } catch (...) {
    }
}

VISE_CORE_API int VISE_CALL vise_core_get_status(vise_core_status_info_t* out_status)
{
    if (!out_status || out_status->size < VISE_CORE_STATUS_INFO_V1_SIZE)
        return 0;

    const uint32_t requested_size = out_status->size;
    const uint32_t full_size = static_cast<uint32_t>(sizeof(vise_core_status_info_t));
    const uint32_t copy_size = (requested_size < full_size) ? requested_size : full_size;

    vise_core_status_info_t snapshot{};
    snapshot.size = copy_size;
    snapshot.state = g_state.load(std::memory_order_acquire);
    snapshot.loaded_plugins = g_loaded_plugins.load(std::memory_order_relaxed);
    snapshot.failed_plugins = g_failed_plugins.load(std::memory_order_relaxed);
    snapshot.matched_image_base = g_matched_image_base.load(std::memory_order_relaxed);
    snapshot.tick_count = g_tick_count.load(std::memory_order_relaxed);
    snapshot.luau_watch_active = g_luau_watch_active.load(std::memory_order_relaxed);
    snapshot.reserved = 0u;

    std::memcpy(out_status, &snapshot, copy_size);
    return 1;
}

} // extern "C"

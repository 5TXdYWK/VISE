#pragma once

/*
 * VISE High-Level C++20 Modding SDK (GTA VI 1.0.2.1).
 *
 * Pure portable, header-only C++20 ergonomics layered over <vise.hpp> and
 * <vise_natives.hpp> with zero <Windows.h> or third-party dependencies.
 *
 * Key GTA VI 1.0.2.1 (Scarlett) ABI conventions encoded in this header:
 *  - Entity / Ped / Vehicle handles are 16-byte vise::NativeHandle (2 u64 cells).
 *  - ENTITY::GET_ENTITY_HEADING and CAMERA::GET_GAMEPLAY_CAM_ROT return RADIANS
 *    (not degrees). Explicit *_rad() and *_deg() helpers are provided.
 *  - CModelInfo keys use 64-bit case-insensitive MurmurHash3_x64_128 low64
 *    (vise::game::model_hash64), whereas weather, weapons, and timecycles use
 *    32-bit case-insensitive JOAAT (vise::game::joaat32).
 *  - Vector out-pointers for natives that write via aligned SIMD stores
 *    (e.g. GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD, GET_SHAPE_TEST_RESULT)
 *    require 16-byte alignment (vise::game::AlignedVec3).
 */

#include "vise.hpp"
#include "vise_natives.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>

namespace vise::game {

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kDegToRad = kPi / 180.0f;
inline constexpr float kRadToDeg = 180.0f / kPi;

[[nodiscard]] constexpr float deg_to_rad(float degrees) noexcept
{
    return degrees * kDegToRad;
}

[[nodiscard]] constexpr float rad_to_deg(float radians) noexcept
{
    return radians * kRadToDeg;
}

[[nodiscard]] constexpr bool handles_equal(vise::NativeHandle a, vise::NativeHandle b) noexcept
{
    return a.lo == b.lo && a.hi == b.hi;
}

[[nodiscard]] inline bool is_finite(vise::Vec3 v) noexcept
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

/* Converts GTA VI 1.0.2.1 Euler camera/entity angles (in radians) to a unit forward vector. */
[[nodiscard]] inline vise::Vec3 rot_rad_to_forward(vise::Vec3 rot_rad) noexcept
{
    const float cos_x = std::cos(rot_rad.x);
    return {
        -std::sin(rot_rad.z) * cos_x,
        std::cos(rot_rad.z) * cos_x,
        std::sin(rot_rad.x),
    };
}

namespace detail {

template <typename>
inline constexpr bool kAlwaysFalse = false;

[[nodiscard]] constexpr uint8_t ascii_lower(char c) noexcept
{
    const auto u = static_cast<uint8_t>(static_cast<unsigned char>(c));
    if (u >= static_cast<uint8_t>('A') && u <= static_cast<uint8_t>('Z'))
        return static_cast<uint8_t>(u + static_cast<uint8_t>('a' - 'A'));
    return u;
}

/* Matches GTA VI 1.0.2.1 CModelInfo lowercase table (A-Z -> a-z and '\\' -> '/'). */
[[nodiscard]] constexpr uint8_t model_lower(char c) noexcept
{
    if (c == '\\')
        return static_cast<uint8_t>('/');
    return ascii_lower(c);
}

[[nodiscard]] constexpr uint64_t rotl64(uint64_t x, uint32_t r) noexcept
{
    return (x << r) | (x >> (64u - r));
}

[[nodiscard]] constexpr uint64_t fmix64(uint64_t k) noexcept
{
    k ^= k >> 33u;
    k *= 0xff51afd7ed558ccdULL;
    k ^= k >> 33u;
    k *= 0xc4ceb9fe1a85ec53ULL;
    k ^= k >> 33u;
    return k;
}

} /* namespace detail */

/* Case-insensitive ASCII 32-bit Jenkins One-At-A-Time hash (weather, weapons, timecycles). */
[[nodiscard]] constexpr uint32_t joaat32(std::string_view text) noexcept
{
    uint32_t h = 0u;
    for (char ch : text) {
        h += static_cast<uint32_t>(detail::ascii_lower(ch));
        h += (h << 10u);
        h ^= (h >> 6u);
    }
    h += (h << 3u);
    h ^= (h >> 11u);
    h += (h << 15u);
    return h;
}

/* Case-insensitive ASCII 64-bit MurmurHash3_x64_128 (seed 0, low 64 bits), matching
 * GTA VI 1.0.2.1 CModelInfo::GetBaseModelInfoFromHashKey for vehicles/peds/objects. */
[[nodiscard]] constexpr uint64_t model_hash64(std::string_view text) noexcept
{
    constexpr uint64_t c1 = 0x87c37b91114253d5ULL;
    constexpr uint64_t c2 = 0x4cf5ad432745937fULL;

    const std::size_t len = text.size();
    const std::size_t nblocks = len / 16u;
    uint64_t h1 = 0u;
    uint64_t h2 = 0u;

    for (std::size_t i = 0u; i < nblocks; ++i) {
        uint64_t k1 = 0u;
        uint64_t k2 = 0u;
        const std::size_t base = i * 16u;
        for (std::size_t b = 0u; b < 8u; ++b) {
            k1 |= static_cast<uint64_t>(detail::model_lower(text[base + b])) << (b * 8u);
            k2 |= static_cast<uint64_t>(detail::model_lower(text[base + 8u + b])) << (b * 8u);
        }

        k1 *= c1;
        k1 = detail::rotl64(k1, 31u);
        k1 *= c2;
        h1 ^= k1;

        h1 = detail::rotl64(h1, 27u);
        h1 += h2;
        h1 = h1 * 5u + 0x52dce729ULL;

        k2 *= c2;
        k2 = detail::rotl64(k2, 33u);
        k2 *= c1;
        h2 ^= k2;

        h2 = detail::rotl64(h2, 31u);
        h2 += h1;
        h2 = h2 * 5u + 0x38495ab5ULL;
    }

    const std::size_t tail = nblocks * 16u;
    uint64_t k1 = 0u;
    uint64_t k2 = 0u;

    switch (len & 15u) {
    case 15u: k2 ^= static_cast<uint64_t>(detail::model_lower(text[tail + 14u])) << 48u; [[fallthrough]];
    case 14u: k2 ^= static_cast<uint64_t>(detail::model_lower(text[tail + 13u])) << 40u; [[fallthrough]];
    case 13u: k2 ^= static_cast<uint64_t>(detail::model_lower(text[tail + 12u])) << 32u; [[fallthrough]];
    case 12u: k2 ^= static_cast<uint64_t>(detail::model_lower(text[tail + 11u])) << 24u; [[fallthrough]];
    case 11u: k2 ^= static_cast<uint64_t>(detail::model_lower(text[tail + 10u])) << 16u; [[fallthrough]];
    case 10u: k2 ^= static_cast<uint64_t>(detail::model_lower(text[tail + 9u])) << 8u; [[fallthrough]];
    case 9u:
        k2 ^= static_cast<uint64_t>(detail::model_lower(text[tail + 8u]));
        k2 *= c2;
        k2 = detail::rotl64(k2, 33u);
        k2 *= c1;
        h2 ^= k2;
        [[fallthrough]];
    case 8u: k1 ^= static_cast<uint64_t>(detail::model_lower(text[tail + 7u])) << 56u; [[fallthrough]];
    case 7u: k1 ^= static_cast<uint64_t>(detail::model_lower(text[tail + 6u])) << 48u; [[fallthrough]];
    case 6u: k1 ^= static_cast<uint64_t>(detail::model_lower(text[tail + 5u])) << 40u; [[fallthrough]];
    case 5u: k1 ^= static_cast<uint64_t>(detail::model_lower(text[tail + 4u])) << 32u; [[fallthrough]];
    case 4u: k1 ^= static_cast<uint64_t>(detail::model_lower(text[tail + 3u])) << 24u; [[fallthrough]];
    case 3u: k1 ^= static_cast<uint64_t>(detail::model_lower(text[tail + 2u])) << 16u; [[fallthrough]];
    case 2u: k1 ^= static_cast<uint64_t>(detail::model_lower(text[tail + 1u])) << 8u; [[fallthrough]];
    case 1u:
        k1 ^= static_cast<uint64_t>(detail::model_lower(text[tail + 0u]));
        k1 *= c1;
        k1 = detail::rotl64(k1, 31u);
        k1 *= c2;
        h1 ^= k1;
        break;
    default:
        break;
    }

    h1 ^= static_cast<uint64_t>(len);
    h2 ^= static_cast<uint64_t>(len);

    h1 += h2;
    h2 += h1;

    h1 = detail::fmix64(h1);
    h2 = detail::fmix64(h2);

    h1 += h2;
    return h1;
}

/* 16-byte aligned 4-float buffer required by native out-pointers that store via
 * aligned SIMD instructions (vmovaps), such as GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD
 * and GET_SHAPE_TEST_RESULT. */
struct alignas(16) AlignedVec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;

    [[nodiscard]] constexpr vise::Vec3 to_vec3() const noexcept { return {x, y, z}; }

    [[nodiscard]] static constexpr AlignedVec3 from_vec3(vise::Vec3 v) noexcept
    {
        return {v.x, v.y, v.z, 0.0f};
    }
};

static_assert(alignof(AlignedVec3) == 16u, "AlignedVec3 must be 16-byte aligned for vmovaps");
static_assert(sizeof(AlignedVec3) == 16u, "AlignedVec3 must be 16 bytes");

/* Type-safe variadic native invoker built over vise::Host (ABI 1.1). */
class NativeInvoker {
public:
    NativeInvoker() noexcept = default;
    NativeInvoker(vise::Host host) noexcept : host_(host) {}
    explicit NativeInvoker(const vise_host_api_v1* host) noexcept : host_(host) {}

    void bind(vise::Host host) noexcept { host_ = host; }
    void bind(const vise_host_api_v1* host) noexcept { host_ = vise::Host(host); }

    [[nodiscard]] vise::Host host() const noexcept { return host_; }

    [[nodiscard]] bool ready() const noexcept
    {
        return static_cast<bool>(host_) && host_.has_natives();
    }

    template <typename T>
    static bool push_arg(vise::NativeCall& nc, const T& value) noexcept
    {
        using V = std::decay_t<T>;
        if constexpr (std::is_same_v<V, vise::NativeHandle>) {
            return nc.push_handle(value);
        } else if constexpr (std::is_same_v<V, vise::Vec3>) {
            return nc.push_vec3(value);
        } else if constexpr (std::is_same_v<V, bool>) {
            return nc.push_bool(value);
        } else if constexpr (std::is_same_v<V, float>) {
            return nc.push_f32(value);
        } else if constexpr (std::is_same_v<V, int32_t>) {
            return nc.push_i32(value);
        } else if constexpr (std::is_same_v<V, uint32_t>) {
            return nc.push_u32(value);
        } else if constexpr (std::is_same_v<V, int64_t>) {
            return nc.push_i64(value);
        } else if constexpr (std::is_same_v<V, uint64_t>) {
            return nc.push_u64(value);
        } else if constexpr (std::is_pointer_v<V>) {
            return nc.push_u64(static_cast<uint64_t>(reinterpret_cast<std::uintptr_t>(value)));
        } else {
            static_assert(detail::kAlwaysFalse<V>, "Unsupported native argument type");
            return false;
        }
    }

    template <typename Ret>
    [[nodiscard]] static Ret read_return(const vise::NativeCall& nc) noexcept
    {
        if constexpr (std::is_same_v<Ret, bool>) {
            return nc.return_bool();
        } else if constexpr (std::is_same_v<Ret, int32_t>) {
            return nc.return_i32();
        } else if constexpr (std::is_same_v<Ret, uint32_t>) {
            return static_cast<uint32_t>(nc.return_u64());
        } else if constexpr (std::is_same_v<Ret, int64_t>) {
            return static_cast<int64_t>(nc.return_u64());
        } else if constexpr (std::is_same_v<Ret, uint64_t>) {
            return nc.return_u64();
        } else if constexpr (std::is_same_v<Ret, float>) {
            return nc.return_f32();
        } else if constexpr (std::is_same_v<Ret, vise::NativeHandle>) {
            return nc.return_handle();
        } else if constexpr (std::is_same_v<Ret, vise::Vec3>) {
            return nc.return_vec3();
        } else {
            static_assert(detail::kAlwaysFalse<Ret>, "Unsupported native return type");
            return Ret{};
        }
    }

    template <typename... Args>
    bool invoke_void(uint64_t native_hash, const Args&... args) const noexcept
    {
        if (!ready())
            return false;
        vise::NativeCall nc{};
        if (!(push_arg(nc, args) && ...))
            return false;
        return host_.invoke_native(native_hash, nc) == VISE_OK;
    }

    template <typename Ret, typename... Args>
    [[nodiscard]] std::optional<Ret> try_call(uint64_t native_hash, const Args&... args) const noexcept
    {
        static_assert(!std::is_void_v<Ret>, "Use invoke_void() for void-returning natives");
        if (!ready())
            return std::nullopt;
        vise::NativeCall nc{};
        if (!(push_arg(nc, args) && ...))
            return std::nullopt;
        if (host_.invoke_native(native_hash, nc) != VISE_OK)
            return std::nullopt;
        return read_return<Ret>(nc);
    }

    template <typename Ret = void, typename... Args>
    Ret call(uint64_t native_hash, const Args&... args) const noexcept
    {
        if constexpr (std::is_void_v<Ret>) {
            (void)invoke_void(native_hash, args...);
            return;
        } else {
            const auto result = try_call<Ret>(native_hash, args...);
            return result.has_value() ? *result : Ret{};
        }
    }

    bool call_raw(uint64_t native_hash, vise::NativeCall& nc) const noexcept
    {
        if (!ready())
            return false;
        return host_.invoke_native(native_hash, nc) == VISE_OK;
    }

private:
    vise::Host host_{nullptr};
};

/* Ergonomic wrapper around a 16-byte GTA VI 1.0.2.1 entity handle. */
class Entity {
public:
    Entity() noexcept = default;
    Entity(NativeInvoker inv, vise::NativeHandle handle) noexcept : inv_(inv), handle_(handle) {}
    Entity(vise::Host host, vise::NativeHandle handle) noexcept : inv_(host), handle_(handle) {}
    Entity(const vise_host_api_v1* host, vise::NativeHandle handle) noexcept
        : inv_(host), handle_(handle)
    {
    }

    [[nodiscard]] vise::NativeHandle handle() const noexcept { return handle_; }
    [[nodiscard]] bool valid() const noexcept { return handle_.valid(); }
    explicit operator bool() const noexcept { return valid(); }

    [[nodiscard]] bool exists() const noexcept
    {
        return valid() && inv_.call<bool>(vise::natives::ENTITY::DOES_ENTITY_EXIST, handle_);
    }

    [[nodiscard]] vise::Vec3 coords(bool alive = true) const noexcept
    {
        if (!valid())
            return {};
        return inv_.call<vise::Vec3>(vise::natives::ENTITY::GET_ENTITY_COORDS, handle_, alive);
    }

    bool set_coords(vise::Vec3 pos, bool x_axis = false, bool y_axis = false, bool z_axis = false,
                    float unk = 0.0f) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::ENTITY::SET_ENTITY_COORDS_NO_OFFSET,
                                handle_, pos, x_axis, y_axis, z_axis, unk);
    }

    bool set_coords_and_heading(vise::Vec3 pos, float heading_radians, bool clear_area = false,
                                bool keep_tasks = false, float unk = 0.0f) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::ENTITY::_SET_ENTITY_COORDS_AND_HEADING_NO_OFFSET,
                                handle_, pos, heading_radians, clear_area, keep_tasks, unk);
    }

    bool teleport(vise::Vec3 pos, float heading_radians) const noexcept
    {
        return set_coords_and_heading(pos, heading_radians, false, false, 0.0f);
    }

    bool teleport(vise::Vec3 pos) const noexcept
    {
        if (!valid())
            return false;
        const float current = heading_rad();
        return teleport(pos, std::isfinite(current) ? current : 0.0f);
    }

    /* GTA VI 1.0.2.1 ENTITY::GET_ENTITY_HEADING returns radians. */
    [[nodiscard]] float heading_rad() const noexcept
    {
        if (!valid())
            return 0.0f;
        return inv_.call<float>(vise::natives::ENTITY::GET_ENTITY_HEADING, handle_);
    }

    [[nodiscard]] float heading_deg() const noexcept { return rad_to_deg(heading_rad()); }

    bool set_heading_rad(float radians) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::ENTITY::SET_ENTITY_HEADING, handle_, radians);
    }

    bool set_heading_deg(float degrees) const noexcept
    {
        return set_heading_rad(deg_to_rad(degrees));
    }

    [[nodiscard]] vise::Vec3 rotation_rad(int32_t rot_order = 2) const noexcept
    {
        if (!valid())
            return {};
        return inv_.call<vise::Vec3>(vise::natives::ENTITY::GET_ENTITY_ROTATION, handle_, rot_order);
    }

    bool set_rotation_rad(vise::Vec3 rot_rad, int32_t rot_order = 2,
                          bool dead_check = true) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::ENTITY::SET_ENTITY_ROTATION,
                                handle_, rot_rad, rot_order, dead_check);
    }

    [[nodiscard]] vise::Vec3 forward() const noexcept
    {
        if (!valid())
            return {};
        return inv_.call<vise::Vec3>(vise::natives::ENTITY::GET_ENTITY_FORWARD_VECTOR, handle_);
    }

    [[nodiscard]] float speed() const noexcept
    {
        if (!valid())
            return 0.0f;
        return inv_.call<float>(vise::natives::ENTITY::GET_ENTITY_SPEED, handle_);
    }

    [[nodiscard]] vise::Vec3 speed_vector(bool relative = false) const noexcept
    {
        if (!valid())
            return {};
        return inv_.call<vise::Vec3>(vise::natives::ENTITY::GET_ENTITY_SPEED_VECTOR,
                                     handle_, relative);
    }

    bool set_velocity(vise::Vec3 velocity) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::ENTITY::SET_ENTITY_VELOCITY, handle_, velocity);
    }

    [[nodiscard]] uint64_t model_hash() const noexcept
    {
        if (!valid())
            return 0u;
        return inv_.call<uint64_t>(vise::natives::ENTITY::GET_ENTITY_MODEL, handle_);
    }

    [[nodiscard]] int32_t health() const noexcept
    {
        if (!valid())
            return 0;
        return inv_.call<int32_t>(vise::natives::ENTITY::GET_ENTITY_HEALTH, handle_);
    }

    bool set_health(int32_t value, vise::NativeHandle instigator = {}, bool p3 = false,
                    bool p4 = false) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::ENTITY::SET_ENTITY_HEALTH,
                                handle_, value, instigator, p3, p4);
    }

    bool set_invincible(bool enabled) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::ENTITY::SET_ENTITY_INVINCIBLE, handle_, enabled);
    }

    bool set_visible(bool visible) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::ENTITY::SET_ENTITY_VISIBLE, handle_, visible);
    }

    bool set_alpha(int32_t alpha, bool skin = false) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::ENTITY::SET_ENTITY_ALPHA, handle_, alpha, skin);
    }

    bool reset_alpha() const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::ENTITY::RESET_ENTITY_ALPHA, handle_);
    }

    bool set_has_gravity(bool enabled) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::ENTITY::SET_ENTITY_HAS_GRAVITY, handle_, enabled);
    }

    bool set_frozen(bool frozen) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::ENTITY::FREEZE_ENTITY_POSITION, handle_, frozen);
    }

    bool set_collision_disabled(bool enabled, bool keep_physics = true) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::ENTITY::SET_ENTITY_COMPLETELY_DISABLE_COLLISION,
                                handle_, enabled, keep_physics);
    }

    bool delete_deferred() const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::ENTITY::_DELETE_ENTITY_DEFERRED, handle_);
    }

protected:
    NativeInvoker inv_{};
    vise::NativeHandle handle_{};
};

/* Ergonomic vehicle wrapper extending Entity with verified 1.0.2.1 VEHICLE:: natives. */
class Vehicle : public Entity {
public:
    using Entity::Entity;

    bool repair() const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::VEHICLE::SET_VEHICLE_FIXED, handle_);
    }

    bool set_dirt_level(float level) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::VEHICLE::SET_VEHICLE_DIRT_LEVEL, handle_, level);
    }

    bool wash() const noexcept { return set_dirt_level(0.0f); }

    bool set_tyres_can_burst(bool can_burst) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::VEHICLE::SET_VEHICLE_TYRES_CAN_BURST,
                                handle_, can_burst);
    }

    bool set_on_ground_properly(bool p1 = true, int32_t p2 = 0, bool p3 = false) const noexcept
    {
        if (!valid())
            return false;
        return inv_.call<bool>(vise::natives::VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY,
                               handle_, p1, p2, p3);
    }

    [[nodiscard]] bool is_on_all_wheels() const noexcept
    {
        if (!valid())
            return false;
        return inv_.call<bool>(vise::natives::VEHICLE::IS_VEHICLE_ON_ALL_WHEELS, handle_);
    }

    bool set_forward_speed(float speed_mps, bool unk = false) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::VEHICLE::SET_VEHICLE_FORWARD_SPEED,
                                handle_, speed_mps, unk);
    }

    bool set_engine_on(bool on, bool instantly = true,
                       bool disable_auto_start = false) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::VEHICLE::SET_VEHICLE_ENGINE_ON,
                                handle_, on, instantly, disable_auto_start);
    }

    bool set_engine_health(float engine_health) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::VEHICLE::SET_VEHICLE_ENGINE_HEALTH,
                                handle_, engine_health);
    }

    bool set_doors_locked(int32_t lock_state) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::VEHICLE::SET_VEHICLE_DOORS_LOCKED,
                                handle_, lock_state);
    }

    bool set_gravity(bool enabled) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::VEHICLE::SET_VEHICLE_GRAVITY, handle_, enabled);
    }

    bool modify_top_speed(float multiplier) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::VEHICLE::MODIFY_VEHICLE_TOP_SPEED,
                                handle_, multiplier);
    }

    bool set_nitrous_level(float level) const noexcept
    {
        if (!valid())
            return false;
        return inv_.invoke_void(vise::natives::VEHICLE::_SET_NITROUS_LEVEL, handle_, level);
    }

    bool warp_ped_into(vise::NativeHandle ped, int32_t seat_index = -1) const noexcept
    {
        if (!valid() || !ped.valid())
            return false;
        return inv_.invoke_void(vise::natives::TASK::TASK_WARP_PED_INTO_VEHICLE,
                                ped, handle_, seat_index);
    }

    [[nodiscard]] vise::NativeHandle ped_in_seat(int32_t seat_index = -1) const noexcept
    {
        if (!valid())
            return {};
        return inv_.call<vise::NativeHandle>(vise::natives::VEHICLE::GET_LAST_PED_IN_VEHICLE_SEAT,
                                             handle_, seat_index);
    }
};

/* Ergonomic weapon operations for GTA VI 1.0.2.1 (32-bit JOAAT weapon keys). */
class Weapon {
public:
    Weapon() noexcept = default;
    explicit Weapon(NativeInvoker inv) noexcept : inv_(inv) {}
    explicit Weapon(vise::Host host) noexcept : inv_(host) {}
    explicit Weapon(const vise_host_api_v1* host) noexcept : inv_(host) {}

    [[nodiscard]] bool is_valid(uint32_t weapon_hash) const noexcept
    {
        return inv_.call<bool>(vise::natives::WEAPON::IS_WEAPON_VALID, weapon_hash);
    }

    [[nodiscard]] bool is_valid(std::string_view weapon_name) const noexcept
    {
        return is_valid(joaat32(weapon_name));
    }

    [[nodiscard]] bool ped_has(vise::NativeHandle ped, uint32_t weapon_hash,
                               int32_t p2 = 0, bool p3 = false) const noexcept
    {
        if (!ped.valid())
            return false;
        return inv_.call<bool>(vise::natives::WEAPON::HAS_PED_GOT_WEAPON,
                               ped, weapon_hash, p2, p3);
    }

    [[nodiscard]] bool ped_has(vise::NativeHandle ped, std::string_view weapon_name,
                               int32_t p2 = 0, bool p3 = false) const noexcept
    {
        return ped_has(ped, joaat32(weapon_name), p2, p3);
    }

    [[nodiscard]] std::optional<uint32_t> current_weapon(vise::NativeHandle ped,
                                                         int32_t p2 = 0,
                                                         bool p3 = false) const noexcept
    {
        if (!ped.valid())
            return std::nullopt;
        uint32_t out_hash = 0u;
        const auto ok = inv_.try_call<bool>(vise::natives::WEAPON::GET_CURRENT_PED_WEAPON,
                                            ped, &out_hash, p2, p3);
        if (!ok.has_value() || !*ok)
            return std::nullopt;
        return out_hash;
    }

    bool equip(vise::NativeHandle ped, uint32_t weapon_hash, bool force_in_hand = true,
               int32_t attach_point = 0, bool p4 = false, bool p5 = false,
               int32_t p6 = 4) const noexcept
    {
        if (!ped.valid())
            return false;
        return inv_.invoke_void(vise::natives::WEAPON::SET_CURRENT_PED_WEAPON,
                                ped, weapon_hash, force_in_hand, attach_point, p4, p5, p6);
    }

    bool equip(vise::NativeHandle ped, std::string_view weapon_name, bool force_in_hand = true,
               int32_t attach_point = 0, bool p4 = false, bool p5 = false,
               int32_t p6 = 4) const noexcept
    {
        return equip(ped, joaat32(weapon_name), force_in_hand, attach_point, p4, p5, p6);
    }

    bool refill_current_ammo(vise::NativeHandle ped) const noexcept
    {
        if (!ped.valid())
            return false;
        return inv_.call<bool>(vise::natives::WEAPON::_REFILL_AMMO_IN_CURRENT_PED_WEAPON, ped);
    }

    bool set_infinite_ammo_clip(vise::NativeHandle ped, bool enabled) const noexcept
    {
        if (!ped.valid())
            return false;
        return inv_.invoke_void(vise::natives::WEAPON::_SET_PED_INFINITE_AMMO_CLIP, ped, enabled);
    }

private:
    NativeInvoker inv_{};
};

/* Ergonomic player wrapper (defaults to local single-player index 0). */
class Player {
public:
    Player() noexcept = default;
    explicit Player(NativeInvoker inv, int32_t player_index = 0) noexcept
        : inv_(inv), player_index_(player_index)
    {
    }
    explicit Player(vise::Host host, int32_t player_index = 0) noexcept
        : inv_(host), player_index_(player_index)
    {
    }
    explicit Player(const vise_host_api_v1* host, int32_t player_index = 0) noexcept
        : inv_(host), player_index_(player_index)
    {
    }

    [[nodiscard]] static Player local(NativeInvoker inv) noexcept { return Player(inv, 0); }
    [[nodiscard]] static Player local(vise::Host host) noexcept { return Player(host, 0); }
    [[nodiscard]] static Player local(const vise_host_api_v1* host) noexcept
    {
        return Player(host, 0);
    }

    [[nodiscard]] int32_t index() const noexcept { return player_index_; }

    [[nodiscard]] int32_t id() const noexcept
    {
        return inv_.call<int32_t>(vise::natives::PLAYER::PLAYER_ID);
    }

    [[nodiscard]] vise::NativeHandle ped_handle() const noexcept
    {
        auto h = inv_.call<vise::NativeHandle>(vise::natives::PLAYER::GET_PLAYER_PED, player_index_);
        if (!h.valid() && player_index_ == 0)
            h = inv_.call<vise::NativeHandle>(vise::natives::PLAYER::PLAYER_PED_ID);
        return h;
    }

    [[nodiscard]] Entity ped() const noexcept { return Entity(inv_, ped_handle()); }

    [[nodiscard]] Vehicle current_vehicle(bool include_last = false) const noexcept
    {
        const auto h = ped_handle();
        if (!h.valid())
            return {};
        const auto veh = inv_.call<vise::NativeHandle>(
            vise::natives::PED::GET_VEHICLE_PED_IS_USING, h, include_last);
        return Vehicle(inv_, veh);
    }

    bool warp_into_vehicle(const Vehicle& veh, int32_t seat_index = -1) const noexcept
    {
        return veh.warp_ped_into(ped_handle(), seat_index);
    }

    /* Applies both ENTITY::SET_ENTITY_INVINCIBLE (ped handle) and
     * PLAYER::SET_PLAYER_INVINCIBLE (player index) for full 1.0.2.1 coverage. */
    bool set_invincible(bool enabled) const noexcept
    {
        const auto h = ped_handle();
        const bool ent_ok = h.valid() &&
            inv_.invoke_void(vise::natives::ENTITY::SET_ENTITY_INVINCIBLE, h, enabled);
        const bool plr_ok =
            inv_.invoke_void(vise::natives::PLAYER::SET_PLAYER_INVINCIBLE, player_index_, enabled);
        return ent_ok && plr_ok;
    }

    bool set_police_ignore(bool enabled) const noexcept
    {
        const auto h = ped_handle();
        if (!h.valid())
            return false;
        return inv_.invoke_void(vise::natives::PLAYER::SET_POLICE_IGNORE_PLAYER, h, enabled);
    }

    [[nodiscard]] int32_t wanted_level() const noexcept
    {
        const auto h = ped_handle();
        if (!h.valid())
            return 0;
        return inv_.call<int32_t>(vise::natives::PLAYER::GET_PLAYER_WANTED_LEVEL, h);
    }

    bool set_wanted_level(int32_t level) const noexcept
    {
        const auto h = ped_handle();
        if (!h.valid())
            return false;
        return inv_.invoke_void(vise::natives::PLAYER::_SET_WANTED_LEVEL_FOR_PED, h, level);
    }

    bool clear_wanted_level() const noexcept
    {
        const auto h = ped_handle();
        if (!h.valid())
            return false;
        return inv_.invoke_void(vise::natives::PLAYER::CLEAR_PLAYER_WANTED_LEVEL, h);
    }

    bool set_max_wanted_level(int32_t max_level) const noexcept
    {
        return inv_.invoke_void(vise::natives::PLAYER::SET_MAX_WANTED_LEVEL, max_level);
    }

    [[nodiscard]] int32_t max_wanted_level() const noexcept
    {
        return inv_.call<int32_t>(vise::natives::PLAYER::GET_MAX_WANTED_LEVEL);
    }

    [[nodiscard]] int32_t max_health() const noexcept
    {
        const auto h = ped_handle();
        if (!h.valid())
            return 0;
        return inv_.call<int32_t>(vise::natives::PED::GET_PED_MAX_HEALTH, h);
    }

    bool heal() const noexcept
    {
        const auto p = ped();
        if (!p.valid())
            return false;
        const int32_t max_hp = inv_.call<int32_t>(vise::natives::PED::GET_PED_MAX_HEALTH, p.handle());
        return p.set_health(max_hp > 0 ? max_hp : 200);
    }

    bool set_can_ragdoll(bool enabled) const noexcept
    {
        const auto h = ped_handle();
        if (!h.valid())
            return false;
        return inv_.invoke_void(vise::natives::PED::SET_PED_CAN_RAGDOLL, h, enabled);
    }

    bool set_move_rate(float multiplier) const noexcept
    {
        const auto h = ped_handle();
        if (!h.valid())
            return false;
        return inv_.invoke_void(vise::natives::PED::SET_PED_MOVE_RATE_OVERRIDE, h, multiplier);
    }

    bool restore_stamina(float amount = 1.0f) const noexcept
    {
        const auto h = ped_handle();
        if (!h.valid())
            return false;
        return inv_.invoke_void(vise::natives::PED::_RESTORE_PED_STAMINA, h, amount);
    }

    [[nodiscard]] bool is_shooting() const noexcept
    {
        const auto h = ped_handle();
        if (!h.valid())
            return false;
        return inv_.call<bool>(vise::natives::PED::IS_PED_SHOOTING, h);
    }

    [[nodiscard]] vise::Vec3 coords(bool alive = true) const noexcept { return ped().coords(alive); }
    [[nodiscard]] float heading_rad() const noexcept { return ped().heading_rad(); }
    [[nodiscard]] float heading_deg() const noexcept { return ped().heading_deg(); }
    bool teleport(vise::Vec3 pos) const noexcept { return ped().teleport(pos); }
    bool teleport(vise::Vec3 pos, float heading_radians) const noexcept
    {
        return ped().teleport(pos, heading_radians);
    }

private:
    NativeInvoker inv_{};
    int32_t player_index_ = 0;
};

/* Ergonomic gameplay camera helpers (GTA VI 1.0.2.1 returns Euler angles in radians). */
class Camera {
public:
    Camera() noexcept = default;
    explicit Camera(NativeInvoker inv) noexcept : inv_(inv) {}
    explicit Camera(vise::Host host) noexcept : inv_(host) {}
    explicit Camera(const vise_host_api_v1* host) noexcept : inv_(host) {}

    [[nodiscard]] vise::Vec3 coords() const noexcept
    {
        return inv_.call<vise::Vec3>(vise::natives::CAMERA::GET_GAMEPLAY_CAM_COORD);
    }

    /* GTA VI 1.0.2.1 CAMERA::GET_GAMEPLAY_CAM_ROT returns radians. */
    [[nodiscard]] vise::Vec3 cam_rot_rad(int32_t rot_order = 2) const noexcept
    {
        return inv_.call<vise::Vec3>(vise::natives::CAMERA::GET_GAMEPLAY_CAM_ROT, rot_order);
    }

    [[nodiscard]] vise::Vec3 cam_rot_deg(int32_t rot_order = 2) const noexcept
    {
        const auto r = cam_rot_rad(rot_order);
        return {rad_to_deg(r.x), rad_to_deg(r.y), rad_to_deg(r.z)};
    }

    [[nodiscard]] vise::Vec3 cam_forward(int32_t rot_order = 2) const noexcept
    {
        return rot_rad_to_forward(cam_rot_rad(rot_order));
    }

    [[nodiscard]] float fov() const noexcept
    {
        return inv_.call<float>(vise::natives::CAMERA::GET_GAMEPLAY_CAM_FOV);
    }

    bool set_shake_amplitude(float amplitude) const noexcept
    {
        return inv_.invoke_void(vise::natives::CAMERA::SET_GAMEPLAY_CAM_SHAKE_AMPLITUDE, amplitude);
    }

private:
    NativeInvoker inv_{};
};

/* Ergonomic world, clock, weather, streaming, and spatial-probe helpers. */
class World {
public:
    struct ClockTime {
        int32_t hours = 0;
        int32_t minutes = 0;
        int32_t seconds = 0;
    };

    struct WeatherState {
        uint32_t prev_hash = 0u;
        uint32_t next_hash = 0u;
        float blend = 0.0f;
    };

    struct GroundHit {
        float z = 0.0f;
        vise::Vec3 normal{};
    };

    struct RaycastHit {
        bool hit = false;
        vise::Vec3 coords{};
        vise::Vec3 normal{};
        vise::NativeHandle entity{};
    };

    World() noexcept = default;
    explicit World(NativeInvoker inv) noexcept : inv_(inv) {}
    explicit World(vise::Host host) noexcept : inv_(host) {}
    explicit World(const vise_host_api_v1* host) noexcept : inv_(host) {}

    [[nodiscard]] int32_t clock_hours() const noexcept
    {
        return inv_.call<int32_t>(vise::natives::CLOCK::GET_CLOCK_HOURS);
    }

    [[nodiscard]] int32_t clock_minutes() const noexcept
    {
        return inv_.call<int32_t>(vise::natives::CLOCK::GET_CLOCK_MINUTES);
    }

    [[nodiscard]] int32_t clock_seconds() const noexcept
    {
        return inv_.call<int32_t>(vise::natives::CLOCK::GET_CLOCK_SECONDS);
    }

    [[nodiscard]] ClockTime clock_time() const noexcept
    {
        return {clock_hours(), clock_minutes(), clock_seconds()};
    }

    bool set_clock_time(int32_t hours, int32_t minutes, int32_t seconds = 0,
                        bool force = true) const noexcept
    {
        return inv_.invoke_void(vise::natives::CLOCK::SET_CLOCK_TIME,
                                hours, minutes, seconds, force);
    }

    bool pause_clock(bool paused) const noexcept
    {
        return inv_.invoke_void(vise::natives::CLOCK::PAUSE_CLOCK, paused);
    }

    [[nodiscard]] bool is_clock_paused() const noexcept
    {
        return inv_.call<bool>(vise::natives::CLOCK::_IS_CLOCK_PAUSED);
    }

    [[nodiscard]] std::optional<WeatherState> weather_state() const noexcept
    {
        WeatherState state{};
        if (!inv_.invoke_void(vise::natives::MISC::GET_CURR_WEATHER_STATE,
                              &state.prev_hash, &state.next_hash, &state.blend)) {
            return std::nullopt;
        }
        return state;
    }

    bool set_weather(uint32_t prev_hash, uint32_t next_hash, float blend = 0.0f,
                     bool freeze = true) const noexcept
    {
        return inv_.invoke_void(vise::natives::MISC::SET_CURR_WEATHER_STATE,
                                prev_hash, next_hash, blend, freeze);
    }

    bool set_weather(uint32_t weather_hash, bool freeze = true) const noexcept
    {
        return set_weather(weather_hash, weather_hash, 0.0f, freeze);
    }

    bool set_weather(std::string_view weather_name, bool freeze = true) const noexcept
    {
        return set_weather(joaat32(weather_name), freeze);
    }

    bool force_lightning() const noexcept
    {
        return inv_.invoke_void(vise::natives::MISC::FORCE_LIGHTNING_FLASH);
    }

    bool set_rain(float intensity) const noexcept
    {
        return inv_.invoke_void(vise::natives::MISC::SET_RAIN, intensity);
    }

    bool set_wind_speed(float speed) const noexcept
    {
        return inv_.invoke_void(vise::natives::MISC::SET_WIND_SPEED, speed);
    }

    bool set_time_scale(float scale) const noexcept
    {
        return inv_.invoke_void(vise::natives::MISC::SET_TIME_SCALE, scale);
    }

    bool clear_area(vise::Vec3 center, float radius, uint32_t flags = 0u) const noexcept
    {
        return inv_.invoke_void(vise::natives::MISC::CLEAR_AREA, center, radius, flags);
    }

    [[nodiscard]] bool is_waypoint_active() const noexcept
    {
        return inv_.call<bool>(vise::natives::MAP::IS_WAYPOINT_ACTIVE);
    }

    [[nodiscard]] std::optional<vise::Vec3> waypoint_coords() const noexcept
    {
        if (!is_waypoint_active())
            return std::nullopt;
        return inv_.try_call<vise::Vec3>(vise::natives::MAP::_GET_WAYPOINT_COORDS);
    }

    [[nodiscard]] std::optional<GroundHit> ground_z_and_normal(vise::Vec3 probe) const noexcept
    {
        float ground_z = 0.0f;
        AlignedVec3 normal{};
        const auto ok = inv_.try_call<bool>(
            vise::natives::MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD, probe, &ground_z, &normal);
        if (!ok.has_value() || !*ok)
            return std::nullopt;
        return GroundHit{ground_z, normal.to_vec3()};
    }

    [[nodiscard]] std::optional<RaycastHit> raycast(vise::Vec3 from, vise::Vec3 to,
                                                    int32_t flags = -1,
                                                    vise::NativeHandle ignore_entity = {},
                                                    int32_t options = 4) const noexcept
    {
        const auto shape = inv_.try_call<int32_t>(
            vise::natives::SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE,
            from, to, flags, ignore_entity, options);
        if (!shape.has_value() || *shape == 0)
            return std::nullopt;

        int32_t did_hit = 0;
        AlignedVec3 hit_coords{};
        AlignedVec3 hit_normal{};
        vise::NativeHandle hit_entity{};
        const auto status = inv_.try_call<int32_t>(
            vise::natives::SHAPETEST::GET_SHAPE_TEST_RESULT,
            *shape, &did_hit, &hit_coords, &hit_normal, &hit_entity, false);
        if (!status.has_value() || *status != 2)
            return std::nullopt;

        return RaycastHit{
            did_hit != 0,
            hit_coords.to_vec3(),
            hit_normal.to_vec3(),
            hit_entity,
        };
    }

    /* 64-bit model streaming helpers (CModelInfo uses MurmurHash3_x64_128 low64). */
    [[nodiscard]] bool is_model_valid(uint64_t hash64) const noexcept
    {
        return inv_.call<bool>(vise::natives::STREAMING::IS_MODEL_VALID, hash64);
    }

    [[nodiscard]] bool is_model_valid(std::string_view model_name) const noexcept
    {
        return is_model_valid(model_hash64(model_name));
    }

    [[nodiscard]] bool is_model_vehicle(uint64_t hash64) const noexcept
    {
        return inv_.call<bool>(vise::natives::STREAMING::IS_MODEL_A_VEHICLE, hash64);
    }

    [[nodiscard]] bool is_model_vehicle(std::string_view model_name) const noexcept
    {
        return is_model_vehicle(model_hash64(model_name));
    }

    bool request_model(uint64_t hash64) const noexcept
    {
        return inv_.invoke_void(vise::natives::STREAMING::REQUEST_MODEL, hash64);
    }

    bool request_model(std::string_view model_name) const noexcept
    {
        return request_model(model_hash64(model_name));
    }

    [[nodiscard]] bool has_model_loaded(uint64_t hash64) const noexcept
    {
        return inv_.call<bool>(vise::natives::STREAMING::HAS_MODEL_LOADED, hash64);
    }

    [[nodiscard]] bool has_model_loaded(std::string_view model_name) const noexcept
    {
        return has_model_loaded(model_hash64(model_name));
    }

    bool release_model(uint64_t hash64) const noexcept
    {
        return inv_.invoke_void(vise::natives::STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED, hash64);
    }

    bool release_model(std::string_view model_name) const noexcept
    {
        return release_model(model_hash64(model_name));
    }

private:
    NativeInvoker inv_{};
};

} /* namespace vise::game */

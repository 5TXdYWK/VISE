/*
 * Offline unit tests for VISE's header-only C++20 High-Level Modding SDK
 * (sdk/include/vise_game.hpp).
 *
 * Pure portable C++20: zero <Windows.h> dependency, zero runtime DLLs.
 * Verifies:
 *  - Compile-time (constexpr) joaat32 & model_hash64 test vectors and case folding
 *  - AlignedVec3 16-byte alignment & round-trip conversions
 *  - NativeInvoker argument/return marshaling, pointer out-params, overflow & failure paths
 *  - Every Player / Entity / Vehicle / World / Camera / Weapon wrapper's exact
 *    1.0.2.1 native hash, pushed cell count, argument slots, and return decoding
 */

#include <vise_game.hpp>

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string_view>
#include <vector>

namespace {

using namespace vise::game;

// --- Compile-time (constexpr) hash & alignment verification ---

static_assert(joaat32("") == 0x00000000u);
static_assert(joaat32("a") == 0xCA2E9442u);
static_assert(joaat32("A") == joaat32("a"));
static_assert(joaat32("player") == 0x6F0783F5u);
static_assert(joaat32("PLAYER") == joaat32("player"));
static_assert(joaat32("adder") == 0xB779A091u);
static_assert(joaat32("extrasunny") == 0x97AA0A79u);
static_assert(joaat32("EXTRASUNNY") == joaat32("extrasunny"));
static_assert(joaat32("sunny") == 0x614A1F91u);
static_assert(joaat32("clear") == 0x36A83D84u);
static_assert(joaat32("rain") == 0x54A69840u);
static_assert(joaat32("thunder") == 0xB677829Fu);
static_assert(joaat32("hurricane") == 0x320D0951u);

static_assert(model_hash64("") == 0x0000000000000000ULL);
static_assert(model_hash64("a") == 0x85555565F6597889ULL);
static_assert(model_hash64("A") == model_hash64("a"));
static_assert(model_hash64("banshee") == 0x4892BE1F9E76DE37ULL);
static_assert(model_hash64("BANSHEE") == model_hash64("banshee"));
static_assert(model_hash64("tempesta") == 0xC5DFEB180225A12AULL);
static_assert(model_hash64("TeMpEsTa") == model_hash64("tempesta"));
static_assert(model_hash64("reclaimerclassic") == 0x272CFEA2B47C0A26ULL);
static_assert(model_hash64("RECLAIMERCLASSIC") == model_hash64("reclaimerclassic"));
static_assert(model_hash64("trailergooseneck") == 0x524EE43F28963650ULL);
static_assert(model_hash64("0123456789abcdefX") == 0x849F9ADA4D23D493ULL);
static_assert(model_hash64("The quick brown fox jumps over the lazy dog") == 0xBCE4E9FEE2AD86B3ULL);
static_assert(model_hash64("THE QUICK BROWN FOX JUMPS OVER THE LAZY DOG") ==
              model_hash64("The quick brown fox jumps over the lazy dog"));
static_assert(model_hash64("a_c_alligator_01") == 0xE16499EB1B7A6734ULL);
static_assert(model_hash64("veh\\tempesta") == model_hash64("VEH/TEMPESTA"));

static_assert(alignof(AlignedVec3) == 16u);
static_assert(sizeof(AlignedVec3) == 16u);
static_assert(AlignedVec3::from_vec3({1.5f, -2.5f, 3.25f}).to_vec3().y == -2.5f);

#define CHECK(...)                                                                \
    do {                                                                          \
        if (!(__VA_ARGS__)) {                                                     \
            std::fprintf(stderr, "%s:%d: FAILED: %s\n", __func__, __LINE__, #__VA_ARGS__); \
            return false;                                                         \
        }                                                                         \
    } while (false)

bool approx(float a, float b, float eps = 1e-4f) noexcept
{
    return std::fabs(a - b) <= eps;
}

uint64_t pack_f32(float v) noexcept
{
    return static_cast<uint64_t>(std::bit_cast<uint32_t>(v));
}

void write_return_vec3(vise_native_ctx_v1* ctx, vise::Vec3 v) noexcept
{
    const uint32_t bx = std::bit_cast<uint32_t>(v.x);
    const uint32_t by = std::bit_cast<uint32_t>(v.y);
    const uint32_t bz = std::bit_cast<uint32_t>(v.z);
    ctx->returns[0] = static_cast<uint64_t>(bx) | (static_cast<uint64_t>(by) << 32u);
    ctx->returns[1] = static_cast<uint64_t>(bz);
    ctx->return_count = 2u;
}

void write_return_handle(vise_native_ctx_v1* ctx, vise::NativeHandle h) noexcept
{
    ctx->returns[0] = h.lo;
    ctx->returns[1] = h.hi;
    ctx->return_count = 2u;
}

void write_return_u64(vise_native_ctx_v1* ctx, uint64_t v) noexcept
{
    ctx->returns[0] = v;
    ctx->return_count = 1u;
}

void write_return_f32(vise_native_ctx_v1* ctx, float v) noexcept
{
    write_return_u64(ctx, pack_f32(v));
}

struct RecordedCall {
    uint64_t hash = 0u;
    uint32_t arg_count = 0u;
    std::array<uint64_t, VISE_NATIVE_MAX_ARGS> args{};
};

struct MockHostState {
    bool natives_available = true;
    vise_status_t next_status = VISE_OK;
    bool return_invalid_get_player_ped = false;
    bool waypoint_active = true;
    bool ground_probe_ok = true;
    int32_t shape_handle = 77;
    int32_t shape_status = 2;
    int32_t shape_did_hit = 1;
    bool weapon_out_ok = true;

    vise::NativeHandle ped_handle{0x1111222233334444ULL, 0x5555666677778888ULL};
    vise::NativeHandle fallback_ped_handle{0xAAAABBBBCCCCDDDDULL, 0x123456789ABCDEF0ULL};
    vise::NativeHandle veh_handle{0x0F0E0D0C0B0A0908ULL, 0x0706050403020100ULL};
    vise::NativeHandle seat_ped_handle{0x2222333344445555ULL, 0x6666777788889999ULL};

    std::vector<RecordedCall> calls;

    void clear() { calls.clear(); }

    static vise_status_t VISE_CALL query_capability(void* ctx, vise_str_view_t name,
                                                    int32_t* out_present)
    {
        auto* self = static_cast<MockHostState*>(ctx);
        if (!out_present)
            return VISE_ERR_INVALID_ARG;
        const std::string_view sv(name.data, name.len);
        if (sv == "natives") {
            *out_present = self->natives_available ? 1 : 0;
        } else {
            *out_present = 0;
        }
        return VISE_OK;
    }

    static vise_status_t VISE_CALL invoke_native(void* ctx, uint64_t native_hash,
                                                 vise_native_ctx_v1* call_ctx)
    {
        auto* self = static_cast<MockHostState*>(ctx);
        if (!call_ctx || call_ctx->size < sizeof(vise_native_ctx_v1))
            return VISE_ERR_INVALID_ARG;

        RecordedCall rec{};
        rec.hash = native_hash;
        rec.arg_count = call_ctx->arg_count;
        for (uint32_t i = 0u; i < call_ctx->arg_count && i < VISE_NATIVE_MAX_ARGS; ++i)
            rec.args[i] = call_ctx->args[i];
        self->calls.push_back(rec);

        if (self->next_status != VISE_OK)
            return self->next_status;

        using namespace vise::natives;
        switch (native_hash) {
        case PLAYER::PLAYER_ID:
            write_return_u64(call_ctx, 3u);
            break;
        case PLAYER::GET_PLAYER_PED:
            if (self->return_invalid_get_player_ped) {
                write_return_handle(call_ctx, {});
            } else {
                write_return_handle(call_ctx, self->ped_handle);
            }
            break;
        case PLAYER::PLAYER_PED_ID:
            write_return_handle(call_ctx, self->fallback_ped_handle);
            break;
        case PLAYER::GET_PLAYER_WANTED_LEVEL:
            write_return_u64(call_ctx, 4u);
            break;
        case PLAYER::GET_MAX_WANTED_LEVEL:
            write_return_u64(call_ctx, 5u);
            break;
        case PED::GET_PED_MAX_HEALTH:
            write_return_u64(call_ctx, 250u);
            break;
        case PED::GET_VEHICLE_PED_IS_USING:
            write_return_handle(call_ctx, self->veh_handle);
            break;
        case PED::IS_PED_SHOOTING:
            write_return_u64(call_ctx, 1u);
            break;
        case ENTITY::DOES_ENTITY_EXIST:
            write_return_u64(call_ctx, 1u);
            break;
        case ENTITY::GET_ENTITY_COORDS:
            write_return_vec3(call_ctx, {-2275.5f, -5708.25f, 4.5f});
            break;
        case ENTITY::GET_ENTITY_HEADING:
            write_return_f32(call_ctx, kPi * 0.5f); // 90 deg in radians
            break;
        case ENTITY::GET_ENTITY_ROTATION:
            write_return_vec3(call_ctx, {0.1f, 0.2f, 0.3f});
            break;
        case ENTITY::GET_ENTITY_FORWARD_VECTOR:
            write_return_vec3(call_ctx, {0.0f, 1.0f, 0.0f});
            break;
        case ENTITY::GET_ENTITY_SPEED:
            write_return_f32(call_ctx, 32.5f);
            break;
        case ENTITY::GET_ENTITY_SPEED_VECTOR:
            write_return_vec3(call_ctx, {10.0f, 20.0f, -1.5f});
            break;
        case ENTITY::GET_ENTITY_MODEL:
            write_return_u64(call_ctx, model_hash64("tempesta"));
            break;
        case ENTITY::GET_ENTITY_HEALTH:
            write_return_u64(call_ctx, 185u);
            break;
        case VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY:
            write_return_u64(call_ctx, 1u);
            break;
        case VEHICLE::IS_VEHICLE_ON_ALL_WHEELS:
            write_return_u64(call_ctx, 1u);
            break;
        case VEHICLE::GET_LAST_PED_IN_VEHICLE_SEAT:
            write_return_handle(call_ctx, self->seat_ped_handle);
            break;
        case WEAPON::IS_WEAPON_VALID:
            write_return_u64(call_ctx, 1u);
            break;
        case WEAPON::HAS_PED_GOT_WEAPON:
            write_return_u64(call_ctx, 1u);
            break;
        case WEAPON::GET_CURRENT_PED_WEAPON:
            if (call_ctx->arg_count >= 3u && call_ctx->args[2] != 0u) {
                auto* out = reinterpret_cast<uint32_t*>(static_cast<std::uintptr_t>(call_ctx->args[2]));
                *out = 0x63701876u;
            }
            write_return_u64(call_ctx, self->weapon_out_ok ? 1u : 0u);
            break;
        case WEAPON::_REFILL_AMMO_IN_CURRENT_PED_WEAPON:
            write_return_u64(call_ctx, 1u);
            break;
        case CAMERA::GET_GAMEPLAY_CAM_COORD:
            write_return_vec3(call_ctx, {100.0f, 200.0f, 30.0f});
            break;
        case CAMERA::GET_GAMEPLAY_CAM_ROT:
            write_return_vec3(call_ctx, {0.0f, 0.0f, kPi * 0.5f}); // yaw = +90 deg -> forward = (-1, 0, 0)
            break;
        case CAMERA::GET_GAMEPLAY_CAM_FOV:
            write_return_f32(call_ctx, 55.0f);
            break;
        case CLOCK::GET_CLOCK_HOURS:
            write_return_u64(call_ctx, 18u);
            break;
        case CLOCK::GET_CLOCK_MINUTES:
            write_return_u64(call_ctx, 30u);
            break;
        case CLOCK::GET_CLOCK_SECONDS:
            write_return_u64(call_ctx, 45u);
            break;
        case CLOCK::_IS_CLOCK_PAUSED:
            write_return_u64(call_ctx, 1u);
            break;
        case MISC::GET_CURR_WEATHER_STATE:
            if (call_ctx->arg_count == 3u) {
                *reinterpret_cast<uint32_t*>(static_cast<std::uintptr_t>(call_ctx->args[0])) =
                    joaat32("extrasunny");
                *reinterpret_cast<uint32_t*>(static_cast<std::uintptr_t>(call_ctx->args[1])) =
                    joaat32("clouds");
                *reinterpret_cast<float*>(static_cast<std::uintptr_t>(call_ctx->args[2])) = 0.25f;
            }
            call_ctx->return_count = 0u;
            break;
        case MAP::IS_WAYPOINT_ACTIVE:
            write_return_u64(call_ctx, self->waypoint_active ? 1u : 0u);
            break;
        case MAP::_GET_WAYPOINT_COORDS:
            write_return_vec3(call_ctx, {-3066.5f, -3686.25f, 2.25f});
            break;
        case MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD:
            if (call_ctx->arg_count == 4u) {
                const auto normal_addr = static_cast<std::uintptr_t>(call_ctx->args[3]);
                if ((normal_addr % 16u) != 0u)
                    return VISE_ERR_INVALID_ARG;
                *reinterpret_cast<float*>(static_cast<std::uintptr_t>(call_ctx->args[2])) = 12.75f;
                auto* out_n = reinterpret_cast<AlignedVec3*>(normal_addr);
                *out_n = {0.0f, 0.0f, 1.0f, 0.0f};
            }
            write_return_u64(call_ctx, self->ground_probe_ok ? 1u : 0u);
            break;
        case SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE:
            write_return_u64(call_ctx, static_cast<uint64_t>(static_cast<uint32_t>(self->shape_handle)));
            break;
        case SHAPETEST::GET_SHAPE_TEST_RESULT:
            if (call_ctx->arg_count == 6u) {
                const auto coords_addr = static_cast<std::uintptr_t>(call_ctx->args[2]);
                const auto normal_addr = static_cast<std::uintptr_t>(call_ctx->args[3]);
                if ((coords_addr % 16u) != 0u || (normal_addr % 16u) != 0u)
                    return VISE_ERR_INVALID_ARG;
                *reinterpret_cast<int32_t*>(static_cast<std::uintptr_t>(call_ctx->args[1])) =
                    self->shape_did_hit;
                *reinterpret_cast<AlignedVec3*>(coords_addr) = {11.0f, 22.0f, 33.0f, 0.0f};
                *reinterpret_cast<AlignedVec3*>(normal_addr) = {0.0f, 1.0f, 0.0f, 0.0f};
                *reinterpret_cast<vise::NativeHandle*>(static_cast<std::uintptr_t>(call_ctx->args[4])) =
                    self->veh_handle;
            }
            write_return_u64(call_ctx, static_cast<uint64_t>(static_cast<uint32_t>(self->shape_status)));
            break;
        case STREAMING::IS_MODEL_VALID:
        case STREAMING::IS_MODEL_A_VEHICLE:
        case STREAMING::HAS_MODEL_LOADED:
            write_return_u64(call_ctx, 1u);
            break;
        default:
            // Generic test hash used by test_native_invoker
            if (native_hash == 0xCAFEBABE12345678ULL) {
                write_return_u64(call_ctx, 0xFEDCBA9876543210ULL);
            } else if (native_hash == 0xCAFEBABE00000001ULL) {
                write_return_u64(call_ctx, static_cast<uint64_t>(static_cast<uint32_t>(-42)));
            } else {
                call_ctx->return_count = 0u;
            }
            break;
        }
        return VISE_OK;
    }

    vise_host_api_v1 api() noexcept
    {
        vise_host_api_v1 table{};
        table.size = sizeof(vise_host_api_v1);
        table.abi_major = VISE_ABI_MAJOR;
        table.abi_minor = VISE_ABI_MINOR;
        table.ctx = this;
        table.query_capability = &MockHostState::query_capability;
        table.invoke_native = &MockHostState::invoke_native;
        return table;
    }
};

bool test_runtime_hashes_and_alignment()
{
    // Verify runtime evaluation matches compile-time values for all tail lengths (0..15)
    for (std::size_t len = 0u; len <= 33u; ++len) {
        std::array<char, 34> lo{};
        std::array<char, 34> hi{};
        for (std::size_t i = 0u; i < len; ++i) {
            lo[i] = static_cast<char>('a' + (i % 26u));
            hi[i] = static_cast<char>('A' + (i % 26u));
        }
        const std::string_view sv_lo(lo.data(), len);
        const std::string_view sv_hi(hi.data(), len);
        CHECK(joaat32(sv_lo) == joaat32(sv_hi));
        CHECK(model_hash64(sv_lo) == model_hash64(sv_hi));
    }

    // Stack-allocated AlignedVec3 must be 16-byte aligned for vmovaps
    AlignedVec3 a{};
    AlignedVec3 b = AlignedVec3::from_vec3({1.0f, 2.0f, 3.0f});
    CHECK((reinterpret_cast<std::uintptr_t>(&a) % 16u) == 0u);
    CHECK((reinterpret_cast<std::uintptr_t>(&b) % 16u) == 0u);
    CHECK(b.x == 1.0f && b.y == 2.0f && b.z == 3.0f && b.w == 0.0f);
    const auto v = b.to_vec3();
    CHECK(v.x == 1.0f && v.y == 2.0f && v.z == 3.0f);

    // Angle conversions & forward vector math
    CHECK(approx(deg_to_rad(180.0f), kPi));
    CHECK(approx(rad_to_deg(kPi * 0.5f), 90.0f));
    const auto fwd_north = rot_rad_to_forward({0.0f, 0.0f, 0.0f});
    CHECK(approx(fwd_north.x, 0.0f) && approx(fwd_north.y, 1.0f) && approx(fwd_north.z, 0.0f));
    const auto fwd_west = rot_rad_to_forward({0.0f, 0.0f, kPi * 0.5f});
    CHECK(approx(fwd_west.x, -1.0f) && approx(fwd_west.y, 0.0f) && approx(fwd_west.z, 0.0f));
    const auto fwd_up = rot_rad_to_forward({kPi * 0.5f, 0.0f, 0.0f});
    CHECK(approx(fwd_up.x, 0.0f) && approx(fwd_up.y, 0.0f) && approx(fwd_up.z, 1.0f));
    return true;
}

bool test_native_invoker()
{
    // Unbound / offline invoker must safely no-op without crashing
    NativeInvoker unbound{};
    CHECK(!unbound.ready());
    CHECK(!unbound.invoke_void(vise::natives::MISC::FORCE_LIGHTNING_FLASH));
    CHECK(!unbound.try_call<int32_t>(vise::natives::CLOCK::GET_CLOCK_HOURS).has_value());
    CHECK(unbound.call<int32_t>(vise::natives::CLOCK::GET_CLOCK_HOURS) == 0);

    MockHostState mock{};
    mock.natives_available = false;
    const auto api = mock.api();
    NativeInvoker inv(&api);
    CHECK(!inv.ready());
    CHECK(!inv.try_call<int32_t>(vise::natives::CLOCK::GET_CLOCK_HOURS).has_value());
    CHECK(mock.calls.empty());

    // Enable natives and verify full type marshaling
    mock.natives_available = true;
    CHECK(inv.ready());

    int32_t dummy = 99;
    const vise::NativeHandle h{0x11u, 0x22u};
    const vise::Vec3 v{1.5f, -2.5f, 3.5f};
    const auto r64 = inv.try_call<uint64_t>(
        0xCAFEBABE12345678ULL,
        h, v, true, -7, static_cast<uint32_t>(42u), 1.25f,
        static_cast<int64_t>(-123456789LL), static_cast<uint64_t>(0x9988776655443322ULL),
        &dummy);
    CHECK(r64.has_value() && *r64 == 0xFEDCBA9876543210ULL);
    CHECK(mock.calls.size() == 1u);
    const auto& c = mock.calls[0];
    CHECK(c.hash == 0xCAFEBABE12345678ULL);
    CHECK(c.arg_count == 11u); // handle(2) + vec3(2) + bool + i32 + u32 + f32 + i64 + u64 + ptr
    CHECK(c.args[0] == 0x11u);
    CHECK(c.args[1] == 0x22u);
    CHECK(c.args[4] == 1u);
    CHECK(static_cast<int32_t>(static_cast<uint32_t>(c.args[5])) == -7);
    CHECK(c.args[6] == 42u);
    CHECK(c.args[7] == pack_f32(1.25f));
    CHECK(static_cast<int64_t>(c.args[8]) == -123456789LL);
    CHECK(c.args[9] == 0x9988776655443322ULL);
    CHECK(c.args[10] == static_cast<uint64_t>(reinterpret_cast<std::uintptr_t>(&dummy)));

    // Signed i32 return decoding
    const auto ri32 = inv.try_call<int32_t>(0xCAFEBABE00000001ULL);
    CHECK(ri32.has_value() && *ri32 == -42);

    // Non-OK status returns nullopt
    mock.next_status = VISE_ERR_UNAVAILABLE;
    CHECK(!inv.try_call<int32_t>(0xCAFEBABE00000001ULL).has_value());
    CHECK(!inv.invoke_void(vise::natives::MISC::FORCE_LIGHTNING_FLASH));
    mock.next_status = VISE_OK;
    return true;
}

bool test_entity_wrapper()
{
    MockHostState mock{};
    const auto api = mock.api();
    const Entity ent(&api, mock.ped_handle);
    CHECK(ent.valid());
    CHECK(static_cast<bool>(ent));

    CHECK(ent.exists());
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::DOES_ENTITY_EXIST);
    CHECK(mock.calls.back().arg_count == 2u);

    const auto pos = ent.coords();
    CHECK(approx(pos.x, -2275.5f) && approx(pos.y, -5708.25f) && approx(pos.z, 4.5f));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::GET_ENTITY_COORDS);
    CHECK(mock.calls.back().arg_count == 3u);
    CHECK(mock.calls.back().args[2] == 1u); // alive = true default

    CHECK(ent.set_coords({1.0f, 2.0f, 3.0f}));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::SET_ENTITY_COORDS_NO_OFFSET);
    CHECK(mock.calls.back().arg_count == 8u);

    CHECK(ent.set_coords_and_heading({4.0f, 5.0f, 6.0f}, 1.5f));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::_SET_ENTITY_COORDS_AND_HEADING_NO_OFFSET);
    CHECK(mock.calls.back().arg_count == 8u);
    CHECK(mock.calls.back().args[4] == pack_f32(1.5f));

    // Heading in BOTH radians and degrees!
    const float h_rad = ent.heading_rad();
    CHECK(approx(h_rad, kPi * 0.5f));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::GET_ENTITY_HEADING);
    CHECK(mock.calls.back().arg_count == 2u);

    const float h_deg = ent.heading_deg();
    CHECK(approx(h_deg, 90.0f));

    CHECK(ent.set_heading_rad(1.25f));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::SET_ENTITY_HEADING);
    CHECK(mock.calls.back().arg_count == 3u);
    CHECK(mock.calls.back().args[2] == pack_f32(1.25f));

    CHECK(ent.set_heading_deg(180.0f));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::SET_ENTITY_HEADING);
    CHECK(mock.calls.back().arg_count == 3u);
    CHECK(approx(std::bit_cast<float>(static_cast<uint32_t>(mock.calls.back().args[2])), kPi));

    // Teleport keeping heading queries GET_ENTITY_HEADING then invokes _SET_ENTITY_COORDS_AND_HEADING_NO_OFFSET
    mock.clear();
    CHECK(ent.teleport({7.0f, 8.0f, 9.0f}));
    CHECK(mock.calls.size() == 2u);
    CHECK(mock.calls[0].hash == vise::natives::ENTITY::GET_ENTITY_HEADING);
    CHECK(mock.calls[1].hash == vise::natives::ENTITY::_SET_ENTITY_COORDS_AND_HEADING_NO_OFFSET);
    CHECK(mock.calls[1].arg_count == 8u);

    const auto rot = ent.rotation_rad();
    CHECK(approx(rot.x, 0.1f) && approx(rot.y, 0.2f) && approx(rot.z, 0.3f));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::GET_ENTITY_ROTATION);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(ent.set_rotation_rad({0.1f, 0.2f, 0.3f}));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::SET_ENTITY_ROTATION);
    CHECK(mock.calls.back().arg_count == 6u);

    const auto fwd = ent.forward();
    CHECK(approx(fwd.y, 1.0f));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::GET_ENTITY_FORWARD_VECTOR);
    CHECK(mock.calls.back().arg_count == 2u);

    CHECK(approx(ent.speed(), 32.5f));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::GET_ENTITY_SPEED);
    CHECK(mock.calls.back().arg_count == 2u);

    const auto sv = ent.speed_vector(true);
    CHECK(approx(sv.x, 10.0f) && approx(sv.y, 20.0f) && approx(sv.z, -1.5f));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::GET_ENTITY_SPEED_VECTOR);
    CHECK(mock.calls.back().arg_count == 3u);
    CHECK(mock.calls.back().args[2] == 1u);

    CHECK(ent.set_velocity({1.0f, 2.0f, 3.0f}));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::SET_ENTITY_VELOCITY);
    CHECK(mock.calls.back().arg_count == 4u);

    CHECK(ent.model_hash() == model_hash64("tempesta"));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::GET_ENTITY_MODEL);
    CHECK(mock.calls.back().arg_count == 2u);

    CHECK(ent.health() == 185);
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::GET_ENTITY_HEALTH);
    CHECK(mock.calls.back().arg_count == 2u);

    CHECK(ent.set_health(200));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::SET_ENTITY_HEALTH);
    CHECK(mock.calls.back().arg_count == 7u);

    CHECK(ent.set_invincible(true));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::SET_ENTITY_INVINCIBLE);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(ent.set_visible(false));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::SET_ENTITY_VISIBLE);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(ent.set_alpha(128));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::SET_ENTITY_ALPHA);
    CHECK(mock.calls.back().arg_count == 4u);

    CHECK(ent.reset_alpha());
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::RESET_ENTITY_ALPHA);
    CHECK(mock.calls.back().arg_count == 2u);

    CHECK(ent.set_has_gravity(false));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::SET_ENTITY_HAS_GRAVITY);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(ent.set_frozen(true));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::FREEZE_ENTITY_POSITION);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(ent.set_collision_disabled(false, true));
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::SET_ENTITY_COMPLETELY_DISABLE_COLLISION);
    CHECK(mock.calls.back().arg_count == 4u);

    CHECK(ent.delete_deferred());
    CHECK(mock.calls.back().hash == vise::natives::ENTITY::_DELETE_ENTITY_DEFERRED);
    CHECK(mock.calls.back().arg_count == 2u);
    return true;
}

bool test_player_wrapper()
{
    MockHostState mock{};
    const auto api = mock.api();
    const auto player = Player::local(&api);

    CHECK(player.index() == 0);
    CHECK(player.id() == 3);
    CHECK(mock.calls.back().hash == vise::natives::PLAYER::PLAYER_ID);
    CHECK(mock.calls.back().arg_count == 0u);

    // GET_PLAYER_PED(0) returns primary ped handle
    mock.clear();
    const auto p = player.ped();
    CHECK(handles_equal(p.handle(), mock.ped_handle));
    CHECK(mock.calls.size() == 1u);
    CHECK(mock.calls[0].hash == vise::natives::PLAYER::GET_PLAYER_PED);
    CHECK(mock.calls[0].arg_count == 1u);
    CHECK(mock.calls[0].args[0] == 0u);

    // Fallback to PLAYER_PED_ID when GET_PLAYER_PED(0) returns invalid
    mock.clear();
    mock.return_invalid_get_player_ped = true;
    const auto fallback = player.ped();
    CHECK(handles_equal(fallback.handle(), mock.fallback_ped_handle));
    CHECK(mock.calls.size() == 2u);
    CHECK(mock.calls[0].hash == vise::natives::PLAYER::GET_PLAYER_PED);
    CHECK(mock.calls[1].hash == vise::natives::PLAYER::PLAYER_PED_ID);
    CHECK(mock.calls[1].arg_count == 0u);
    mock.return_invalid_get_player_ped = false;

    // set_invincible calls BOTH ENTITY::SET_ENTITY_INVINCIBLE and PLAYER::SET_PLAYER_INVINCIBLE
    mock.clear();
    CHECK(player.set_invincible(true));
    CHECK(mock.calls.size() == 3u);
    CHECK(mock.calls[0].hash == vise::natives::PLAYER::GET_PLAYER_PED);
    CHECK(mock.calls[1].hash == vise::natives::ENTITY::SET_ENTITY_INVINCIBLE);
    CHECK(mock.calls[1].arg_count == 3u);
    CHECK(mock.calls[1].args[2] == 1u);
    CHECK(mock.calls[2].hash == vise::natives::PLAYER::SET_PLAYER_INVINCIBLE);
    CHECK(mock.calls[2].arg_count == 2u);
    CHECK(mock.calls[2].args[0] == 0u);
    CHECK(mock.calls[2].args[1] == 1u);

    // Police ignore, wanted level, heal, vehicle lookup & warp
    CHECK(player.set_police_ignore(true));
    CHECK(mock.calls.back().hash == vise::natives::PLAYER::SET_POLICE_IGNORE_PLAYER);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(player.wanted_level() == 4);
    CHECK(mock.calls.back().hash == vise::natives::PLAYER::GET_PLAYER_WANTED_LEVEL);
    CHECK(mock.calls.back().arg_count == 2u);

    CHECK(player.set_wanted_level(2));
    CHECK(mock.calls.back().hash == vise::natives::PLAYER::_SET_WANTED_LEVEL_FOR_PED);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(player.clear_wanted_level());
    CHECK(mock.calls.back().hash == vise::natives::PLAYER::CLEAR_PLAYER_WANTED_LEVEL);
    CHECK(mock.calls.back().arg_count == 2u);

    CHECK(player.set_max_wanted_level(0));
    CHECK(mock.calls.back().hash == vise::natives::PLAYER::SET_MAX_WANTED_LEVEL);
    CHECK(mock.calls.back().arg_count == 1u);

    CHECK(player.max_wanted_level() == 5);
    CHECK(mock.calls.back().hash == vise::natives::PLAYER::GET_MAX_WANTED_LEVEL);
    CHECK(mock.calls.back().arg_count == 0u);

    mock.clear();
    CHECK(player.heal());
    CHECK(mock.calls.size() == 3u);
    CHECK(mock.calls[1].hash == vise::natives::PED::GET_PED_MAX_HEALTH);
    CHECK(mock.calls[1].arg_count == 2u);
    CHECK(mock.calls[2].hash == vise::natives::ENTITY::SET_ENTITY_HEALTH);
    CHECK(mock.calls[2].arg_count == 7u);
    CHECK(mock.calls[2].args[2] == 250u);

    CHECK(player.set_can_ragdoll(false));
    CHECK(mock.calls.back().hash == vise::natives::PED::SET_PED_CAN_RAGDOLL);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(player.set_move_rate(1.5f));
    CHECK(mock.calls.back().hash == vise::natives::PED::SET_PED_MOVE_RATE_OVERRIDE);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(player.restore_stamina(1.0f));
    CHECK(mock.calls.back().hash == vise::natives::PED::_RESTORE_PED_STAMINA);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(player.is_shooting());
    CHECK(mock.calls.back().hash == vise::natives::PED::IS_PED_SHOOTING);
    CHECK(mock.calls.back().arg_count == 2u);

    const auto veh = player.current_vehicle(false);
    CHECK(handles_equal(veh.handle(), mock.veh_handle));
    CHECK(mock.calls.back().hash == vise::natives::PED::GET_VEHICLE_PED_IS_USING);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(player.warp_into_vehicle(veh, -1));
    CHECK(mock.calls.back().hash == vise::natives::TASK::TASK_WARP_PED_INTO_VEHICLE);
    CHECK(mock.calls.back().arg_count == 5u);
    CHECK(static_cast<int32_t>(static_cast<uint32_t>(mock.calls.back().args[4])) == -1);
    return true;
}

bool test_vehicle_wrapper()
{
    MockHostState mock{};
    const auto api = mock.api();
    const Vehicle veh(&api, mock.veh_handle);

    CHECK(veh.repair());
    CHECK(mock.calls.back().hash == vise::natives::VEHICLE::SET_VEHICLE_FIXED);
    CHECK(mock.calls.back().arg_count == 2u);

    CHECK(veh.wash());
    CHECK(mock.calls.back().hash == vise::natives::VEHICLE::SET_VEHICLE_DIRT_LEVEL);
    CHECK(mock.calls.back().arg_count == 3u);
    CHECK(mock.calls.back().args[2] == pack_f32(0.0f));

    CHECK(veh.set_tyres_can_burst(false));
    CHECK(mock.calls.back().hash == vise::natives::VEHICLE::SET_VEHICLE_TYRES_CAN_BURST);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(veh.set_on_ground_properly());
    CHECK(mock.calls.back().hash == vise::natives::VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY);
    CHECK(mock.calls.back().arg_count == 5u);

    CHECK(veh.is_on_all_wheels());
    CHECK(mock.calls.back().hash == vise::natives::VEHICLE::IS_VEHICLE_ON_ALL_WHEELS);
    CHECK(mock.calls.back().arg_count == 2u);

    CHECK(veh.set_forward_speed(45.0f));
    CHECK(mock.calls.back().hash == vise::natives::VEHICLE::SET_VEHICLE_FORWARD_SPEED);
    CHECK(mock.calls.back().arg_count == 4u);

    CHECK(veh.set_engine_on(true, true, false));
    CHECK(mock.calls.back().hash == vise::natives::VEHICLE::SET_VEHICLE_ENGINE_ON);
    CHECK(mock.calls.back().arg_count == 5u);

    CHECK(veh.set_engine_health(1000.0f));
    CHECK(mock.calls.back().hash == vise::natives::VEHICLE::SET_VEHICLE_ENGINE_HEALTH);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(veh.set_doors_locked(2));
    CHECK(mock.calls.back().hash == vise::natives::VEHICLE::SET_VEHICLE_DOORS_LOCKED);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(veh.set_gravity(true));
    CHECK(mock.calls.back().hash == vise::natives::VEHICLE::SET_VEHICLE_GRAVITY);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(veh.modify_top_speed(1.5f));
    CHECK(mock.calls.back().hash == vise::natives::VEHICLE::MODIFY_VEHICLE_TOP_SPEED);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(veh.set_nitrous_level(1.0f));
    CHECK(mock.calls.back().hash == vise::natives::VEHICLE::_SET_NITROUS_LEVEL);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(veh.warp_ped_into(mock.ped_handle, -1));
    CHECK(mock.calls.back().hash == vise::natives::TASK::TASK_WARP_PED_INTO_VEHICLE);
    CHECK(mock.calls.back().arg_count == 5u);

    const auto driver = veh.ped_in_seat(-1);
    CHECK(handles_equal(driver, mock.seat_ped_handle));
    CHECK(mock.calls.back().hash == vise::natives::VEHICLE::GET_LAST_PED_IN_VEHICLE_SEAT);
    CHECK(mock.calls.back().arg_count == 3u);
    return true;
}

bool test_camera_wrapper()
{
    MockHostState mock{};
    const auto api = mock.api();
    const Camera cam(&api);

    const auto cpos = cam.coords();
    CHECK(approx(cpos.x, 100.0f) && approx(cpos.y, 200.0f) && approx(cpos.z, 30.0f));
    CHECK(mock.calls.back().hash == vise::natives::CAMERA::GET_GAMEPLAY_CAM_COORD);
    CHECK(mock.calls.back().arg_count == 0u);

    const auto rot_rad = cam.cam_rot_rad();
    CHECK(approx(rot_rad.z, kPi * 0.5f));
    CHECK(mock.calls.back().hash == vise::natives::CAMERA::GET_GAMEPLAY_CAM_ROT);
    CHECK(mock.calls.back().arg_count == 1u);
    CHECK(mock.calls.back().args[0] == 2u);

    const auto rot_deg = cam.cam_rot_deg();
    CHECK(approx(rot_deg.z, 90.0f));

    const auto fwd = cam.cam_forward();
    CHECK(approx(fwd.x, -1.0f) && approx(fwd.y, 0.0f) && approx(fwd.z, 0.0f));

    CHECK(approx(cam.fov(), 55.0f));
    CHECK(mock.calls.back().hash == vise::natives::CAMERA::GET_GAMEPLAY_CAM_FOV);
    CHECK(mock.calls.back().arg_count == 0u);

    CHECK(cam.set_shake_amplitude(0.5f));
    CHECK(mock.calls.back().hash == vise::natives::CAMERA::SET_GAMEPLAY_CAM_SHAKE_AMPLITUDE);
    CHECK(mock.calls.back().arg_count == 1u);
    return true;
}

bool test_weapon_wrapper()
{
    MockHostState mock{};
    const auto api = mock.api();
    const Weapon wpn(&api);

    CHECK(wpn.is_valid(0x63701876u));
    CHECK(mock.calls.back().hash == vise::natives::WEAPON::IS_WEAPON_VALID);
    CHECK(mock.calls.back().arg_count == 1u);
    CHECK(mock.calls.back().args[0] == 0x63701876u);

    CHECK(wpn.ped_has(mock.ped_handle, 0x63701876u));
    CHECK(mock.calls.back().hash == vise::natives::WEAPON::HAS_PED_GOT_WEAPON);
    CHECK(mock.calls.back().arg_count == 5u);
    CHECK(mock.calls.back().args[2] == 0x63701876u);

    const auto cur = wpn.current_weapon(mock.ped_handle);
    CHECK(cur.has_value() && *cur == 0x63701876u);
    CHECK(mock.calls.back().hash == vise::natives::WEAPON::GET_CURRENT_PED_WEAPON);
    CHECK(mock.calls.back().arg_count == 5u);

    CHECK(wpn.equip(mock.ped_handle, 0x63701876u));
    CHECK(mock.calls.back().hash == vise::natives::WEAPON::SET_CURRENT_PED_WEAPON);
    CHECK(mock.calls.back().arg_count == 8u);
    CHECK(mock.calls.back().args[2] == 0x63701876u);
    CHECK(mock.calls.back().args[3] == 1u);
    CHECK(mock.calls.back().args[7] == 4u);

    CHECK(wpn.refill_current_ammo(mock.ped_handle));
    CHECK(mock.calls.back().hash == vise::natives::WEAPON::_REFILL_AMMO_IN_CURRENT_PED_WEAPON);
    CHECK(mock.calls.back().arg_count == 2u);

    CHECK(wpn.set_infinite_ammo_clip(mock.ped_handle, true));
    CHECK(mock.calls.back().hash == vise::natives::WEAPON::_SET_PED_INFINITE_AMMO_CLIP);
    CHECK(mock.calls.back().arg_count == 3u);
    CHECK(mock.calls.back().args[2] == 1u);
    return true;
}

bool test_world_wrapper()
{
    MockHostState mock{};
    const auto api = mock.api();
    const World world(&api);

    // Clock
    const auto t = world.clock_time();
    CHECK(t.hours == 18 && t.minutes == 30 && t.seconds == 45);
    CHECK(mock.calls.size() == 3u);
    CHECK(mock.calls[0].hash == vise::natives::CLOCK::GET_CLOCK_HOURS && mock.calls[0].arg_count == 0u);
    CHECK(mock.calls[1].hash == vise::natives::CLOCK::GET_CLOCK_MINUTES && mock.calls[1].arg_count == 0u);
    CHECK(mock.calls[2].hash == vise::natives::CLOCK::GET_CLOCK_SECONDS && mock.calls[2].arg_count == 0u);

    CHECK(world.set_clock_time(20, 15, 0, true));
    CHECK(mock.calls.back().hash == vise::natives::CLOCK::SET_CLOCK_TIME);
    CHECK(mock.calls.back().arg_count == 4u);
    CHECK(mock.calls.back().args[0] == 20u && mock.calls.back().args[1] == 15u &&
          mock.calls.back().args[2] == 0u && mock.calls.back().args[3] == 1u);

    CHECK(world.pause_clock(true));
    CHECK(mock.calls.back().hash == vise::natives::CLOCK::PAUSE_CLOCK);
    CHECK(mock.calls.back().arg_count == 1u);
    CHECK(mock.calls.back().args[0] == 1u);

    CHECK(world.is_clock_paused());
    CHECK(mock.calls.back().hash == vise::natives::CLOCK::_IS_CLOCK_PAUSED);
    CHECK(mock.calls.back().arg_count == 0u);

    // Weather
    const auto ws = world.weather_state();
    CHECK(ws.has_value());
    CHECK(ws->prev_hash == joaat32("extrasunny"));
    CHECK(ws->next_hash == joaat32("clouds"));
    CHECK(approx(ws->blend, 0.25f));
    CHECK(mock.calls.back().hash == vise::natives::MISC::GET_CURR_WEATHER_STATE);
    CHECK(mock.calls.back().arg_count == 3u);

    CHECK(world.set_weather("extrasunny", true));
    CHECK(mock.calls.back().hash == vise::natives::MISC::SET_CURR_WEATHER_STATE);
    CHECK(mock.calls.back().arg_count == 4u);
    CHECK(mock.calls.back().args[0] == joaat32("extrasunny"));
    CHECK(mock.calls.back().args[1] == joaat32("extrasunny"));
    CHECK(mock.calls.back().args[3] == 1u);

    CHECK(world.force_lightning());
    CHECK(mock.calls.back().hash == vise::natives::MISC::FORCE_LIGHTNING_FLASH);
    CHECK(mock.calls.back().arg_count == 0u);

    CHECK(world.set_rain(0.75f));
    CHECK(mock.calls.back().hash == vise::natives::MISC::SET_RAIN);
    CHECK(mock.calls.back().arg_count == 1u);

    CHECK(world.set_wind_speed(12.0f));
    CHECK(mock.calls.back().hash == vise::natives::MISC::SET_WIND_SPEED);
    CHECK(mock.calls.back().arg_count == 1u);

    CHECK(world.set_time_scale(0.5f));
    CHECK(mock.calls.back().hash == vise::natives::MISC::SET_TIME_SCALE);
    CHECK(mock.calls.back().arg_count == 1u);

    CHECK(world.clear_area({10.0f, 20.0f, 30.0f}, 50.0f, 0u));
    CHECK(mock.calls.back().hash == vise::natives::MISC::CLEAR_AREA);
    CHECK(mock.calls.back().arg_count == 4u);

    // Waypoint
    const auto wp = world.waypoint_coords();
    CHECK(wp.has_value() && approx(wp->x, -3066.5f) && approx(wp->y, -3686.25f));
    CHECK(mock.calls.back().hash == vise::natives::MAP::_GET_WAYPOINT_COORDS);
    CHECK(mock.calls.back().arg_count == 0u);

    mock.waypoint_active = false;
    CHECK(!world.waypoint_coords().has_value());
    mock.waypoint_active = true;

    // Ground probe (verifies 16-byte aligned AlignedVec3 out-pointer!)
    const auto ground = world.ground_z_and_normal({-2275.5f, -5708.25f, 100.0f});
    CHECK(ground.has_value());
    CHECK(approx(ground->z, 12.75f));
    CHECK(approx(ground->normal.z, 1.0f));
    CHECK(mock.calls.back().hash == vise::natives::MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD);
    CHECK(mock.calls.back().arg_count == 4u);

    // Raycast (verifies 8-cell probe + 6-cell result + 16-byte aligned AlignedVec3 out-pointers!)
    mock.clear();
    const auto ray = world.raycast({0.0f, 0.0f, 10.0f}, {0.0f, 50.0f, 10.0f});
    CHECK(ray.has_value() && ray->hit);
    CHECK(approx(ray->coords.x, 11.0f) && approx(ray->coords.y, 22.0f) && approx(ray->coords.z, 33.0f));
    CHECK(approx(ray->normal.y, 1.0f));
    CHECK(handles_equal(ray->entity, mock.veh_handle));
    CHECK(mock.calls.size() == 2u);
    CHECK(mock.calls[0].hash ==
          vise::natives::SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE);
    CHECK(mock.calls[0].arg_count == 8u);
    CHECK(mock.calls[1].hash == vise::natives::SHAPETEST::GET_SHAPE_TEST_RESULT);
    CHECK(mock.calls[1].arg_count == 6u);

    // 64-bit model streaming helpers
    CHECK(world.is_model_valid("tempesta"));
    CHECK(mock.calls.back().hash == vise::natives::STREAMING::IS_MODEL_VALID);
    CHECK(mock.calls.back().arg_count == 1u);
    CHECK(mock.calls.back().args[0] == model_hash64("tempesta"));

    CHECK(world.is_model_vehicle("tempesta"));
    CHECK(mock.calls.back().hash == vise::natives::STREAMING::IS_MODEL_A_VEHICLE);
    CHECK(mock.calls.back().arg_count == 1u);

    CHECK(world.request_model("tempesta"));
    CHECK(mock.calls.back().hash == vise::natives::STREAMING::REQUEST_MODEL);
    CHECK(mock.calls.back().arg_count == 1u);

    CHECK(world.has_model_loaded("tempesta"));
    CHECK(mock.calls.back().hash == vise::natives::STREAMING::HAS_MODEL_LOADED);
    CHECK(mock.calls.back().arg_count == 1u);

    CHECK(world.release_model("tempesta"));
    CHECK(mock.calls.back().hash == vise::natives::STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED);
    CHECK(mock.calls.back().arg_count == 1u);
    return true;
}

} // namespace

int main()
{
    if (!test_runtime_hashes_and_alignment())
        return 1;
    if (!test_native_invoker())
        return 1;
    if (!test_entity_wrapper())
        return 1;
    if (!test_player_wrapper())
        return 1;
    if (!test_vehicle_wrapper())
        return 1;
    if (!test_camera_wrapper())
        return 1;
    if (!test_weapon_wrapper())
        return 1;
    if (!test_world_wrapper())
        return 1;

    std::printf("vise_sdk_game_helpers_tests: all checks passed\n");
    return 0;
}

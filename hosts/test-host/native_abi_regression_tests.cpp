/*
 * Core Native ABI & Fault-Tolerance Regression Tests.
 *
 * Portable C++20 suite (Windows + Linux, zero <Windows.h> dependency) covering:
 *  1. 128-byte (16-qword) 32-byte-aligned native return scratch safety (AVX2
 *     multi-cell struct returns up to 80B/128B without stack corruption),
 *     return_count clamping across the ABI 1.1 C boundary, and Windows SEH
 *     fault containment inside native trampolines.
 *  2. 16-byte NativeHandle + Vec3 round-trip marshaling through vise_native_ctx_v1
 *     (edge IEEE-754 float bits, multi-slot packing/unpacking, 32-arg capacity
 *     boundary, and multi-return 4-qword simultaneous decoding).
 *  3. vise_host_compatible(), vise::Host::check(), vise_handle_valid(), and
 *     vise_status_name() boundary cases.
 *  4. PE64 .pdata header & extract_gta6_native_hash_from_stub() edge cases
 *     (null/inverted bounds, cmp/js exact window limits, backward/forward OOB
 *     jumps, all 16 REX.W mov r64, imm64 encodings, decoy/zero immediates).
 *  5. NativeRegistry lookup/dispatch/unregister/rebind stress test loaded with
 *     all 6,829 entries from profiles/natives.1.0.2.1.json, including ABI 1.1
 *     Core::Plugin::resolve_native_name & invoke_native verification.
 */

#include <vise/fault_guard.hpp>
#include <vise/native_registry.hpp>
#include <vise/offline_core.hpp>
#include <vise.hpp>

#include "linux_pdata_scanner.hpp"
#include "native_map_fixture_config.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {

using vise::core::NativeCallContext;
using vise::core::NativeMapError;
using vise::core::NativeRegistry;
using vise::core::parse_native_map_json;
using vise::offline::Core;

#define CHECK(...)                                                                           \
    do {                                                                                     \
        if (!(__VA_ARGS__)) {                                                                \
            std::fprintf(stderr, "%s:%d: FAILED: %s\n", __func__, __LINE__, #__VA_ARGS__);   \
            return false;                                                                    \
        }                                                                                    \
    } while (false)

// -----------------------------------------------------------------------------
// 1. 128-byte (16-qword) native return scratch safety & fault containment
// -----------------------------------------------------------------------------

struct SyntheticGta6NativeCtx {
    uint64_t* args;
    uint64_t* result;
    int32_t arg_count;
    int32_t reserved;
};

static_assert(sizeof(SyntheticGta6NativeCtx) == 24u);
static_assert(offsetof(SyntheticGta6NativeCtx, arg_count) == 16u);

using SyntheticGta6HandlerFn = void (*)(SyntheticGta6NativeCtx*);

struct GuardedNativeThunkState {
    SyntheticGta6HandlerFn handler = nullptr;
    SyntheticGta6NativeCtx* call_ctx = nullptr;
};

void invoke_synthetic_native_thunk(void* user)
{
    const auto& state = *static_cast<const GuardedNativeThunkState*>(user);
    state.handler(state.call_ctx);
}

struct CanaryGuardedScratch {
    static constexpr std::size_t kScratchQwords = 16u;
    static constexpr uint64_t kPreCanary = 0xA5A5A5A55A5A5A5AULL;
    static constexpr uint64_t kPostCanary = 0xDEADC0DEBEEFCAFEULL;

    alignas(32) std::array<uint64_t, 4> pre_guard{kPreCanary, kPreCanary, kPreCanary, kPreCanary};
    alignas(32) std::array<uint64_t, NativeCallContext::max_native_args> args_buf{};
    alignas(32) std::array<uint64_t, kScratchQwords> res_buf{};
    alignas(32) std::array<uint64_t, 4> post_guard{
        kPostCanary, kPostCanary, kPostCanary, kPostCanary};

    bool canaries_intact() const noexcept
    {
        for (uint64_t v : pre_guard) {
            if (v != kPreCanary)
                return false;
        }
        for (uint64_t v : post_guard) {
            if (v != kPostCanary)
                return false;
        }
        return true;
    }
};

static_assert(CanaryGuardedScratch::kScratchQwords * sizeof(uint64_t) == 128u);
static_assert(CanaryGuardedScratch::kScratchQwords >= NativeCallContext::max_native_returns);
static_assert(alignof(CanaryGuardedScratch) >= 32u);

struct TrampolineState {
    SyntheticGta6HandlerFn handler = nullptr;
    bool alignment_ok = false;
    bool canaries_ok = false;
    std::array<uint64_t, CanaryGuardedScratch::kScratchQwords> observed_scratch{};
};

vise_status_t guarded_128b_scratch_trampoline(void* user, NativeCallContext& ctx) noexcept
{
    auto* state = static_cast<TrampolineState*>(user);
    if (!state || !state->handler)
        return VISE_ERR_INTERNAL;

    CanaryGuardedScratch scratch{};
    const auto args_addr = reinterpret_cast<std::uintptr_t>(scratch.args_buf.data());
    const auto res_addr = reinterpret_cast<std::uintptr_t>(scratch.res_buf.data());
    state->alignment_ok = ((args_addr % 32u) == 0u) && ((res_addr % 32u) == 0u);

    const uint32_t count =
        ctx.arg_count <= NativeCallContext::max_native_args
            ? ctx.arg_count
            : static_cast<uint32_t>(NativeCallContext::max_native_args);
    for (uint32_t i = 0u; i < count; ++i)
        scratch.args_buf[i] = ctx.args[i];

    SyntheticGta6NativeCtx native_ctx{
        scratch.args_buf.data(),
        scratch.res_buf.data(),
        static_cast<int32_t>(count),
        0,
    };
    GuardedNativeThunkState thunk_state{state->handler, &native_ctx};
    const auto report = vise::core::invoke_guarded(invoke_synthetic_native_thunk, &thunk_state);

    state->canaries_ok = scratch.canaries_intact();
    state->observed_scratch = scratch.res_buf;
    if (report.faulted)
        return VISE_ERR_INTERNAL;

    ctx.return_count = static_cast<uint32_t>(NativeCallContext::max_native_returns);
    for (uint32_t i = 0u; i < ctx.return_count; ++i)
        ctx.returns[i] = scratch.res_buf[i];
    return VISE_OK;
}

// Simulates GTA VI 1.0.2.1 struct-returning natives (e.g. OBJECT::_COMPUTE_OBJECT_PATH_POINT
// 0xFCE6DF4CC56FA9C8) writing 80 bytes (10 qwords) into result.
void wide_80b_struct_handler(SyntheticGta6NativeCtx* ctx)
{
    const uint64_t seed = ctx->arg_count > 0 ? ctx->args[0] : 0u;
    for (std::size_t i = 0u; i < 10u; ++i)
        ctx->result[i] = seed + 0x100000000ULL * static_cast<uint64_t>(i + 1u) + i;
}

// Writes all 128 bytes (16 qwords) to test the exact upper bound of the scratch buffer.
void full_128b_struct_handler(SyntheticGta6NativeCtx* ctx)
{
    const uint64_t seed = ctx->arg_count > 0 ? ctx->args[0] : 0u;
    for (std::size_t i = 0u; i < 16u; ++i)
        ctx->result[i] = seed ^ (0xF00D000000000000ULL | static_cast<uint64_t>(i));
}

#if defined(_WIN32) && defined(_MSC_VER)
__declspec(noinline) void faulting_native_handler(SyntheticGta6NativeCtx* ctx)
{
    ctx->result[0] = 0x1234ULL;
    volatile std::uintptr_t null_addr = 0u;
    const auto* bad = reinterpret_cast<const volatile uint64_t*>(null_addr);
    ctx->result[1] = *bad;
}
#endif

// Deliberately reports an oversized return_count to verify Core::Plugin::invoke_native clamps it.
vise_status_t oversized_return_count_handler(void*, NativeCallContext& ctx) noexcept
{
    for (std::size_t i = 0u; i < NativeCallContext::max_native_returns; ++i)
        ctx.returns[i] = 0xABCD0000ULL + static_cast<uint64_t>(i);
    ctx.return_count = 16u;
    return VISE_OK;
}

const vise_host_api_v1* g_captured_host = nullptr;

vise_status_t VISE_CALL capture_host_init(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    g_captured_host = host;
    return vise::fill_info(info, "abi-regression-test", "1.0", "vise-test");
}

struct TickRunner {
    bool (*fn)(const vise_host_api_v1*) = nullptr;
    const vise_host_api_v1* host = nullptr;
    bool ran = false;
    bool ok = false;
};

void VISE_CALL run_tick_cb(void* user, double)
{
    auto* runner = static_cast<TickRunner*>(user);
    runner->ran = true;
    runner->ok = runner->fn(runner->host);
}

bool run_inside_script_tick(NativeRegistry& registry, bool (*fn)(const vise_host_api_v1*))
{
    Core core;
    core.set_native_registry(&registry);
    Core::Plugin plugin(core);
    g_captured_host = nullptr;
    CHECK(plugin.start(capture_host_init) == VISE_OK);
    CHECK(g_captured_host != nullptr);

    TickRunner runner{fn, g_captured_host, false, false};
    vise_handle_t handle{};
    CHECK(vise::Host(g_captured_host).register_tick(run_tick_cb, &runner, &handle) == VISE_OK);
    CHECK(core.dispatch(0.016) == VISE_OK);
    CHECK(runner.ran);
    CHECK(runner.ok);

    plugin.stop();
    g_captured_host = nullptr;
    return true;
}

bool test_128byte_return_scratch_and_clamping()
{
    constexpr uint64_t kHash80B = 0xFCE6DF4CC56FA9C8ULL;
    constexpr uint64_t kHash128B = 0x123456789ABCDEF1ULL;
    constexpr uint64_t kHashOversized = 0x123456789ABCDEF2ULL;
    constexpr uint64_t kHashFault = 0x123456789ABCDEF3ULL;

    TrampolineState state_80b{wide_80b_struct_handler, false, false, {}};
    TrampolineState state_128b{full_128b_struct_handler, false, false, {}};
#if defined(_WIN32) && defined(_MSC_VER)
    TrampolineState state_fault{faulting_native_handler, false, false, {}};
#endif

    NativeRegistry registry;
    CHECK(registry.register_native(kHash80B, guarded_128b_scratch_trampoline, &state_80b,
                                   "OBJECT::_COMPUTE_OBJECT_PATH_POINT") == VISE_OK);
    CHECK(registry.register_native(kHash128B, guarded_128b_scratch_trampoline, &state_128b,
                                   "TEST::FULL_128B_RETURN") == VISE_OK);
    CHECK(registry.register_native(kHashOversized, oversized_return_count_handler, nullptr,
                                   "TEST::OVERSIZED_RETURN_COUNT") == VISE_OK);
#if defined(_WIN32) && defined(_MSC_VER)
    CHECK(registry.register_native(kHashFault, guarded_128b_scratch_trampoline, &state_fault,
                                   "TEST::FAULTING_NATIVE") == VISE_OK);
#else
    (void)kHashFault;
#endif

    struct CanaryWrappedNativeCtx {
        uint64_t pre = 0x1111222233334444ULL;
        vise_native_ctx_v1 ctx{sizeof(vise_native_ctx_v1), 0u, 0u, 0u, {}, {}};
        uint64_t post = 0x5555666677778888ULL;
    };

    auto body = [](const vise_host_api_v1* host) -> bool {
        const vise::Host api(host);

        // 80-byte (10-qword) write through 128-byte scratch must not corrupt stack or vise_native_ctx_v1.
        {
            CanaryWrappedNativeCtx wrapped{};
            wrapped.ctx.arg_count = 1u;
            wrapped.ctx.args[0] = 0x42ULL;
            CHECK(api.invoke_native(kHash80B, &wrapped.ctx) == VISE_OK);
            CHECK(wrapped.pre == 0x1111222233334444ULL);
            CHECK(wrapped.post == 0x5555666677778888ULL);
            CHECK(wrapped.ctx.return_count == VISE_NATIVE_MAX_RETURNS);
            for (uint32_t i = 0u; i < VISE_NATIVE_MAX_RETURNS; ++i) {
                const uint64_t expected =
                    0x42ULL + 0x100000000ULL * static_cast<uint64_t>(i + 1u) + i;
                CHECK(wrapped.ctx.returns[i] == expected);
            }
        }

        // Full 128-byte (16-qword) write through 128-byte scratch must keep canaries intact.
        {
            CanaryWrappedNativeCtx wrapped{};
            wrapped.ctx.arg_count = 1u;
            wrapped.ctx.args[0] = 0x7777ULL;
            CHECK(api.invoke_native(kHash128B, &wrapped.ctx) == VISE_OK);
            CHECK(wrapped.pre == 0x1111222233334444ULL);
            CHECK(wrapped.post == 0x5555666677778888ULL);
            CHECK(wrapped.ctx.return_count == VISE_NATIVE_MAX_RETURNS);
            for (uint32_t i = 0u; i < VISE_NATIVE_MAX_RETURNS; ++i) {
                CHECK(wrapped.ctx.returns[i] ==
                      (0x7777ULL ^ (0xF00D000000000000ULL | static_cast<uint64_t>(i))));
            }
        }

        // Core::Plugin::invoke_native must clamp oversized internal return_count to VISE_NATIVE_MAX_RETURNS.
        {
            CanaryWrappedNativeCtx wrapped{};
            CHECK(api.invoke_native(kHashOversized, &wrapped.ctx) == VISE_OK);
            CHECK(wrapped.pre == 0x1111222233334444ULL);
            CHECK(wrapped.post == 0x5555666677778888ULL);
            CHECK(wrapped.ctx.return_count == VISE_NATIVE_MAX_RETURNS);
            for (uint32_t i = 0u; i < VISE_NATIVE_MAX_RETURNS; ++i)
                CHECK(wrapped.ctx.returns[i] == 0xABCD0000ULL + static_cast<uint64_t>(i));
        }

#if defined(_WIN32) && defined(_MSC_VER)
        // Faulting handler is contained via SEH and returns VISE_ERR_INTERNAL; follow-up calls still succeed.
        {
            CanaryWrappedNativeCtx wrapped{};
            CHECK(api.invoke_native(kHashFault, &wrapped.ctx) == VISE_ERR_INTERNAL);
            CHECK(wrapped.pre == 0x1111222233334444ULL);
            CHECK(wrapped.post == 0x5555666677778888ULL);
            CHECK(wrapped.ctx.return_count == 0u);

            CanaryWrappedNativeCtx follow_up{};
            follow_up.ctx.arg_count = 1u;
            follow_up.ctx.args[0] = 0x99ULL;
            CHECK(api.invoke_native(kHash80B, &follow_up.ctx) == VISE_OK);
            CHECK(follow_up.ctx.returns[0] == 0x100000099ULL);
        }
#endif
        return true;
    };

    CHECK(run_inside_script_tick(registry, body));

    CHECK(state_80b.alignment_ok);
    CHECK(state_80b.canaries_ok);
    // Verify qwords 4..9 were actually written inside scratch and 10..15 remained zeroed.
    CHECK(state_80b.observed_scratch[9] == 0x42ULL + 0x100000000ULL * 10u + 9u ||
          state_80b.observed_scratch[9] == 0x99ULL + 0x100000000ULL * 10u + 9u);
    for (std::size_t i = 10u; i < CanaryGuardedScratch::kScratchQwords; ++i)
        CHECK(state_80b.observed_scratch[i] == 0u);

    CHECK(state_128b.alignment_ok);
    CHECK(state_128b.canaries_ok);
    CHECK(state_128b.observed_scratch[15] == (0x7777ULL ^ 0xF00D00000000000FULL));

#if defined(_WIN32) && defined(_MSC_VER)
    CHECK(state_fault.alignment_ok);
    CHECK(state_fault.canaries_ok);
#endif

    return true;
}

// -----------------------------------------------------------------------------
// 2. 16-byte NativeHandle + Vec3 round-trip marshaling through vise_native_ctx_v1
// -----------------------------------------------------------------------------

constexpr uint64_t kHashPackHandleAndVec3 = 0x2000000000000001ULL;
constexpr uint64_t kHashEchoMax32Args = 0x2000000000000002ULL;

vise_status_t handler_pack_handle_and_vec3(void*, NativeCallContext& ctx) noexcept
{
    // Args: [0..1] = NativeHandle, [2..3] = Vec3.
    // Returns: [0..1] = NativeHandle, [2..3] = Vec3 (4 qwords simultaneously).
    if (ctx.arg_count != 4u)
        return VISE_ERR_INVALID_ARG;
    for (std::size_t i = 0u; i < 4u; ++i) {
        if (!ctx.set_return_u64(ctx.arg_u64(i), i))
            return VISE_ERR_INTERNAL;
    }
    return VISE_OK;
}

vise_status_t handler_echo_max32_args(void*, NativeCallContext& ctx) noexcept
{
    if (ctx.arg_count != VISE_NATIVE_MAX_ARGS)
        return VISE_ERR_INVALID_ARG;
    // Return first handle [0..1] and last Vec3 [30..31].
    if (!ctx.set_return_u64(ctx.arg_u64(0u), 0u) || !ctx.set_return_u64(ctx.arg_u64(1u), 1u) ||
        !ctx.set_return_u64(ctx.arg_u64(30u), 2u) || !ctx.set_return_u64(ctx.arg_u64(31u), 3u)) {
        return VISE_ERR_INTERNAL;
    }
    return VISE_OK;
}

bool test_handle_and_vec3_marshaling()
{
    NativeRegistry registry;
    CHECK(registry.register_native(kHashPackHandleAndVec3, handler_pack_handle_and_vec3, nullptr,
                                   "TEST::PACK_HANDLE_AND_VEC3") == VISE_OK);
    CHECK(registry.register_native(kHashEchoMax32Args, handler_echo_max32_args, nullptr,
                                   "TEST::ECHO_MAX32_ARGS") == VISE_OK);

    auto body = [](const vise_host_api_v1* host) -> bool {
        const vise::Host api(host);

        const std::array<vise::NativeHandle, 5> handle_cases = {{
            {0u, 0u},
            {1u, 0u},
            {0u, 1u},
            {0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL},
            {0xDEADBEEFCAFEBABEULL, 0x0123456789ABCDEFULL},
        }};

        const std::array<vise::Vec3, 6> vec_cases = {{
            {0.0f, -0.0f, 0.0f},
            {-1234.5f, 5678.25f, -0.125f},
            {std::numeric_limits<float>::denorm_min(), -std::numeric_limits<float>::denorm_min(),
             std::numeric_limits<float>::min()},
            {std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest(), 1.0f},
            {std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
             std::bit_cast<float>(0x7FC01234u)}, // quiet NaN with payload
            {-2275.5f, -5708.25f, 4.5f},
        }};

        for (std::size_t hi = 0u; hi < handle_cases.size(); ++hi) {
            const auto& h = handle_cases[hi];
            CHECK(h.valid() == (h.lo != 0u || h.hi != 0u));

            for (const auto& v : vec_cases) {
                vise::NativeCall call{};
                CHECK(call.push_handle(h));
                CHECK(call.push_vec3(v));
                CHECK(call.ctx.arg_count == 4u);
                // Upper 32 bits of Vec3 hi slot must be zeroed.
                CHECK((call.ctx.args[3] >> 32u) == 0u);

                CHECK(api.invoke_native(kHashPackHandleAndVec3, call) == VISE_OK);
                CHECK(call.ctx.return_count == 4u);

                // Decode handle at index 0 and Vec3 at index 2 simultaneously.
                const auto got_h = call.return_handle(0u);
                CHECK(got_h.lo == h.lo && got_h.hi == h.hi);
                CHECK(got_h.valid() == h.valid());

                const auto got_v = call.return_vec3(2u);
                CHECK(std::bit_cast<uint32_t>(got_v.x) == std::bit_cast<uint32_t>(v.x));
                CHECK(std::bit_cast<uint32_t>(got_v.y) == std::bit_cast<uint32_t>(v.y));
                CHECK(std::bit_cast<uint32_t>(got_v.z) == std::bit_cast<uint32_t>(v.z));

                // Out-of-bounds multi-slot return indices must safely return zeroed values.
                const auto oob_h = call.return_handle(3u);
                CHECK(!oob_h.valid() && oob_h.lo == 0u && oob_h.hi == 0u);
                const auto oob_v = call.return_vec3(3u);
                CHECK(oob_v.x == 0.0f && oob_v.y == 0.0f && oob_v.z == 0.0f);
                const auto oob_h2 = call.return_handle(4u);
                CHECK(!oob_h2.valid());
            }
        }

        // Exact 32-slot capacity boundary: push 15 handles (30 slots) + 1 u64 (31 slots) ->
        // push_handle & push_vec3 must reject cleanly without mutating arg_count!
        {
            vise::NativeCall call{};
            for (int i = 0; i < 15; ++i) {
                CHECK(call.push_handle(
                    {0x100u + static_cast<uint64_t>(i), 0x200u + static_cast<uint64_t>(i)}));
            }
            CHECK(call.ctx.arg_count == 30u);
            CHECK(call.push_u64(0x999u));
            CHECK(call.ctx.arg_count == 31u);
            CHECK(!call.push_handle({1u, 2u}));
            CHECK(call.ctx.arg_count == 31u);
            CHECK(!call.push_vec3({1.0f, 2.0f, 3.0f}));
            CHECK(call.ctx.arg_count == 31u);
            CHECK(call.push_u64(0xAAAu));
            CHECK(call.ctx.arg_count == 32u);
            CHECK(!call.push_u64(0xBBBu));
            CHECK(call.ctx.arg_count == 32u);
        }

        // Exact 32-slot dispatch: 1 handle (0..1) + 28 scalars (2..29) + 1 Vec3 (30..31).
        {
            vise::NativeCall call{};
            const vise::NativeHandle h0{0xABCD0001ULL, 0xABCD0002ULL};
            const vise::Vec3 v_last{-9.5f, 18.75f, -0.0f};
            CHECK(call.push_handle(h0));
            for (int i = 0; i < 28; ++i)
                CHECK(call.push_i32(i - 14));
            CHECK(call.push_vec3(v_last));
            CHECK(call.ctx.arg_count == VISE_NATIVE_MAX_ARGS);

            CHECK(api.invoke_native(kHashEchoMax32Args, call) == VISE_OK);
            CHECK(call.ctx.return_count == 4u);
            const auto rh = call.return_handle(0u);
            CHECK(rh.lo == h0.lo && rh.hi == h0.hi);
            const auto rv = call.return_vec3(2u);
            CHECK(std::bit_cast<uint32_t>(rv.x) == std::bit_cast<uint32_t>(v_last.x));
            CHECK(std::bit_cast<uint32_t>(rv.y) == std::bit_cast<uint32_t>(v_last.y));
            CHECK(std::bit_cast<uint32_t>(rv.z) == std::bit_cast<uint32_t>(v_last.z));
        }

        return true;
    };

    return run_inside_script_tick(registry, body);
}

// -----------------------------------------------------------------------------
// 3. vise_host_compatible() and C ABI utility boundary cases
// -----------------------------------------------------------------------------

bool test_vise_host_compatible_boundaries()
{
    CHECK(vise_host_compatible(nullptr) == 0);
    CHECK(vise::Host(nullptr).check() == VISE_ERR_INVALID_ARG);

    vise_host_api_v1 api{};
    api.size = sizeof(vise_host_api_v1);
    api.abi_major = VISE_ABI_MAJOR;
    api.abi_minor = VISE_ABI_MINOR;
    CHECK(vise_host_compatible(&api) == 1);
    CHECK(vise::Host(&api).check() == VISE_OK);

    // Additive future host struct (larger size + higher minor) must be compatible.
    {
        vise_host_api_v1 newer = api;
        newer.size = sizeof(vise_host_api_v1) + 64u;
        newer.abi_minor = static_cast<uint16_t>(VISE_ABI_MINOR + 1u);
        CHECK(vise_host_compatible(&newer) == 1);
        CHECK(vise::Host(&newer).check() == VISE_OK);

        newer.abi_minor = std::numeric_limits<uint16_t>::max();
        CHECK(vise_host_compatible(&newer) == 1);
    }

    // Size below sizeof(vise_host_api_v1) must be rejected even with newer minor.
    {
        vise_host_api_v1 zero_size = api;
        zero_size.size = 0u;
        CHECK(vise_host_compatible(&zero_size) == 0);
        CHECK(vise::Host(&zero_size).check() == VISE_ERR_ABI_MISMATCH);

        vise_host_api_v1 short_by_one = api;
        short_by_one.size = static_cast<uint32_t>(sizeof(vise_host_api_v1) - 1u);
        short_by_one.abi_minor = static_cast<uint16_t>(VISE_ABI_MINOR + 5u);
        CHECK(vise_host_compatible(&short_by_one) == 0);
        CHECK(vise::Host(&short_by_one).check() == VISE_ERR_ABI_MISMATCH);
    }

    // Major mismatch (0, major + 1, 0xFFFF) must be rejected.
    for (uint16_t bad_major :
         std::array<uint16_t, 3>{0u, static_cast<uint16_t>(VISE_ABI_MAJOR + 1u), 0xFFFFu}) {
        vise_host_api_v1 mismatch = api;
        mismatch.abi_major = bad_major;
        CHECK(vise_host_compatible(&mismatch) == 0);
        CHECK(vise::Host(&mismatch).check() == VISE_ERR_ABI_MISMATCH);
    }

    // Minor older than compiled plugin minor (e.g. host 1.0 vs plugin 1.1) must be rejected.
    static_assert(VISE_ABI_MINOR >= 1);
    {
        vise_host_api_v1 older_minor = api;
        older_minor.abi_minor = static_cast<uint16_t>(VISE_ABI_MINOR - 1u);
        CHECK(vise_host_compatible(&older_minor) == 0);
        CHECK(vise::Host(&older_minor).check() == VISE_ERR_ABI_MISMATCH);
    }

    // vise_handle_valid() & vise_status_name() boundaries.
    CHECK(vise_handle_valid({0u, 0u}) == 0);
    CHECK(vise_handle_valid({0u, 42u}) == 0);
    CHECK(vise_handle_valid({1u, 0u}) == 1);
    CHECK(vise_handle_valid({0xFFFFFFFFu, 0xFFFFFFFFu}) == 1);

    CHECK(std::string_view(vise_status_name(VISE_OK)) == "ok");
    CHECK(std::string_view(vise_status_name(VISE_ERR_INVALID_ARG)) == "invalid_arg");
    CHECK(std::string_view(vise_status_name(VISE_ERR_ABI_MISMATCH)) == "abi_mismatch");
    CHECK(std::string_view(vise_status_name(VISE_ERR_NOT_SUPPORTED)) == "not_supported");
    CHECK(std::string_view(vise_status_name(VISE_ERR_ALREADY_REGISTERED)) == "already_registered");
    CHECK(std::string_view(vise_status_name(VISE_ERR_OUT_OF_MEMORY)) == "out_of_memory");
    CHECK(std::string_view(vise_status_name(VISE_ERR_NOT_FOUND)) == "not_found");
    CHECK(std::string_view(vise_status_name(VISE_ERR_UNAVAILABLE)) == "unavailable");
    CHECK(std::string_view(vise_status_name(VISE_ERR_INTERNAL)) == "internal");
    CHECK(std::string_view(vise_status_name(static_cast<vise_status_t>(999))) == "unknown");

    return true;
}

// -----------------------------------------------------------------------------
// 4. .pdata hash-extraction edge cases (extract_gta6_native_hash_from_stub)
// -----------------------------------------------------------------------------

template <typename T>
void write_le_bytes(std::vector<uint8_t>& buf, std::size_t offset, T value)
{
    std::memcpy(buf.data() + offset, &value, sizeof(T));
}

bool test_pdata_hash_extraction_edge_cases()
{
    using vise::linux_preload::extract_gta6_native_hash_from_stub;
    using vise::linux_preload::parse_pe64_pdata_directory;

    uint64_t out = 0u;
    std::vector<uint8_t> small_buf(64u, 0x90u);
    const uint8_t* begin = small_buf.data();
    const uint8_t* end = begin + small_buf.size();

    // Null & out-of-range pointer checks.
    CHECK(!extract_gta6_native_hash_from_stub(nullptr, begin, end, 0u, out));
    CHECK(!extract_gta6_native_hash_from_stub(begin, nullptr, end, 0u, out));
    CHECK(!extract_gta6_native_hash_from_stub(begin, begin, nullptr, 0u, out));
    CHECK(!extract_gta6_native_hash_from_stub(end, begin, end, 0u, out));
    CHECK(!extract_gta6_native_hash_from_stub(begin, begin + 10u, end, 0u, out));
    CHECK(!extract_gta6_native_hash_from_stub(end - 5u, begin, end, 0u, out)); // avail < 6
    CHECK(!extract_gta6_native_hash_from_stub(std::span<const uint8_t>{}, 0u, 0u, out));
    CHECK(!extract_gta6_native_hash_from_stub(small_buf, 64u, 0u, out));

    // Exact cmp window boundary: offset 28 (28+4=32) succeeds, offset 29 (29+4=33) fails.
    {
        std::vector<uint8_t> img(256u, 0x90u);
        constexpr uint64_t kHash = 0x1111AAAA2222BBBBULL;
        // Place cmp at offset 28, js short +10 at offset 32 (next IP = 34, target = 44).
        img[28] = 0x83u;
        img[29] = 0x79u;
        img[30] = 0x10u;
        img[31] = 0x00u;
        img[32] = 0x78u;
        img[33] = 0x0Au;
        img[44] = 0x48u;
        img[45] = 0xB8u;
        write_le_bytes<uint64_t>(img, 46u, kHash);

        out = 0u;
        CHECK(extract_gta6_native_hash_from_stub(img, 0u, 0u, out));
        CHECK(out == kHash);

        // Shift by +1 byte so cmp starts at offset 29 -> exceeds 32-byte prologue scan limit.
        std::vector<uint8_t> shifted(256u, 0x90u);
        std::memcpy(shifted.data() + 1u, img.data(), 100u);
        out = 0u;
        CHECK(!extract_gta6_native_hash_from_stub(shifted, 0u, 0u, out));
    }

    // Exact js search boundary: cmp_pos + 11 succeeds, cmp_pos + 12 fails.
    {
        std::vector<uint8_t> img(256u, 0x90u);
        constexpr uint64_t kHash = 0x3333CCCC4444DDDDULL;
        img[0] = 0x83u;
        img[1] = 0x79u;
        img[2] = 0x10u;
        img[3] = 0x00u;
        // cmp_pos = 4; place js short at 4 + 11 = 15 (next IP = 17, rel8 = +16 -> target = 33).
        img[15] = 0x78u;
        img[16] = 0x10u;
        img[33] = 0x48u;
        img[34] = 0xB9u;
        write_le_bytes<uint64_t>(img, 35u, kHash);
        out = 0u;
        CHECK(extract_gta6_native_hash_from_stub(img, 0u, 0u, out));
        CHECK(out == kHash);

        // Move js short to cmp_pos + 12 = 16 -> rejected.
        img[15] = 0x90u;
        img[16] = 0x78u;
        img[17] = 0x10u;
        img[34] = 0x48u;
        img[35] = 0xB9u;
        write_le_bytes<uint64_t>(img, 36u, kHash);
        out = 0u;
        CHECK(!extract_gta6_native_hash_from_stub(img, 0u, 0u, out));
    }

    // Truncated `js near` (0F 88) at end of buffer must not OOB-read.
    {
        std::vector<uint8_t> trunc = {0x83u, 0x79u, 0x10u, 0x00u, 0x0Fu, 0x88u, 0x01u, 0x00u};
        CHECK(!extract_gta6_native_hash_from_stub(trunc, 0u, 0u, out));
    }

    // Backward jump before image_begin & forward jump leaving < 10 bytes before image_end.
    {
        std::vector<uint8_t> img(64u, 0x90u);
        // Entry at 0x04: cmp + js short -32 -> target = 4 + 6 - 32 = -22 (before image_begin).
        img[4] = 0x83u;
        img[5] = 0x79u;
        img[6] = 0x10u;
        img[7] = 0x00u;
        img[8] = 0x78u;
        img[9] = static_cast<uint8_t>(static_cast<int8_t>(-32));
        CHECK(!extract_gta6_native_hash_from_stub(img, 4u, 0u, out));

        // Forward jump to offset 55 (64 - 55 = 9 < 10 bytes left for mov r64, imm64).
        img[8] = 0x78u;
        img[9] = static_cast<uint8_t>(55 - 10);
        img[55] = 0x48u;
        img[56] = 0xB8u;
        CHECK(!extract_gta6_native_hash_from_stub(img, 4u, 0u, out));
    }

    // All 16 REX.W mov r64, imm64 register encodings (48 B8..BF and 49 B8..BF).
    for (uint8_t rex : std::array<uint8_t, 2>{0x48u, 0x49u}) {
        for (uint8_t op = 0xB8u; op <= 0xBFu; ++op) {
            std::vector<uint8_t> img(64u, 0x90u);
            const uint64_t expected =
                0xA000000000000000ULL | (static_cast<uint64_t>(rex) << 16u) | op;
            img[0] = 0x83u;
            img[1] = 0x79u;
            img[2] = 0x10u;
            img[3] = 0x00u;
            img[4] = 0x78u;
            img[5] = 0x0Au; // target = 16
            img[16] = rex;
            img[17] = op;
            write_le_bytes<uint64_t>(img, 18u, expected);
            out = 0u;
            CHECK(extract_gta6_native_hash_from_stub(img, 0u, 0u, out));
            CHECK(out == expected);
            out = 0u;
            CHECK(extract_gta6_native_hash_from_stub(img, 0u, expected, out));
            CHECK(out == expected);
        }
    }

    // Invalid REX / opcode encodings must be rejected.
    struct InvalidRexOp {
        uint8_t rex;
        uint8_t op;
    };
    for (const auto& [rex, op] : std::array<InvalidRexOp, 4>{
             {{0x40u, 0xB8u}, {0x4Au, 0xB8u}, {0x48u, 0xB7u}, {0x49u, 0xC0u}}}) {
        std::vector<uint8_t> img(64u, 0x90u);
        img[0] = 0x83u;
        img[1] = 0x79u;
        img[2] = 0x10u;
        img[3] = 0x00u;
        img[4] = 0x78u;
        img[5] = 0x0Au;
        img[16] = rex;
        img[17] = op;
        write_le_bytes<uint64_t>(img, 18u, 0xDEADBEEFCAFEBABEULL);
        CHECK(!extract_gta6_native_hash_from_stub(img, 0u, 0u, out));
    }

    // Hash block with decoy mov r64, imm64 before expected_hash, and exact 24-byte boundary (offset 14 vs 15).
    {
        std::vector<uint8_t> img(128u, 0x90u);
        constexpr uint64_t kDecoy = 0x0000000000000001ULL;
        constexpr uint64_t kTarget = 0x9E8F7D6C5B4A3928ULL;
        img[0] = 0x83u;
        img[1] = 0x79u;
        img[2] = 0x10u;
        img[3] = 0x00u;
        img[4] = 0x78u;
        img[5] = 0x0Au; // target = 16
        // Decoy at hash_block + 0 (bytes 0..9)
        img[16] = 0x48u;
        img[17] = 0xB8u;
        write_le_bytes<uint64_t>(img, 18u, kDecoy);
        // Real hash at hash_block + 14 (bytes 14..23, exact end of 24-byte window!)
        img[30] = 0x49u;
        img[31] = 0xBFu;
        write_le_bytes<uint64_t>(img, 32u, kTarget);

        // expected_hash == 0 returns first non-zero (kDecoy).
        out = 0u;
        CHECK(extract_gta6_native_hash_from_stub(img, 0u, 0u, out));
        CHECK(out == kDecoy);

        // expected_hash == kTarget skips kDecoy and matches at offset 14!
        out = 0u;
        CHECK(extract_gta6_native_hash_from_stub(img, 0u, kTarget, out));
        CHECK(out == kTarget);

        // Zero immediate in first slot is skipped when expected_hash == 0.
        write_le_bytes<uint64_t>(img, 18u, 0ULL);
        out = 0u;
        CHECK(extract_gta6_native_hash_from_stub(img, 0u, 0u, out));
        CHECK(out == kTarget);

        // Shift target to hash_block + 15 (bytes 15..24 -> exceeds 24-byte scan window) -> rejected!
        img[30] = 0x90u;
        img[31] = 0x49u;
        img[32] = 0xBFu;
        write_le_bytes<uint64_t>(img, 33u, kTarget);
        out = 0u;
        CHECK(!extract_gta6_native_hash_from_stub(img, 0u, kTarget, out));
    }

    // Malformed PE64 .pdata directory edge cases: negative e_lfanew, e_lfanew past buffer,
    // uint32 overflow on exc_rva + exc_size, and exc_size < sizeof(PeRuntimeFunction).
    {
        std::vector<uint8_t> pe(512u, 0u);
        write_le_bytes<uint16_t>(pe, 0u, vise::linux_preload::pe_dos_signature);

        // Negative e_lfanew
        write_le_bytes<int32_t>(pe, 60u, -16);
        CHECK(!parse_pe64_pdata_directory(pe).has_value());

        // e_lfanew past end of buffer
        write_le_bytes<int32_t>(pe, 60u, 480);
        CHECK(!parse_pe64_pdata_directory(pe).has_value());

        // Valid header structure with overflow / undersized exception directory
        write_le_bytes<int32_t>(pe, 60u, 0x80);
        write_le_bytes<uint32_t>(pe, 0x80u, vise::linux_preload::pe_nt_signature);
        write_le_bytes<uint16_t>(pe, 0x80u + 4u + 16u, 240u); // SizeOfOptionalHeader
        const std::size_t opt = 0x80u + 4u + 20u;
        write_le_bytes<uint16_t>(pe, opt + 0u, vise::linux_preload::pe_optional_hdr64_magic);
        write_le_bytes<uint32_t>(pe, opt + 56u, 0x10000u); // SizeOfImage
        write_le_bytes<uint32_t>(pe, opt + 108u, 16u);     // NumberOfRvaAndSizes

        const std::size_t exc = opt + 112u + 3u * 8u;
        // exc_size = 8 < 12 -> rejected
        write_le_bytes<uint32_t>(pe, exc + 0u, 0x1000u);
        write_le_bytes<uint32_t>(pe, exc + 4u, 8u);
        CHECK(!parse_pe64_pdata_directory(pe).has_value());

        // exc_rva + exc_size overflows uint32 -> rejected
        write_le_bytes<uint32_t>(pe, exc + 0u, 0xFFFFF000u);
        write_le_bytes<uint32_t>(pe, exc + 4u, 0x2000u);
        CHECK(!parse_pe64_pdata_directory(pe).has_value());

        // NumberOfRvaAndSizes == 3 (excludes index 3) -> rejected
        write_le_bytes<uint32_t>(pe, exc + 0u, 0x1000u);
        write_le_bytes<uint32_t>(pe, exc + 4u, 24u);
        write_le_bytes<uint32_t>(pe, opt + 108u, 3u);
        CHECK(!parse_pe64_pdata_directory(pe).has_value());

        // Valid exception directory -> succeeds
        write_le_bytes<uint32_t>(pe, opt + 108u, 16u);
        const auto dir = parse_pe64_pdata_directory(pe);
        CHECK(dir.has_value());
        CHECK(dir->exception_rva == 0x1000u);
        CHECK(dir->exception_size == 24u);
        CHECK(dir->image_size == 0x10000u);
    }

    return true;
}

// -----------------------------------------------------------------------------
// 5. 6,829-entry NativeRegistry stress test loaded from profiles/natives.1.0.2.1.json
// -----------------------------------------------------------------------------

vise_status_t stress_echo_entry_hash_handler(void* user, NativeCallContext& ctx) noexcept
{
    const auto* entry = static_cast<const vise::core::NativeMapEntry*>(user);
    if (!entry)
        return VISE_ERR_INTERNAL;
    if (!ctx.set_return_u64(entry->hash, 0u))
        return VISE_ERR_INTERNAL;
    if (!ctx.set_return_u64(entry->rva.value_or(0u), 1u))
        return VISE_ERR_INTERNAL;
    return VISE_OK;
}

bool test_6829_native_registry_stress()
{
    const auto path = std::filesystem::path(natives_1021_path);
    std::ifstream stream(path, std::ios::in | std::ios::binary);
    CHECK(stream.is_open());

    std::ostringstream buffer;
    buffer << stream.rdbuf();
    CHECK(!stream.bad());

    const auto parsed = parse_native_map_json(buffer.str());
    CHECK(static_cast<bool>(parsed));
    CHECK(parsed.error == NativeMapError::none);
    CHECK(parsed.schema == "vise.native_map.v1");
    CHECK(parsed.build == "1.0.2.1");
    CHECK(parsed.entries.size() >= 6829u);

    // Register every single one of the 6,829 entries into NativeRegistry.
    NativeRegistry registry;
    for (const auto& entry : parsed.entries) {
        CHECK(entry.hash != 0u);
        CHECK(!entry.name.empty());
        CHECK(entry.rva.has_value() && *entry.rva != 0u);
        CHECK(registry.register_native(entry.hash, stress_echo_entry_hash_handler,
                                       const_cast<vise::core::NativeMapEntry*>(&entry),
                                       entry.name) == VISE_OK);
    }
    CHECK(registry.count() == parsed.entries.size());

    // Look up & invoke EVERY entry by both hash and canonical name.
    NativeCallContext ctx{};
    for (const auto& entry : parsed.entries) {
        CHECK(registry.contains(entry.hash));
        const auto* desc = registry.find(entry.hash);
        CHECK(desc != nullptr && desc->hash == entry.hash && desc->name == entry.name);

        const auto by_name = registry.find_hash_by_name(entry.name);
        CHECK(by_name.has_value() && *by_name == entry.hash);

        ctx.reset();
        CHECK(registry.invoke(entry.hash, ctx) == VISE_OK);
        CHECK(ctx.return_count == 2u);
        CHECK(ctx.return_u64(0u) == entry.hash);
        CHECK(ctx.return_u64(1u) == *entry.rva);
    }

    // Stress-test unregistering 500 spread-out entries, verifying lookups, and re-registering (slot reuse).
    std::vector<std::size_t> removed_indices;
    removed_indices.reserve(500u);
    const std::size_t stride = parsed.entries.size() / 500u;
    for (std::size_t i = 0u; i < 500u; ++i)
        removed_indices.push_back(i * stride);

    for (std::size_t idx : removed_indices) {
        const auto& entry = parsed.entries[idx];
        CHECK(registry.unregister_native(entry.hash) == VISE_OK);
        CHECK(!registry.contains(entry.hash));
        CHECK(!registry.find_hash_by_name(entry.name).has_value());
        ctx.reset();
        CHECK(registry.invoke(entry.hash, ctx) == VISE_ERR_NOT_FOUND);
    }
    CHECK(registry.count() == parsed.entries.size() - removed_indices.size());

    // Re-register all 500 entries and verify full count + lookups restored.
    for (std::size_t idx : removed_indices) {
        const auto& entry = parsed.entries[idx];
        CHECK(registry.register_native(entry.hash, stress_echo_entry_hash_handler,
                                       const_cast<vise::core::NativeMapEntry*>(&entry),
                                       entry.name) == VISE_OK);
    }
    CHECK(registry.count() == parsed.entries.size());

    // Spot-check end-to-end ABI 1.1 resolve_native_name + invoke_native inside Core::dispatch
    // against the full 6,829-entry registry.
    auto tick_probe = [](const vise_host_api_v1* host) -> bool {
        const vise::Host api(host);
        CHECK(api.has_natives());
        for (std::string_view name :
             {"PLAYER::PLAYER_PED_ID",
              "ENTITY::GET_ENTITY_COORDS",
              "CLOCK::GET_CLOCK_HOURS",
              "VEHICLE::SET_VEHICLE_FORWARD_SPEED",
              "WEAPON::_SET_PED_INFINITE_AMMO_ALL",
              "MAP::_GET_WAYPOINT_COORDS",
              "MISC::SET_TIME_SCALE"}) {
            uint64_t hash = 0u;
            CHECK(api.resolve_native_name(name, &hash) == VISE_OK);
            CHECK(hash != 0u);
            vise::NativeCall call{};
            CHECK(api.invoke_native(hash, call) == VISE_OK);
            CHECK(call.ctx.return_count == 2u);
            CHECK(call.return_u64(0u) == hash);
            CHECK(call.return_u64(1u) != 0u);
        }
        return true;
    };

    CHECK(run_inside_script_tick(registry, tick_probe));
    return true;
}

} // namespace

int main()
{
    if (!test_128byte_return_scratch_and_clamping())
        return 1;
    if (!test_handle_and_vec3_marshaling())
        return 1;
    if (!test_vise_host_compatible_boundaries())
        return 1;
    if (!test_pdata_hash_extraction_edge_cases())
        return 1;
    if (!test_6829_native_registry_stress())
        return 1;

    std::puts("VISE native ABI & fault-tolerance regression tests passed");
    return 0;
}

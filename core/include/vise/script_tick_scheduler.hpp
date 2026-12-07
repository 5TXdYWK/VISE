#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>

namespace vise::core {

enum class ScriptTickDecision {
    not_due,
    defer,
    dispatch_rich,
    dispatch_ped_only,
    dispatch_fallback,
};

constexpr bool is_dispatch_decision(ScriptTickDecision decision) noexcept
{
    return decision == ScriptTickDecision::dispatch_rich ||
           decision == ScriptTickDecision::dispatch_ped_only ||
           decision == ScriptTickDecision::dispatch_fallback;
}

// Frame-rate-independent deferral state machine for script-thread tick dispatch.
//
// When a tick is due (`now >= next_tick`), a full rich script (running VM with
// both ped and object task tokens) dispatches immediately. Non-rich scripts
// start a burst deferral window anchored at `first_deferred_at` (the first
// due call of the current burst, independent of the inter-frame gap). This
// guarantees that even at 5-20 FPS (50-200ms frame times), ambient scripts at
// the start of a frame burst do not preempt the rich gameplay script arriving
// 1-3ms later, while main-menu / loading screens still fall back cleanly after
// `fallback_defer_wait` or `fallback_max_deferred_calls`.
struct ScriptTickScheduler {
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;
    using Duration = Clock::duration;

    static constexpr auto kDefaultPedOnlyDeferWait = std::chrono::milliseconds(15);
    static constexpr auto kDefaultFallbackDeferWait = std::chrono::milliseconds(80);
    static constexpr uint32_t kDefaultFallbackMaxDeferredCalls = 256u;

    Duration tick_interval = std::chrono::duration_cast<Duration>(
        std::chrono::duration<double>(1.0 / 60.0));
    Duration ped_only_defer_wait = kDefaultPedOnlyDeferWait;
    Duration fallback_defer_wait = kDefaultFallbackDeferWait;
    uint32_t fallback_max_deferred_calls = kDefaultFallbackMaxDeferredCalls;

    TimePoint last_tick{};
    TimePoint next_tick{};
    TimePoint first_deferred_at{};
    uint32_t deferred_calls = 0u;
    bool deferring = false;
    bool initialized_clock = false;

    void reset(Duration interval) noexcept
    {
        tick_interval = interval;
        last_tick = TimePoint{};
        next_tick = TimePoint{};
        first_deferred_at = TimePoint{};
        deferred_calls = 0u;
        deferring = false;
        initialized_clock = false;
    }

    ScriptTickDecision evaluate(TimePoint now,
                                bool vm_running,
                                bool has_ped_task,
                                bool has_obj_task) noexcept
    {
        return evaluate(now, vm_running, has_ped_task, has_obj_task, has_ped_task && has_obj_task);
    }

    ScriptTickDecision evaluate(TimePoint now,
                                bool vm_running,
                                bool has_ped_task,
                                bool has_obj_task,
                                bool has_veh_task) noexcept
    {
        if (!initialized_clock) {
            last_tick = now;
            next_tick = now;
            initialized_clock = true;
        }

        if (now < next_tick)
            return ScriptTickDecision::not_due;

        if (vm_running && has_ped_task && has_obj_task && has_veh_task) {
            deferring = false;
            deferred_calls = 0u;
            return ScriptTickDecision::dispatch_rich;
        }

        if (!deferring) {
            deferring = true;
            first_deferred_at = now;
            deferred_calls = 1u;
            return ScriptTickDecision::defer;
        }

        ++deferred_calls;
        const Duration deferred_for =
            (now >= first_deferred_at) ? (now - first_deferred_at) : Duration::zero();

        if (vm_running && (has_ped_task || has_veh_task) && deferred_for >= ped_only_defer_wait) {
            deferring = false;
            deferred_calls = 0u;
            return ScriptTickDecision::dispatch_ped_only;
        }

        if (deferred_for >= fallback_defer_wait ||
            deferred_calls >= fallback_max_deferred_calls) {
            deferring = false;
            deferred_calls = 0u;
            return ScriptTickDecision::dispatch_fallback;
        }

        return ScriptTickDecision::defer;
    }

    // Records a completed dispatch at `now`, advances `last_tick` / `next_tick`,
    // and returns the clamped frame delta in seconds `[0.001, 0.25]`.
    double commit_dispatch(TimePoint now) noexcept
    {
        const double raw_dt = std::chrono::duration<double>(now - last_tick).count();
        last_tick = now;
        next_tick = now + tick_interval;
        deferring = false;
        deferred_calls = 0u;
        return std::clamp(raw_dt, 0.001, 0.25);
    }
};

} // namespace vise::core

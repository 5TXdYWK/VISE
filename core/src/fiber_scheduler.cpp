#include <vise/fiber_scheduler.hpp>

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace vise::core {

struct FiberSchedulerBridge {
    static thread_local FiberScheduler::Slot* active_slot;

    static VOID WINAPI trampoline(LPVOID param)
    {
        auto* const slot = static_cast<FiberScheduler::Slot*>(param);
        slot->entry(slot->user);
        slot->state = FiberScheduler::SlotState::finished;

        // Returning from a Win32 fiber exits the thread; always switch back to
        // the host scheduler fiber so the slot can be deleted safely.
        for (;;) {
            SwitchToFiber(slot->scheduler->host_fiber_);
        }
    }
};

thread_local FiberScheduler::Slot* FiberSchedulerBridge::active_slot = nullptr;

FiberScheduler::~FiberScheduler()
{
    clear();

    if (converted_host_thread_ &&
        static_cast<uint32_t>(GetCurrentThreadId()) == host_thread_id_ &&
        IsThreadAFiber() != FALSE &&
        GetCurrentFiber() == host_fiber_) {
        ConvertFiberToThread();
    }

    host_fiber_ = nullptr;
    host_thread_id_ = 0;
    converted_host_thread_ = false;
}

FiberScheduler::Slot* FiberScheduler::find(vise_handle_t handle) noexcept
{
    if (handle.id == 0u || handle.id > slots_.size())
        return nullptr;

    auto& slot = slots_[handle.id - 1u];
    if (slot.state == SlotState::empty || slot.generation != handle.generation)
        return nullptr;
    return &slot;
}

void FiberScheduler::destroy_slot(Slot& slot) noexcept
{
    if (slot.fiber != nullptr) {
        DeleteFiber(slot.fiber);
        slot.fiber = nullptr;
    }

    const auto id = static_cast<uint32_t>(&slot - slots_.data() + 1);
    const auto end = order_.begin() + static_cast<std::ptrdiff_t>(count_);
    const auto position = std::find_if(
        order_.begin(), end,
        [id](vise_handle_t handle) noexcept { return handle.id == id; });
    if (position != end) {
        std::move(position + 1, end, position);
        --count_;
    }

    const uint32_t generation = slot.generation;
    slot = Slot{};
    slot.generation = generation;
}

vise_status_t FiberScheduler::spawn(FiberEntry entry, void* user,
                                    vise_handle_t* out_handle) noexcept
{
    if (out_handle == nullptr)
        return VISE_ERR_INVALID_ARG;
    *out_handle = vise_handle_t{0u, 0u};

    if (entry == nullptr)
        return VISE_ERR_INVALID_ARG;

    Slot* available = nullptr;
    for (auto& slot : slots_) {
        // Retire an exhausted slot instead of wrapping generation and reusing old handles.
        if (slot.state == SlotState::empty &&
            slot.generation < std::numeric_limits<uint32_t>::max()) {
            available = &slot;
            break;
        }
    }

    if (available == nullptr)
        return VISE_ERR_OUT_OF_MEMORY;

    void* const fiber = CreateFiber(0u, &FiberSchedulerBridge::trampoline, available);
    if (fiber == nullptr)
        return VISE_ERR_OUT_OF_MEMORY;

    const auto id = static_cast<uint32_t>(available - slots_.data() + 1);
    const uint32_t generation = available->generation + 1u;

    available->scheduler = this;
    available->fiber = fiber;
    available->entry = entry;
    available->user = user;
    available->generation = generation;
    available->wait_ms = 0.0;
    available->state = SlotState::ready;

    const vise_handle_t handle{id, generation};
    order_[count_++] = handle;
    *out_handle = handle;
    return VISE_OK;
}

vise_status_t FiberScheduler::cancel(vise_handle_t handle) noexcept
{
    Slot* const slot = find(handle);
    if (slot == nullptr || slot->state == SlotState::cancel_requested)
        return VISE_ERR_NOT_FOUND;

    if (slot == FiberSchedulerBridge::active_slot) {
        slot->state = SlotState::cancel_requested;
        return VISE_OK;
    }

    destroy_slot(*slot);
    return VISE_OK;
}

vise_status_t FiberScheduler::tick(double dt_seconds) noexcept
{
    if (ticking_)
        return VISE_ERR_UNAVAILABLE;

    if (!std::isfinite(dt_seconds) || dt_seconds < 0.0)
        return VISE_ERR_INVALID_ARG;

    if (IsThreadAFiber() == FALSE) {
        void* const host = ConvertThreadToFiber(nullptr);
        if (host == nullptr)
            return VISE_ERR_INTERNAL;
        host_fiber_ = host;
        host_thread_id_ = static_cast<uint32_t>(GetCurrentThreadId());
        converted_host_thread_ = true;
    } else {
        host_fiber_ = GetCurrentFiber();
    }

    ticking_ = true;

    const auto pending = order_;
    const std::size_t pending_count = count_;
    const double dt_ms = dt_seconds * 1000.0;

    for (std::size_t i = 0; i < pending_count; ++i) {
        Slot* const slot = find(pending[i]);
        if (slot == nullptr || slot->state != SlotState::waiting)
            continue;

        if (dt_ms >= slot->wait_ms) {
            slot->wait_ms = 0.0;
            slot->state = SlotState::ready;
        } else {
            slot->wait_ms -= dt_ms;
        }
    }

    for (std::size_t i = 0; i < pending_count; ++i) {
        Slot* const slot = find(pending[i]);
        if (slot == nullptr || slot->state != SlotState::ready)
            continue;

        slot->state = SlotState::running;
        Slot* const previous_active = FiberSchedulerBridge::active_slot;
        FiberSchedulerBridge::active_slot = slot;
        SwitchToFiber(slot->fiber);
        FiberSchedulerBridge::active_slot = previous_active;

        if (slot->state == SlotState::finished || slot->state == SlotState::cancel_requested)
            destroy_slot(*slot);
    }

    ticking_ = false;
    return VISE_OK;
}

vise_status_t FiberScheduler::yield_ms(double ms) noexcept
{
    Slot* const slot = FiberSchedulerBridge::active_slot;
    if (slot == nullptr)
        return VISE_ERR_UNAVAILABLE;

    if (!std::isfinite(ms) || ms < 0.0 || ms > max_wait_ms)
        return VISE_ERR_INVALID_ARG;

    slot->wait_ms = (ms == 0.0) ? 0.0 : ms;
    if (slot->state == SlotState::running)
        slot->state = SlotState::waiting;

    SwitchToFiber(slot->scheduler->host_fiber_);
    return VISE_OK;
}

std::size_t FiberScheduler::active_count() const noexcept
{
    return count_;
}

void FiberScheduler::clear() noexcept
{
    for (auto& slot : slots_) {
        if (slot.state == SlotState::empty)
            continue;
        if (&slot == FiberSchedulerBridge::active_slot) {
            slot.state = SlotState::cancel_requested;
            continue;
        }
        destroy_slot(slot);
    }
}

} // namespace vise::core

#else

namespace vise::core {

FiberScheduler::~FiberScheduler() = default;

vise_status_t FiberScheduler::spawn(FiberEntry entry, void* user,
                                    vise_handle_t* out_handle) noexcept
{
    if (out_handle == nullptr)
        return VISE_ERR_INVALID_ARG;
    *out_handle = vise_handle_t{0u, 0u};

    if (entry == nullptr)
        return VISE_ERR_INVALID_ARG;

    (void)user;
    return VISE_ERR_NOT_SUPPORTED;
}

vise_status_t FiberScheduler::cancel(vise_handle_t handle) noexcept
{
    (void)handle;
    return VISE_ERR_NOT_SUPPORTED;
}

vise_status_t FiberScheduler::tick(double dt_seconds) noexcept
{
    (void)dt_seconds;
    return VISE_ERR_NOT_SUPPORTED;
}

vise_status_t FiberScheduler::yield_ms(double ms) noexcept
{
    (void)ms;
    return VISE_ERR_NOT_SUPPORTED;
}

std::size_t FiberScheduler::active_count() const noexcept
{
    return 0u;
}

void FiberScheduler::clear() noexcept
{
}

} // namespace vise::core

#endif

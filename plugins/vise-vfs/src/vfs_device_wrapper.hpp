#pragma once

#include "vfs_index.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>

namespace vise_vfs {

// Optional diagnostic callback fired when a VFS path is redirected.
using RedirectLogFn = void (*)(const char* vfs_path, const char* local_path, void* user);

// RAGE9 fiDeviceLoose wrapper: clones all 81 virtual slots from
// `fiDeviceLocal` (0x062FDAE0) and overrides only the 17 path-taking slots
// plus GetDebugName (slot 62). Every handle-based / async / DirectStorage slot
// inherits fiDeviceLocal's native implementation verbatim.
class LooseFileDevice {
public:
    static constexpr std::chrono::milliseconds kDefaultDrainTimeout{200};

    LooseFileDevice() noexcept {
        for (auto& vt : vtable_buffers_) {
            vt.fill(nullptr);
            install_override_slots(vt);
        }
        device_.vtable = vtable_buffers_[0u].data();
    }

    ~LooseFileDevice() noexcept {
        (void)unbind();
    }

    LooseFileDevice(const LooseFileDevice&) = delete;
    LooseFileDevice& operator=(const LooseFileDevice&) = delete;
    LooseFileDevice(LooseFileDevice&&) = delete;
    LooseFileDevice& operator=(LooseFileDevice&&) = delete;

    bool bind(FiDeviceObject* local_device,
              VfsIndex* index,
              RedirectLogFn log_fn = nullptr,
              void* log_user = nullptr) noexcept {
        if (local_device == nullptr || local_device->vtable == nullptr || index == nullptr) {
            return false;
        }

        // If currently bound, unbind and drain active slot calls first.
        if (bound_.load(std::memory_order_acquire)) {
            if (!unbind()) {
                return false;
            }
        }

        // Unconditionally reject rebind while any prior slot call is still in flight
        // (even after a previous unbind() drain timeout where bound_ is already false).
        {
            std::lock_guard<std::mutex> lock(instance_mutex_);
            if (draining_state_ != nullptr) {
                if (draining_state_->in_flight.load(std::memory_order_acquire) != 0u) {
                    return false;
                }
                draining_state_.reset();
            }
        }

        // Allocate an immutable BindingState snapshot so active calls never share
        // mutable orig_vtable/local_device/index storage with a future rebind.
        std::shared_ptr<BindingState> new_state;
        try {
            new_state = std::make_shared<BindingState>();
        } catch (...) {
            return false;
        }

        new_state->local_device = local_device;
        new_state->index = index;
        new_state->log = LogCallback{log_fn, log_fn != nullptr ? log_user : nullptr};

        std::size_t next_vt_idx = 0u;
        {
            std::lock_guard<std::mutex> lock(instance_mutex_);
            if (bound_.load(std::memory_order_acquire)) {
                return false;
            }
            if (draining_state_ != nullptr) {
                if (draining_state_->in_flight.load(std::memory_order_acquire) != 0u) {
                    return false;
                }
                draining_state_.reset();
            }

            next_vt_idx = 1u - vtable_index_;
            auto& next_vt = vtable_buffers_[next_vt_idx];
            for (std::size_t i = 0u; i < kFiDeviceVtableSlotCount; ++i) {
                new_state->orig_vtable[i] = local_device->vtable[i];
                next_vt[i] = local_device->vtable[i];
            }
            install_override_slots(next_vt);

            // Atomically swap device_.vtable to the freshly populated buffer so
            // concurrent callers never observe a null or half-written vtable.
            std::atomic_ref<void**>(device_.vtable).store(
                next_vt.data(), std::memory_order_release);
            vtable_index_ = next_vt_idx;

            auto& reg = registry();
            std::lock_guard<std::mutex> reg_lock(reg.mutex);
            active_state_ = new_state;
            bound_.store(true, std::memory_order_release);
            reg.owner = this;
            reg.state = new_state;
        }

        return true;
    }

    // Unbinds the wrapper and waits up to `timeout` for in-flight slot calls to exit.
    // Returns true if all in-flight calls drained cleanly, false if any remain active.
    // Even on timeout, in-flight callers hold their own shared_ptr<BindingState> and
    // device_.vtable stays non-null and safe to dispatch.
    bool unbind(std::chrono::milliseconds timeout = kDefaultDrainTimeout) noexcept {
        std::shared_ptr<BindingState> state_to_drain;
        {
            std::lock_guard<std::mutex> lock(instance_mutex_);
            auto& reg = registry();
            std::lock_guard<std::mutex> reg_lock(reg.mutex);

            if (active_state_ != nullptr) {
                state_to_drain = std::move(active_state_);
                state_to_drain->active.store(false, std::memory_order_seq_cst);
                bound_.store(false, std::memory_order_release);
                if (reg.owner == this) {
                    reg.owner = nullptr;
                    reg.state.reset();
                }
                draining_state_ = state_to_drain;
            } else {
                bound_.store(false, std::memory_order_release);
                if (reg.owner == this) {
                    reg.owner = nullptr;
                    reg.state.reset();
                }
                state_to_drain = draining_state_;
            }
        }

        if (state_to_drain == nullptr) {
            return true;
        }

        bool drained = (state_to_drain->in_flight.load(std::memory_order_seq_cst) == 0u);
        if (!drained) {
            draining_.store(true, std::memory_order_release);
            const auto deadline = std::chrono::steady_clock::now() + timeout;
            std::unique_lock<std::mutex> drain_lock(state_to_drain->drain_mutex);
            drained = state_to_drain->drain_cv.wait_until(
                drain_lock,
                deadline,
                [&state_to_drain]() noexcept {
                    return state_to_drain->in_flight.load(std::memory_order_seq_cst) == 0u;
                });
            draining_.store(false, std::memory_order_release);
        }

        if (drained) {
            std::lock_guard<std::mutex> lock(instance_mutex_);
            if (draining_state_ == state_to_drain) {
                draining_state_.reset();
            }
        }

        return drained;
    }

    [[nodiscard]] bool is_bound() const noexcept {
        return bound_.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool is_draining() const noexcept {
        return draining_.load(std::memory_order_acquire);
    }

    [[nodiscard]] uint32_t in_flight_count() const noexcept {
        std::shared_ptr<BindingState> active;
        std::shared_ptr<BindingState> draining;
        {
            std::lock_guard<std::mutex> lock(instance_mutex_);
            active = active_state_;
            draining = draining_state_;
        }
        uint32_t total = 0u;
        if (active != nullptr) {
            total += active->in_flight.load(std::memory_order_acquire);
        }
        if (draining != nullptr && draining != active) {
            total += draining->in_flight.load(std::memory_order_acquire);
        }
        return total;
    }

    [[nodiscard]] FiDeviceObject* as_device() noexcept {
        return &device_;
    }

    [[nodiscard]] void* original_slot(std::size_t idx) const noexcept {
        if (idx >= kFiDeviceVtableSlotCount) {
            return nullptr;
        }
        std::shared_ptr<BindingState> state;
        {
            std::lock_guard<std::mutex> lock(instance_mutex_);
            state = active_state_ != nullptr ? active_state_ : draining_state_;
        }
        return state != nullptr ? state->orig_vtable[idx] : nullptr;
    }

    void set_log_callback(RedirectLogFn fn, void* user) noexcept {
        std::shared_ptr<BindingState> current;
        {
            std::lock_guard<std::mutex> lock(instance_mutex_);
            current = active_state_;
        }
        if (current != nullptr) {
            std::lock_guard<std::mutex> log_lock(current->log_mutex);
            current->log = LogCallback{fn, fn != nullptr ? user : nullptr};
        }
    }

private:
    struct LogCallback {
        RedirectLogFn fn = nullptr;
        void* user = nullptr;
    };

    struct BindingState {
        FiDeviceObject* local_device = nullptr;
        VfsIndex* index = nullptr;
        std::array<void*, kFiDeviceVtableSlotCount> orig_vtable{};
        std::atomic<uint32_t> in_flight{0u};
        std::atomic<bool> active{true};
        mutable std::mutex drain_mutex;
        std::condition_variable drain_cv;
        mutable std::mutex log_mutex;
        LogCallback log{};
    };

    struct GlobalSlotRegistry {
        std::mutex mutex;
        LooseFileDevice* owner = nullptr;
        std::shared_ptr<BindingState> state;
    };

    static GlobalSlotRegistry& registry() noexcept {
        static GlobalSlotRegistry reg;
        return reg;
    }

    static void install_override_slots(std::array<void*, kFiDeviceVtableSlotCount>& vt) noexcept {
        vt[fi_slot::kOpenEx]          = reinterpret_cast<void*>(&slot_open_ex);
        vt[fi_slot::kOpenBulk]        = reinterpret_cast<void*>(&slot_open_bulk);
        vt[fi_slot::kCreateBulk]      = reinterpret_cast<void*>(&slot_create_bulk);
        vt[fi_slot::kCreateEx]        = reinterpret_cast<void*>(&slot_create_ex);
        vt[fi_slot::kDelete]          = reinterpret_cast<void*>(&slot_delete);
        vt[fi_slot::kRename]          = reinterpret_cast<void*>(&slot_rename);
        vt[fi_slot::kMakeDirectory]   = reinterpret_cast<void*>(&slot_make_directory);
        vt[fi_slot::kUnmakeDirectory] = reinterpret_cast<void*>(&slot_unmake_directory);
        vt[fi_slot::kDiskFreeSpace]   = reinterpret_cast<void*>(&slot_disk_free_space);
        vt[fi_slot::kGetFileSize]     = reinterpret_cast<void*>(&slot_get_file_size);
        vt[fi_slot::kGetFileTime]     = reinterpret_cast<void*>(&slot_get_file_time);
        vt[fi_slot::kSetFileTime]     = reinterpret_cast<void*>(&slot_set_file_time);
        vt[fi_slot::kFindFileBeginEx] = reinterpret_cast<void*>(&slot_find_file_begin_ex);
        vt[fi_slot::kFindFileBegin]   = reinterpret_cast<void*>(&slot_find_file_begin);
        vt[fi_slot::kFixRelativeName] = reinterpret_cast<void*>(&slot_fix_relative_name);
        vt[fi_slot::kGetAttributes]   = reinterpret_cast<void*>(&slot_get_attributes);
        vt[fi_slot::kSetAttributes]   = reinterpret_cast<void*>(&slot_set_attributes);
        vt[fi_slot::kGetDebugName]    = reinterpret_cast<void*>(&slot_get_debug_name);
    }

    // RAII guard that atomically acquires a shared_ptr<BindingState> and increments
    // in_flight under the static global registry mutex before ever touching binding
    // state. Because SlotGuard never dereferences LooseFileDevice*, teardown and
    // destruction cannot race with slot entry or exit.
    class SlotGuard {
    public:
        SlotGuard() noexcept {
            auto& reg = registry();
            std::lock_guard<std::mutex> lock(reg.mutex);
            if (reg.state != nullptr &&
                reg.state->active.load(std::memory_order_acquire) &&
                reg.state->local_device != nullptr) {
                state_ = reg.state;
                state_->in_flight.fetch_add(1u, std::memory_order_acq_rel);
            }
        }

        ~SlotGuard() noexcept {
            if (state_ != nullptr) {
                const uint32_t prev = state_->in_flight.fetch_sub(1u, std::memory_order_seq_cst);
                if (prev == 1u && !state_->active.load(std::memory_order_seq_cst)) {
                    std::lock_guard<std::mutex> drain_lock(state_->drain_mutex);
                    state_->drain_cv.notify_all();
                }
            }
        }

        SlotGuard(const SlotGuard&) = delete;
        SlotGuard& operator=(const SlotGuard&) = delete;

        [[nodiscard]] bool valid() const noexcept {
            return state_ != nullptr && state_->local_device != nullptr;
        }

        [[nodiscard]] const BindingState* state() const noexcept {
            return state_.get();
        }

        [[nodiscard]] FiDeviceObject* local_device() const noexcept {
            return state_ != nullptr ? state_->local_device : nullptr;
        }

    private:
        std::shared_ptr<BindingState> state_;
    };

    static const char* translate_path(const BindingState* state,
                                      const char* input,
                                      std::string& scratch,
                                      bool notify_log = false,
                                      bool* out_rewritten = nullptr) noexcept {
        if (out_rewritten != nullptr) {
            *out_rewritten = false;
        }
        if (state == nullptr || input == nullptr || state->index == nullptr) {
            return input;
        }
        try {
            if (state->index->resolve(input, scratch)) {
                state->index->record_device_rewrite();
                if (out_rewritten != nullptr) {
                    *out_rewritten = true;
                }
                if (notify_log) {
                    LogCallback cb{};
                    {
                        std::lock_guard<std::mutex> log_lock(state->log_mutex);
                        cb = state->log;
                    }
                    if (cb.fn != nullptr) {
                        cb.fn(input, scratch.c_str(), cb.user);
                    }
                }
                return scratch.c_str();
            }
        } catch (...) {
            return input;
        }
        return input;
    }

    // Slot 01 (+0x008): uint64_t OpenEx(this, const char* filename, bool readOnly, uint32_t share, uint32_t flags)
    static uint64_t slot_open_ex(FiDeviceObject* /*self*/,
                                 const char* filename,
                                 uint8_t read_only,
                                 uint32_t share_mode,
                                 uint32_t flags) {
        SlotGuard guard;
        if (!guard.valid()) {
            return ~uint64_t{0u};
        }
        std::string resolved;
        const char* path = translate_path(guard.state(), filename, resolved, true);
        using Fn = uint64_t (*)(FiDeviceObject*, const char*, uint8_t, uint32_t, uint32_t);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kOpenEx]);
        return fn ? fn(guard.local_device(), path, read_only, share_mode, flags) : ~uint64_t{0u};
    }

    // Slot 05 (+0x028): uint64_t OpenBulk(this, const char* filename, uint64_t* outPtr)
    static uint64_t slot_open_bulk(FiDeviceObject* /*self*/,
                                   const char* filename,
                                   uint64_t* out_ptr) {
        SlotGuard guard;
        if (!guard.valid()) {
            return ~uint64_t{0u};
        }
        std::string resolved;
        const char* path = translate_path(guard.state(), filename, resolved, true);
        using Fn = uint64_t (*)(FiDeviceObject*, const char*, uint64_t*);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kOpenBulk]);
        return fn ? fn(guard.local_device(), path, out_ptr) : ~uint64_t{0u};
    }

    // Slot 07 (+0x038): uint64_t CreateBulk(this, const char* filename)
    static uint64_t slot_create_bulk(FiDeviceObject* /*self*/,
                                     const char* filename) {
        SlotGuard guard;
        if (!guard.valid()) {
            return ~uint64_t{0u};
        }
        std::string resolved;
        const char* path = translate_path(guard.state(), filename, resolved, false);
        using Fn = uint64_t (*)(FiDeviceObject*, const char*);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kCreateBulk]);
        return fn ? fn(guard.local_device(), path) : ~uint64_t{0u};
    }

    // Slot 08 (+0x040): uint64_t CreateEx(this, const char* filename, uint32_t share, uint32_t flags)
    static uint64_t slot_create_ex(FiDeviceObject* /*self*/,
                                   const char* filename,
                                   uint32_t share_mode,
                                   uint32_t flags) {
        SlotGuard guard;
        if (!guard.valid()) {
            return ~uint64_t{0u};
        }
        std::string resolved;
        const char* path = translate_path(guard.state(), filename, resolved, false);
        using Fn = uint64_t (*)(FiDeviceObject*, const char*, uint32_t, uint32_t);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kCreateEx]);
        return fn ? fn(guard.local_device(), path, share_mode, flags) : ~uint64_t{0u};
    }

    // Slot 23 (+0x0B8): bool Delete(this, const char* filename)
    static uint8_t slot_delete(FiDeviceObject* /*self*/, const char* filename) {
        SlotGuard guard;
        if (!guard.valid()) {
            return 0u;
        }
        std::string resolved;
        const char* path = translate_path(guard.state(), filename, resolved, false);
        using Fn = uint8_t (*)(FiDeviceObject*, const char*);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kDelete]);
        return fn ? fn(guard.local_device(), path) : 0u;
    }

    // Slot 24 (+0x0C0): bool Rename(this, const char* from, const char* to)
    static uint8_t slot_rename(FiDeviceObject* /*self*/,
                               const char* from_path,
                               const char* to_path) {
        SlotGuard guard;
        if (!guard.valid()) {
            return 0u;
        }
        std::string resolved_from;
        std::string resolved_to;
        const char* p_from = translate_path(guard.state(), from_path, resolved_from, false);
        const char* p_to = translate_path(guard.state(), to_path, resolved_to, false);
        using Fn = uint8_t (*)(FiDeviceObject*, const char*, const char*);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kRename]);
        return fn ? fn(guard.local_device(), p_from, p_to) : 0u;
    }

    // Slot 26 (+0x0D0): bool MakeDirectory(this, const char* path)
    static uint8_t slot_make_directory(FiDeviceObject* /*self*/, const char* path_in) {
        SlotGuard guard;
        if (!guard.valid()) {
            return 0u;
        }
        std::string resolved;
        const char* path = translate_path(guard.state(), path_in, resolved, false);
        using Fn = uint8_t (*)(FiDeviceObject*, const char*);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kMakeDirectory]);
        return fn ? fn(guard.local_device(), path) : 0u;
    }

    // Slot 27 (+0x0D8): bool UnmakeDirectory(this, const char* path)
    static uint8_t slot_unmake_directory(FiDeviceObject* /*self*/, const char* path_in) {
        SlotGuard guard;
        if (!guard.valid()) {
            return 0u;
        }
        std::string resolved;
        const char* path = translate_path(guard.state(), path_in, resolved, false);
        using Fn = uint8_t (*)(FiDeviceObject*, const char*);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kUnmakeDirectory]);
        return fn ? fn(guard.local_device(), path) : 0u;
    }

    // Slot 28 (+0x0E0): uint64_t GetDiskFreeSpace(this, const char* path)
    static uint64_t slot_disk_free_space(FiDeviceObject* /*self*/, const char* path_in) {
        SlotGuard guard;
        if (!guard.valid()) {
            return 0u;
        }
        std::string resolved;
        const char* path = translate_path(guard.state(), path_in, resolved, false);
        using Fn = uint64_t (*)(FiDeviceObject*, const char*);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kDiskFreeSpace]);
        return fn ? fn(guard.local_device(), path) : 0u;
    }

    // Slot 31 (+0x0F8): uint64_t GetFileSize(this, const char* filename)
    static uint64_t slot_get_file_size(FiDeviceObject* /*self*/, const char* filename) {
        SlotGuard guard;
        if (!guard.valid()) {
            return 0u;
        }
        std::string resolved;
        const char* path = translate_path(guard.state(), filename, resolved, false);
        using Fn = uint64_t (*)(FiDeviceObject*, const char*);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kGetFileSize]);
        return fn ? fn(guard.local_device(), path) : 0u;
    }

    // Slot 33 (+0x108): uint64_t GetFileTime(this, const char* filename)
    static uint64_t slot_get_file_time(FiDeviceObject* /*self*/, const char* filename) {
        SlotGuard guard;
        if (!guard.valid()) {
            return 0u;
        }
        std::string resolved;
        const char* path = translate_path(guard.state(), filename, resolved, false);
        using Fn = uint64_t (*)(FiDeviceObject*, const char*);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kGetFileTime]);
        return fn ? fn(guard.local_device(), path) : 0u;
    }

    // Slot 34 (+0x110): bool SetFileTime(this, const char* filename, uint64_t filetime)
    static uint8_t slot_set_file_time(FiDeviceObject* /*self*/,
                                      const char* filename,
                                      uint64_t filetime) {
        SlotGuard guard;
        if (!guard.valid()) {
            return 0u;
        }
        std::string resolved;
        const char* path = translate_path(guard.state(), filename, resolved, false);
        using Fn = uint8_t (*)(FiDeviceObject*, const char*, uint64_t);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kSetFileTime]);
        return fn ? fn(guard.local_device(), path, filetime) : 0u;
    }

    // Slot 35 (+0x118): uint64_t FindFileBeginEx(this, const char* path, void* outData, void* filter)
    static uint64_t slot_find_file_begin_ex(FiDeviceObject* /*self*/,
                                            const char* path_in,
                                            void* out_data,
                                            void* filter) {
        SlotGuard guard;
        if (!guard.valid()) {
            return ~uint64_t{0u};
        }
        std::string resolved;
        const char* path = translate_path(guard.state(), path_in, resolved, false);
        using Fn = uint64_t (*)(FiDeviceObject*, const char*, void*, void*);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kFindFileBeginEx]);
        return fn ? fn(guard.local_device(), path, out_data, filter) : ~uint64_t{0u};
    }

    // Slot 36 (+0x120): uint64_t FindFileBegin(this, const char* path, void* outData)
    static uint64_t slot_find_file_begin(FiDeviceObject* /*self*/,
                                         const char* path_in,
                                         void* out_data) {
        SlotGuard guard;
        if (!guard.valid()) {
            return ~uint64_t{0u};
        }
        std::string resolved;
        const char* path = translate_path(guard.state(), path_in, resolved, false);
        using Fn = uint64_t (*)(FiDeviceObject*, const char*, void*);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kFindFileBegin]);
        return fn ? fn(guard.local_device(), path, out_data) : ~uint64_t{0u};
    }

    // Slot 40 (+0x140): const char* FixRelativeName(this, char* dest, int destSize, const char* src)
    static const char* slot_fix_relative_name(FiDeviceObject* /*self*/,
                                              char* dest,
                                              int32_t dest_size,
                                              const char* src) {
        SlotGuard guard;
        if (!guard.valid()) {
            return dest;
        }
        std::string resolved;
        bool rewritten = false;
        const char* path = translate_path(guard.state(), src, resolved, false, &rewritten);
        if (rewritten && dest != nullptr && dest_size > 0 && path != nullptr) {
            const std::size_t cap = static_cast<std::size_t>(dest_size - 1);
            const std::size_t len = std::min(std::strlen(path), cap);
            std::memmove(dest, path, len);
            dest[len] = '\0';
            return dest;
        }
        using Fn = const char* (*)(FiDeviceObject*, char*, int32_t, const char*);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kFixRelativeName]);
        return fn ? fn(guard.local_device(), dest, dest_size, path) : dest;
    }

    // Slot 45 (+0x168): uint32_t GetAttributes(this, const char* filename)
    static uint32_t slot_get_attributes(FiDeviceObject* /*self*/, const char* filename) {
        SlotGuard guard;
        if (!guard.valid()) {
            return 0xFFFFFFFFu;
        }
        std::string resolved;
        const char* path = translate_path(guard.state(), filename, resolved, false);
        using Fn = uint32_t (*)(FiDeviceObject*, const char*);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kGetAttributes]);
        return fn ? fn(guard.local_device(), path) : 0xFFFFFFFFu;
    }

    // Slot 46 (+0x170): bool SetAttributes(this, const char* filename, uint32_t attrs)
    static uint8_t slot_set_attributes(FiDeviceObject* /*self*/,
                                       const char* filename,
                                       uint32_t attrs) {
        SlotGuard guard;
        if (!guard.valid()) {
            return 0u;
        }
        std::string resolved;
        const char* path = translate_path(guard.state(), filename, resolved, false);
        using Fn = uint8_t (*)(FiDeviceObject*, const char*, uint32_t);
        auto fn = reinterpret_cast<Fn>(guard.state()->orig_vtable[fi_slot::kSetAttributes]);
        return fn ? fn(guard.local_device(), path, attrs) : 0u;
    }

    // Slot 62 (+0x1F0): const char* GetDebugName(this)
    static const char* slot_get_debug_name(FiDeviceObject* /*self*/) noexcept {
        return "ViseVfs";
    }

    FiDeviceObject device_{};
    std::array<std::array<void*, kFiDeviceVtableSlotCount>, 2u> vtable_buffers_{};
    std::size_t vtable_index_ = 0u;
    mutable std::mutex instance_mutex_;
    std::shared_ptr<BindingState> active_state_;
    std::shared_ptr<BindingState> draining_state_;
    std::atomic<bool> bound_{false};
    std::atomic<bool> draining_{false};
};

} // namespace vise_vfs

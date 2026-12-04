#pragma once

#include <vise.h>

#include <array>
#include <cstddef>

namespace vise::offline {

// One host thread owns this core and its plugin sessions. The host keeps the
// core alive until all its sessions have been destroyed.
class Core {
public:
    static constexpr std::size_t tick_capacity = 16;
    using LogSink = void (*)(void*, vise_log_level_t, vise_str_view_t) noexcept;

    explicit Core(LogSink sink = nullptr, void* log_context = nullptr) noexcept;
    Core(const Core&) = delete;
    Core& operator=(const Core&) = delete;

    // Each dispatch uses the registration order at its start. Removals take
    // effect immediately, and new registrations begin on the next dispatch.
    vise_status_t dispatch(double dt_seconds) noexcept;

    class Plugin {
    public:
        explicit Plugin(Core& core) noexcept;
        ~Plugin();
        Plugin(const Plugin&) = delete;
        Plugin& operator=(const Plugin&) = delete;

        // Entry and the metadata views belong to the caller's loaded module.
        // Keep the session and its module alive until dispatch returns.
        vise_status_t start(vise_plugin_entry_fn entry,
                            vise_plugin_shutdown_fn shutdown = nullptr) noexcept;
        // A stop from the session's own tick finishes after that callback returns.
        void stop() noexcept;
        const vise_plugin_info_v1* info() const noexcept;

    private:
        friend class Core;
        enum class State { stopped, starting, running, stop_requested, stopping };

        void finish(vise_plugin_shutdown_fn shutdown) noexcept;

        static void VISE_CALL log(void*, vise_log_level_t, vise_str_view_t) noexcept;
        static vise_status_t VISE_CALL register_tick(void*, vise_tick_fn, void*,
                                                       vise_handle_t*) noexcept;
        static vise_status_t VISE_CALL unregister_tick(void*, vise_handle_t) noexcept;
        static vise_status_t VISE_CALL query(void*, vise_str_view_t, int32_t*) noexcept;
        static vise_status_t VISE_CALL register_ui(void*, vise_str_view_t, vise_ui_fn,
                                                     void*, vise_handle_t*) noexcept;
        static vise_status_t VISE_CALL unregister_ui(void*, vise_handle_t) noexcept;

        Core& core_;
        const vise_host_api_v1 api_;
        vise_plugin_info_v1 info_{};
        vise_plugin_shutdown_fn shutdown_ = nullptr;
        State state_ = State::stopped;
    };

private:
    struct Slot {
        Plugin* owner = nullptr;
        vise_tick_fn callback = nullptr;
        void* user = nullptr;
        uint32_t generation = 0;
    };

    Slot* find(vise_handle_t handle) noexcept;
    void erase(Slot& slot) noexcept;
    void clear(Plugin& owner) noexcept;
    vise_status_t add(Plugin& owner, vise_tick_fn callback, void* user,
                      vise_handle_t& handle) noexcept;

    std::array<Slot, tick_capacity> slots_{};
    std::array<vise_handle_t, tick_capacity> order_{};
    std::size_t count_ = 0;
    LogSink sink_;
    void* log_context_;
    bool lifecycle_active_ = false;
    bool dispatching_ = false;
    Plugin* active_callback_owner_ = nullptr;
};

} // namespace vise::offline

#include <vise.hpp>

#include "game_features.hpp"
#include "logger.hpp"
#include "menu_app.hpp"
#include "native_invoker.hpp"

#include <Windows.h>

#include <mutex>

namespace {

std::mutex g_lifecycle_mutex;
const vise_host_api_v1* g_host = nullptr;
vise_handle_t g_tick_handle{0u, 0u};
bool g_ui_started = false;
bool g_logger_started = false;

void VISE_CALL on_tick(void* /*user*/, double dt_seconds) {
    native_invoker::on_script_tick(dt_seconds);
}

HINSTANCE current_module_instance() noexcept {
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&current_module_instance), &module)) {
        return nullptr;
    }
    return module;
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info) {
    std::lock_guard lock(g_lifecycle_mutex);

    vise::Host api(host);
    if (const auto checked = api.check(); checked != VISE_OK) {
        return checked;
    }

    if (const auto filled = vise::fill_info(
            info, "gta6master", "1.0.0-vise", "oakboat / gta6master contributors (VISE port)");
        filled != VISE_OK) {
        return filled;
    }

    if (!api.has_capability("script_tick")) {
        api.log(VISE_LOG_ERROR, "gta6master requires the VISE 'script_tick' capability");
        return VISE_ERR_NOT_SUPPORTED;
    }

    const bool has_natives = api.has_natives();
    if (has_natives) {
        gta6master_log::initialize();
        g_logger_started = true;
        gta6master_log::write("gta6master VISE .asi plugin initializing (PID " +
            std::to_string(GetCurrentProcessId()) + ").");
    }

    native_invoker::attach_host(host);

    vise_handle_t tick{0u, 0u};
    const auto tick_status = api.register_tick(&on_tick, nullptr, &tick);
    if (tick_status != VISE_OK) {
        native_invoker::detach_host();
        if (g_logger_started) {
            gta6master_log::shutdown();
            g_logger_started = false;
        }
        return tick_status;
    }

    g_host = host;
    g_tick_handle = tick;

    if (has_natives) {
        g_ui_started = gta6master_app::start(current_module_instance());
        api.log(VISE_LOG_INFO, g_ui_started
            ? "gta6master loaded: VISE ABI 1.1 native bridge and overlay window started"
            : "gta6master loaded: VISE ABI 1.1 native bridge ready (overlay start deferred/failed)");
    } else {
        g_ui_started = false;
        api.log(VISE_LOG_INFO, "gta6master loaded in offline mode (natives unavailable; overlay suppressed)");
    }

    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host) {
    std::lock_guard lock(g_lifecycle_mutex);

    if (g_ui_started) {
        gta6master_app::stop();
        g_ui_started = false;
    }

    if (native_invoker::ready()) {
        if (!game_features::shutdown()) {
            gta6master_log::write("Timed out restoring temporary trainer settings before unload.");
        }
    }

    const auto* active_host = host ? host : g_host;
    if (active_host && vise_handle_valid(g_tick_handle)) {
        (void)vise::Host(active_host).unregister_tick(g_tick_handle);
        g_tick_handle = {0u, 0u};
    }

    native_invoker::detach_host();

    if (g_logger_started) {
        gta6master_log::write("gta6master VISE .asi plugin stopped.");
        gta6master_log::shutdown();
        g_logger_started = false;
    }

    if (active_host) {
        vise::Host(active_host).log(VISE_LOG_INFO, "gta6master unloaded cleanly");
    }
    g_host = nullptr;
}

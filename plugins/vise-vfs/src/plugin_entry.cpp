#include "fidevice_hook.hpp"
#include "vfs_config.hpp"
#include "vfs_index.hpp"

#include <vise.hpp>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <Windows.h>
#endif

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_set>

namespace {

// Optional vise-menu.asi C11 extension ABI v1.0 (matches sdk/examples/custom_menu_plugin.cpp)
constexpr uint16_t kMenuExtAbiMajor = 1u;

using vise_menu_ext_handle_t = uint64_t;
using vise_menu_action_fn = void (VISE_CALL *)(void* user);
using vise_menu_toggle_fn = void (VISE_CALL *)(void* user, int32_t enabled);

struct vise_menu_ext_v1 {
    uint32_t size;
    uint16_t abi_major;
    uint16_t abi_minor;

    vise_status_t (VISE_CALL *register_submenu)(
        const char* page_id,
        const char* title,
        const char* description,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *unregister_submenu)(
        vise_menu_ext_handle_t handle);

    vise_status_t (VISE_CALL *register_action)(
        const char* page_id,
        const char* label,
        const char* description,
        vise_menu_action_fn fn,
        void* user,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *register_toggle)(
        const char* page_id,
        const char* label,
        const char* description,
        int32_t initial_value,
        vise_menu_toggle_fn fn,
        void* user,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *unregister_item)(
        vise_menu_ext_handle_t handle);

    vise_status_t (VISE_CALL *set_toggle_state)(
        vise_menu_ext_handle_t handle,
        int32_t enabled);
};

using vise_menu_get_ext_v1_fn = const vise_menu_ext_v1* (VISE_CALL *)(void);

bool menu_ext_compatible(const vise_menu_ext_v1* ext) noexcept {
    return ext != nullptr &&
           ext->size >= sizeof(vise_menu_ext_v1) &&
           ext->abi_major == kMenuExtAbiMajor;
}

constexpr const char* kMenuPageId = "vise_vfs";

struct VfsRuntime {
    const vise_host_api_v1* host = nullptr;
    vise_handle_t tick_handle{};
    std::filesystem::path plugin_dir;
    std::filesystem::path base_dir;
    std::filesystem::path mods_dir;
    vise_vfs::VfsConfig config{};
    vise_vfs::VfsIndex index{};
    vise_vfs::FiDeviceHook hook{};

    std::atomic<bool> verbose_log{false};
    std::atomic<bool> log_first_hits{true};
    std::atomic<bool> rescan_requested{false};
    std::atomic<bool> status_dump_requested{false};
    std::atomic<uint64_t> tick_counter{0u};
    bool hook_permanently_failed = false;

    std::mutex logged_hits_mutex{};
    std::unordered_set<std::string> logged_first_hits{};

    // Optional vise-menu extension handles
    const vise_menu_ext_v1* menu_ext = nullptr;
    vise_menu_ext_handle_t submenu_handle = 0u;
    vise_menu_ext_handle_t enable_toggle_handle = 0u;
    vise_menu_ext_handle_t rescan_action_handle = 0u;
    vise_menu_ext_handle_t verbose_toggle_handle = 0u;
    vise_menu_ext_handle_t status_action_handle = 0u;
};

std::unique_ptr<VfsRuntime> g_rt;

void log_msg(const vise_host_api_v1* host, vise_log_level_t level, const std::string& msg) noexcept {
    if (host == nullptr) {
        return;
    }
    try {
        vise::Host(host).log(level, msg);
    } catch (...) {
    }
}

void on_redirect_hit(const char* vfs_path, const char* local_path, void* user) {
    auto* rt = static_cast<VfsRuntime*>(user);
    if (rt == nullptr || rt->host == nullptr || vfs_path == nullptr || local_path == nullptr) {
        return;
    }
    const bool verbose = rt->verbose_log.load(std::memory_order_relaxed);
    const bool first_only = rt->log_first_hits.load(std::memory_order_relaxed);
    if (!verbose && !first_only) {
        return;
    }

    if (!verbose) {
        std::lock_guard lock(rt->logged_hits_mutex);
        if (rt->logged_first_hits.size() >= 512u ||
            !rt->logged_first_hits.emplace(vfs_path).second) {
            return;
        }
    }

    std::string line = "[vise-vfs] redirect ";
    line.append(vfs_path);
    line.append(" -> ");
    line.append(local_path);
    log_msg(rt->host, VISE_LOG_INFO, line);
}

void format_scan_summary(VfsRuntime& rt, const vise_vfs::ScanStats& st, const char* reason) {
    const auto u8_root = rt.mods_dir.u8string();
    const std::string root_str(reinterpret_cast<const char*>(u8_root.data()), u8_root.size());

    if (!st.root_exists) {
        log_msg(rt.host, VISE_LOG_INFO,
                "[vise-vfs] " + std::string(reason) + ": mods folder not present at '" +
                root_str + "' (create mods/<mount>/<path>, e.g. mods/common/data/...)");
        return;
    }

    std::string mounts_str;
    for (std::size_t i = 0u; i < st.mounts.size(); ++i) {
        if (i > 0u) {
            mounts_str.append(", ");
        }
        mounts_str.append(st.mounts[i]);
        mounts_str.append(":/");
    }
    if (mounts_str.empty()) {
        mounts_str = "none";
    }

    char buf[512];
    std::snprintf(buf, sizeof(buf),
                  "[vise-vfs] %s: %zu loose override(s) across %zu mount(s) [%s] (%llu KB)",
                  reason,
                  st.file_count,
                  st.mount_count,
                  mounts_str.c_str(),
                  static_cast<unsigned long long>(st.total_bytes / 1024u));
    log_msg(rt.host, VISE_LOG_INFO, buf);

    if (st.skipped_long_paths > 0u) {
        char warn[256];
        std::snprintf(warn, sizeof(warn),
                      "[vise-vfs] skipped %zu file(s) exceeding RAGE local path limit (%zu bytes)",
                      st.skipped_long_paths, vise_vfs::kRageLocalMaxPathBytes);
        log_msg(rt.host, VISE_LOG_WARN, warn);
    }
    if (st.skipped_symlinks > 0u) {
        char warn[192];
        std::snprintf(warn, sizeof(warn),
                      "[vise-vfs] skipped %zu symlink(s) in mods/ for safety",
                      st.skipped_symlinks);
        log_msg(rt.host, VISE_LOG_WARN, warn);
    }
}

void log_status_snapshot(VfsRuntime& rt) {
    const auto st = rt.index.stats();
    const auto cnt = rt.index.counters();
    char buf[512];
    std::snprintf(buf, sizeof(buf),
                  "[vise-vfs] status: hook=%s enabled=%s files=%zu mounts=%zu lookups=%llu hits=%llu rewrites=%llu",
                  rt.hook.installed() ? "active" : "inactive",
                  rt.index.enabled() ? "on" : "off",
                  st.file_count,
                  st.mount_count,
                  static_cast<unsigned long long>(cnt.lookups_total),
                  static_cast<unsigned long long>(cnt.redirect_hits),
                  static_cast<unsigned long long>(cnt.device_calls_rewritten));
    log_msg(rt.host, VISE_LOG_INFO, buf);
}

#ifdef _WIN32
std::filesystem::path current_module_dir() {
    HMODULE mod = nullptr;
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&current_module_dir),
            &mod) || mod == nullptr) {
        return std::filesystem::current_path();
    }
    wchar_t path_buf[MAX_PATH * 4u]{};
    const DWORD len = GetModuleFileNameW(mod, path_buf, static_cast<DWORD>(std::size(path_buf)));
    if (len == 0u || len >= std::size(path_buf)) {
        return std::filesystem::current_path();
    }
    return std::filesystem::path(path_buf).parent_path();
}
#else
std::filesystem::path current_module_dir() {
    return std::filesystem::current_path();
}
#endif

std::filesystem::path resolve_base_dir(const std::filesystem::path& plugin_dir) {
    const auto leaf = plugin_dir.filename().string();
    std::string lower = vise_vfs::detail::to_lower_ascii(leaf);
    if (lower == "plugins" && plugin_dir.has_parent_path()) {
        return plugin_dir.parent_path();
    }
    return plugin_dir;
}

void VISE_CALL menu_on_toggle_enabled(void* user, int32_t enabled) {
    auto* rt = static_cast<VfsRuntime*>(user);
    if (rt == nullptr) {
        return;
    }
    const bool on = (enabled != 0);
    rt->index.set_enabled(on);
    log_msg(rt->host, VISE_LOG_INFO,
            std::string("[vise-vfs] loose-file redirection ") + (on ? "ENABLED" : "DISABLED"));
}

void VISE_CALL menu_on_rescan(void* user) {
    auto* rt = static_cast<VfsRuntime*>(user);
    if (rt != nullptr) {
        rt->rescan_requested.store(true, std::memory_order_release);
    }
}

void VISE_CALL menu_on_toggle_verbose(void* user, int32_t enabled) {
    auto* rt = static_cast<VfsRuntime*>(user);
    if (rt == nullptr) {
        return;
    }
    const bool on = (enabled != 0);
    rt->verbose_log.store(on, std::memory_order_release);
    log_msg(rt->host, VISE_LOG_INFO,
            std::string("[vise-vfs] verbose redirect logging ") + (on ? "ON" : "OFF"));
}

void VISE_CALL menu_on_dump_status(void* user) {
    auto* rt = static_cast<VfsRuntime*>(user);
    if (rt != nullptr) {
        rt->status_dump_requested.store(true, std::memory_order_release);
    }
}

void try_attach_vise_menu(VfsRuntime& rt) {
    if (rt.menu_ext != nullptr) {
        return;
    }
#ifdef _WIN32
    HMODULE menu_mod = GetModuleHandleW(L"vise-menu.asi");
    if (menu_mod == nullptr) {
        return;
    }
    auto getter = reinterpret_cast<vise_menu_get_ext_v1_fn>(
        GetProcAddress(menu_mod, "vise_menu_get_ext_v1"));
    if (getter == nullptr) {
        return;
    }
    const vise_menu_ext_v1* ext = getter();
    if (!menu_ext_compatible(ext)) {
        return;
    }

    if (ext->register_submenu(
            kMenuPageId,
            "VFS Loose-File Loader (mods/)",
            "Redirect RAGE virtual paths (common:/, platform:/, g:/) to loose files in mods/.",
            &rt.submenu_handle) != VISE_OK) {
        return;
    }

    (void)ext->register_toggle(
        kMenuPageId,
        "Enable Loose-File Redirection",
        "Toggle live mods/ loose-file overrides on or off without restarting.",
        rt.index.enabled() ? 1 : 0,
        &menu_on_toggle_enabled,
        &rt,
        &rt.enable_toggle_handle);

    (void)ext->register_action(
        kMenuPageId,
        "Rescan mods/ Folder",
        "Hot-reload the mods/ override index to pick up newly added or removed files.",
        &menu_on_rescan,
        &rt,
        &rt.rescan_action_handle);

    (void)ext->register_toggle(
        kMenuPageId,
        "Verbose Redirect Logging",
        "Log every redirected VFS file open to vise.log for mod debugging.",
        rt.verbose_log.load(std::memory_order_relaxed) ? 1 : 0,
        &menu_on_toggle_verbose,
        &rt,
        &rt.verbose_toggle_handle);

    (void)ext->register_action(
        kMenuPageId,
        "Log VFS Status & Hit Stats",
        "Write active mount count, override count, and redirect hit counters to vise.log.",
        &menu_on_dump_status,
        &rt,
        &rt.status_action_handle);

    rt.menu_ext = ext;
    log_msg(rt.host, VISE_LOG_INFO, "[vise-vfs] registered submenu inside vise-menu Extensions");
#else
    (void)rt;
#endif
}

void detach_vise_menu(VfsRuntime& rt) noexcept {
    if (rt.menu_ext == nullptr) {
        return;
    }
    try {
        if (rt.enable_toggle_handle != 0u) {
            (void)rt.menu_ext->unregister_item(rt.enable_toggle_handle);
        }
        if (rt.rescan_action_handle != 0u) {
            (void)rt.menu_ext->unregister_item(rt.rescan_action_handle);
        }
        if (rt.verbose_toggle_handle != 0u) {
            (void)rt.menu_ext->unregister_item(rt.verbose_toggle_handle);
        }
        if (rt.status_action_handle != 0u) {
            (void)rt.menu_ext->unregister_item(rt.status_action_handle);
        }
        if (rt.submenu_handle != 0u) {
            (void)rt.menu_ext->unregister_submenu(rt.submenu_handle);
        }
    } catch (...) {
    }
    rt.enable_toggle_handle = 0u;
    rt.rescan_action_handle = 0u;
    rt.verbose_toggle_handle = 0u;
    rt.status_action_handle = 0u;
    rt.submenu_handle = 0u;
    rt.menu_ext = nullptr;
}

void try_install_hook(VfsRuntime& rt, bool is_init) {
    if (rt.hook.installed() || rt.hook_permanently_failed) {
        return;
    }
    std::string detail;
    const auto res = rt.hook.install(&rt.index, &on_redirect_hit, &rt, &detail);
    if (res == vise_vfs::HookInstallResult::Installed) {
        log_msg(rt.host, VISE_LOG_INFO, "[vise-vfs] " + detail);
    } else if (res == vise_vfs::HookInstallResult::PrologueMismatch ||
               res == vise_vfs::HookInstallResult::ProtectFailed ||
               res == vise_vfs::HookInstallResult::UnsupportedPlatform) {
        rt.hook_permanently_failed = true;
        log_msg(rt.host, VISE_LOG_WARN,
                std::string("[vise-vfs] hook inactive (") +
                vise_vfs::hook_result_name(res) + "): " + detail);
    } else if (is_init) {
        log_msg(rt.host, VISE_LOG_INFO,
                std::string("[vise-vfs] deferring fiDevice hook (") +
                vise_vfs::hook_result_name(res) + "); will attach when 1.0.2.1 initializes");
    }
}

void VISE_CALL on_tick(void* user, double /*dt_seconds*/) {
    auto* rt = static_cast<VfsRuntime*>(user);
    if (rt == nullptr) {
        return;
    }
    const uint64_t tick = rt->tick_counter.fetch_add(1u, std::memory_order_relaxed) + 1u;

    // Retry deferred hook attachment early during boot (every 30 ticks for first 600 ticks)
    if (!rt->hook.installed() && !rt->hook_permanently_failed &&
        tick <= 600u && (tick % 30u) == 0u) {
        try_install_hook(*rt, false);
    }

    // Retry vise-menu extension registration if vise-vfs loaded before vise-menu
    if (rt->menu_ext == nullptr && tick <= 300u && (tick % 30u) == 0u) {
        try_attach_vise_menu(*rt);
    }

    if (rt->rescan_requested.exchange(false, std::memory_order_acq_rel)) {
        {
            std::lock_guard lock(rt->logged_hits_mutex);
            rt->logged_first_hits.clear();
        }
        const auto st = rt->index.scan(
            rt->mods_dir, rt->config.max_files, rt->config.allow_rpf_overrides);
        format_scan_summary(*rt, st, "hot-rescan");
    }

    if (rt->status_dump_requested.exchange(false, std::memory_order_acq_rel)) {
        log_status_snapshot(*rt);
    }
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info) {
    try {
        vise::Host api(host);
        if (const auto st = api.check(); st != VISE_OK) {
            return st;
        }
        if (const auto st = vise::fill_info(info, "vise-vfs", "0.1.0", "VISE"); st != VISE_OK) {
            return st;
        }

        auto rt = std::make_unique<VfsRuntime>();
        rt->host = host;
        rt->plugin_dir = current_module_dir();
        rt->base_dir = resolve_base_dir(rt->plugin_dir);

        // Load optional vise-vfs.ini from base_dir or plugin_dir
        bool found_cfg = false;
        rt->config = vise_vfs::load_config_file(rt->base_dir / "vise-vfs.ini", &found_cfg);
        if (!found_cfg) {
            rt->config = vise_vfs::load_config_file(rt->plugin_dir / "vise-vfs.ini", &found_cfg);
        }

        std::filesystem::path mods_rel(rt->config.mods_dir);
        rt->mods_dir = mods_rel.is_absolute() ? mods_rel : (rt->base_dir / mods_rel);

        rt->index.set_enabled(rt->config.enabled);
        rt->verbose_log.store(rt->config.log_redirects, std::memory_order_relaxed);
        rt->log_first_hits.store(rt->config.log_first_hits, std::memory_order_relaxed);

        const auto scan_stats = rt->index.scan(
            rt->mods_dir, rt->config.max_files, rt->config.allow_rpf_overrides);
        format_scan_summary(*rt, scan_stats, "initial scan");

        try_install_hook(*rt, true);
        try_attach_vise_menu(*rt);

        const auto tick_status = api.register_tick(&on_tick, rt.get(), &rt->tick_handle);
        if (tick_status != VISE_OK) {
            detach_vise_menu(*rt);
            rt->hook.uninstall();
            return tick_status;
        }

        g_rt = std::move(rt);
        return VISE_OK;
    } catch (...) {
        return VISE_ERR_INTERNAL;
    }
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host) {
    try {
        if (!g_rt) {
            return;
        }
        auto rt = std::move(g_rt);

        detach_vise_menu(*rt);

        const vise_host_api_v1* active_host = host != nullptr ? host : rt->host;
        if (active_host != nullptr && vise_handle_valid(rt->tick_handle)) {
            vise::Host(active_host).unregister_tick(rt->tick_handle);
            rt->tick_handle = {};
        }

        if (rt->hook.installed()) {
            log_status_snapshot(*rt);
            rt->hook.uninstall();
        }
        log_msg(active_host, VISE_LOG_INFO, "[vise-vfs] unloaded cleanly");
    } catch (...) {
    }
}

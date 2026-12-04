#include <vise/core_runtime.h>
#include <vise/offline_core.hpp>
#include <vise/process_scanner.hpp>
#include <vise/profile.hpp>

#include <offline_plugin_manager.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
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

namespace {

HMODULE g_core_module = nullptr;

std::atomic<int32_t> g_state{VISE_CORE_STOPPED};
std::atomic<uint32_t> g_loaded_plugins{0u};
std::atomic<uint32_t> g_failed_plugins{0u};
std::atomic<uint64_t> g_matched_image_base{0u};

std::string path_to_utf8(const std::filesystem::path& path)
{
    const auto utf8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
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

bool has_json_extension(const std::filesystem::path& path)
{
    const auto ext = path.extension().u8string();
    if (ext.size() != 5u)
        return false;

    const auto to_ascii_lower = [](char8_t ch) noexcept -> char8_t {
        if (ch >= u8'A' && ch <= u8'Z')
            return static_cast<char8_t>(ch - u8'A' + u8'a');
        return ch;
    };

    return ext[0] == u8'.' &&
           to_ascii_lower(ext[1]) == u8'j' &&
           to_ascii_lower(ext[2]) == u8's' &&
           to_ascii_lower(ext[3]) == u8'o' &&
           to_ascii_lower(ext[4]) == u8'n';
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

        std::vector<vise::core::Profile> profiles = load_profiles(root_path / L"profiles");

        g_loaded_plugins.store(0u, std::memory_order_relaxed);
        g_failed_plugins.store(0u, std::memory_order_relaxed);
        g_matched_image_base.store(0u, std::memory_order_relaxed);
        g_state.store(VISE_CORE_WAITING_FOR_IMAGE, std::memory_order_release);

        {
            std::lock_guard<std::mutex> wait_lock(wait_mutex_);
            stop_requested_ = false;
        }

        try {
            worker_ = std::thread(&CoreRuntime::worker_main, this, root_path, std::move(profiles));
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

    static void plugin_log_sink(void* context,
                                vise_log_level_t level,
                                vise_str_view_t message) noexcept
    {
        if (!context)
            return;
        try {
            auto* self = static_cast<CoreRuntime*>(context);
            std::string_view view;
            if (message.data != nullptr && message.len > 0u)
                view = std::string_view(message.data, message.len);
            self->log(level, view);
        } catch (...) {
        }
    }

    std::vector<vise::core::Profile> load_profiles(const std::filesystem::path& profiles_dir)
    {
        std::vector<vise::core::Profile> loaded;

        std::error_code ec;
        std::filesystem::directory_iterator it(profiles_dir, ec);
        if (ec) {
            log(VISE_LOG_WARN,
                "profiles directory unavailable: '" + path_to_utf8(profiles_dir) + "'");
            return loaded;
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

        for (const auto& candidate : candidates) {
            auto result = vise::core::load_profile_file(candidate.path);
            const std::string filename = path_to_utf8(candidate.path.filename());
            if (result.error == vise::core::ProfileError::none) {
                log(VISE_LOG_INFO,
                    "loaded profile build='" + result.profile.build +
                        "' executable='" + result.profile.executable +
                        "' image_size=" + std::to_string(result.profile.pe_image_size) +
                        " coff_timestamp=" + format_hex_u32(result.profile.coff_timestamp) +
                        " from '" + filename + "'");
                loaded.push_back(std::move(result.profile));
            } else {
                log(VISE_LOG_WARN,
                    "failed to load profile '" + filename + "': " + result.message);
            }
        }

        if (loaded.empty()) {
            log(VISE_LOG_WARN,
                "no valid profiles loaded from '" + path_to_utf8(profiles_dir) + "'");
        }

        return loaded;
    }

    void worker_main(std::filesystem::path root_path,
                     std::vector<vise::core::Profile> profiles)
    {
        try {
            std::optional<vise::core::MappedImageMatch> match;
            const vise::core::Profile* matched_profile = nullptr;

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
                if (wait_cv_.wait_for(lock, std::chrono::milliseconds(25),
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

            vise::offline::Core core(&CoreRuntime::plugin_log_sink, this, false);
            vise::offline::PluginManager manager(core);

            const std::filesystem::path plugins_dir = root_path / L"plugins";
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

            const auto loaded_count = static_cast<uint32_t>(
                std::min<std::size_t>(report.loaded, std::numeric_limits<uint32_t>::max()));
            const auto failed_count = static_cast<uint32_t>(
                std::min<std::size_t>(report.failures.size(),
                                      std::numeric_limits<uint32_t>::max()));

            g_loaded_plugins.store(loaded_count, std::memory_order_relaxed);
            g_failed_plugins.store(failed_count, std::memory_order_relaxed);
            g_matched_image_base.store(matched_base, std::memory_order_relaxed);
            g_state.store(VISE_CORE_ACTIVE, std::memory_order_release);

            {
                std::unique_lock<std::mutex> lock(wait_mutex_);
                wait_cv_.wait(lock, [this]() { return stop_requested_; });
            }

            log(VISE_LOG_INFO, "unloading plugins");
            manager.unload_all();
            log(VISE_LOG_INFO, "vise_core worker stopped");
        } catch (...) {
            log(VISE_LOG_ERROR, "unexpected exception in vise_core worker thread");
            g_state.store(VISE_CORE_FAILED, std::memory_order_release);
        }
    }

    std::mutex lifecycle_mutex_;
    std::mutex log_mutex_;
    std::ofstream log_stream_;
    std::mutex wait_mutex_;
    std::condition_variable wait_cv_;
    bool active_ = false;
    bool stop_requested_ = false;
    std::thread worker_;
};

CoreRuntime& runtime()
{
    static CoreRuntime instance;
    return instance;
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
    if (!out_status || out_status->size < sizeof(vise_core_status_info_t))
        return 0;

    const int32_t current_state = g_state.load(std::memory_order_acquire);
    out_status->size = static_cast<uint32_t>(sizeof(vise_core_status_info_t));
    out_status->state = current_state;
    out_status->loaded_plugins = g_loaded_plugins.load(std::memory_order_relaxed);
    out_status->failed_plugins = g_failed_plugins.load(std::memory_order_relaxed);
    out_status->matched_image_base = g_matched_image_base.load(std::memory_order_relaxed);
    return 1;
}

} // extern "C"

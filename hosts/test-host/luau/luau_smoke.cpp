#include <vise/offline_core.hpp>
#include <vise.hpp>
#include <vise_luau.h>

#include "../../offline_plugin.hpp"
#include "luau_fixture.hpp"
#include "tick_source.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>

namespace {

using vise::offline::Core;

struct Logs {
    std::array<char, 128> last_info{};
    std::size_t info_size = 0;
    unsigned info_count = 0;
    unsigned reload_failures = 0;
    unsigned tick_failures = 0;
    unsigned execution_limits = 0;
    unsigned memory_limits = 0;

    std::string_view last() const noexcept
    {
        return {last_info.data(), info_size};
    }

    static void write(void* ctx, vise_log_level_t level, vise_str_view_t message) noexcept
    {
        auto& logs = *static_cast<Logs*>(ctx);
        const auto text = vise::view(message);
        if (level == VISE_LOG_INFO) {
            logs.info_size = std::min(text.size(), logs.last_info.size());
            std::copy_n(text.data(), logs.info_size, logs.last_info.data());
            ++logs.info_count;
        } else if (text.starts_with("Luau reload rejected")) {
            ++logs.reload_failures;
        } else if (text.starts_with("Luau tick failed")) {
            ++logs.tick_failures;
        } else if (text.find("execution budget exceeded") != std::string_view::npos) {
            ++logs.execution_limits;
        } else if (text.find("memory budget exceeded") != std::string_view::npos) {
            ++logs.memory_limits;
        }
        std::fwrite(text.data(), 1, text.size(), stdout);
        std::fputc('\n', stdout);
    }
};

struct Host {
    Logs logs;
    OfflineModule module{luau_fixture};
    Core core{Logs::write, &logs};
    Core::Plugin plugin{core};
    vise_plugin_entry_fn init = module.symbol<vise_plugin_entry_fn>("vise_plugin_init");
    vise_plugin_shutdown_fn shutdown =
        module.symbol<vise_plugin_shutdown_fn>("vise_plugin_shutdown");
    vise_luau_queue_source_fn queue_source =
        module.symbol<vise_luau_queue_source_fn>("vise_luau_queue_source");

    vise_luau_watch_directory_fn watch_directory =
        module.symbol<vise_luau_watch_directory_fn>("vise_luau_watch_directory");

    bool start()
    {
        if (!module.loaded()) {
            const auto diagnostic = vise::offline::make_load_error(module);
            std::fprintf(stderr, "%s\n", diagnostic.message.c_str());
            return false;
        }
        if (!init) {
            const auto diagnostic =
                vise::offline::make_missing_export_error(module, "vise_plugin_init");
            std::fprintf(stderr, "%s\n", diagnostic.message.c_str());
            return false;
        }
        if (!shutdown) {
            const auto diagnostic =
                vise::offline::make_missing_export_error(module, "vise_plugin_shutdown");
            std::fprintf(stderr, "%s\n", diagnostic.message.c_str());
            return false;
        }
        if (!queue_source) {
            const auto diagnostic =
                vise::offline::make_missing_export_error(module, "vise_luau_queue_source");
            std::fprintf(stderr, "%s\n", diagnostic.message.c_str());
            return false;
        }
        if (plugin.start(init, shutdown) != VISE_OK) {
            const auto diagnostic =
                vise::offline::make_start_error(module, plugin.start_diagnostic());
            std::fprintf(stderr, "%s\n", diagnostic.message.c_str());
            return false;
        }
        return true;
    }

    vise_status_t queue(std::string_view source)
    {
        return queue_source(vise::view(source));
    }
};

#define CHECK(condition) do { \
    if (!(condition)) { \
        std::fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #condition); \
        return false; \
    } \
} while (false)

bool reload()
{
    Host host;
    CHECK(host.start());
    auto& logs = host.logs;
    CHECK(host.queue(sample_source) == VISE_OK);
    CHECK(logs.info_count == 0);
    CHECK(host.core.dispatch(0.25) == VISE_OK && logs.last() == "offline Luau tick 1 at 0.25");

    CHECK(host.queue("vise.on_tick(function(") == VISE_OK);
    CHECK(logs.reload_failures == 0 && logs.info_count == 1);
    CHECK(host.core.dispatch(0.5) == VISE_OK && logs.last() == "offline Luau tick 2 at 0.5");
    CHECK(logs.reload_failures == 1 && logs.info_count == 2);

    CHECK(host.queue(R"(
        vise.log("discard this init log")
        vise.on_tick(function() vise.log("abandoned callback") end)
        local missing
        missing()
    )") == VISE_OK);
    CHECK(host.core.dispatch(0.5) == VISE_OK && logs.last() == "offline Luau tick 3 at 0.5");
    CHECK(logs.reload_failures == 2 && logs.info_count == 3);

    CHECK(host.queue(R"(
        if os or io or loadfile or dofile or require or debug then
            local unexpected_library
            unexpected_library()
        end
        vise.log("replacement initialized")
        vise.on_tick(function()
            vise.log("replacement callback")
            local missing
            missing()
        end)
    )") == VISE_OK);
    CHECK(host.core.dispatch(0.5) == VISE_OK && logs.last() == "replacement callback");
    CHECK(logs.tick_failures == 1 && logs.info_count == 5);
    CHECK(host.core.dispatch(0.5) == VISE_OK && logs.tick_failures == 1 && logs.info_count == 5);

    CHECK(host.queue(sample_source) == VISE_OK);
    CHECK(host.core.dispatch(0.5) == VISE_OK && logs.last() == "offline Luau tick 1 at 0.5");
    CHECK(logs.info_count == 6);
    return true;
}

bool scheduling()
{
    Host host;
    CHECK(host.start());
    auto& logs = host.logs;
    CHECK(host.queue(R"(
        vise.on_tick(function()
            vise.log("start")
            WAIT(250)
            vise.log("resumed")
            vise.wait(0)
            vise.log("next tick")
        end)
        vise.on_tick(function() vise.log("second handler") end)
    )") == VISE_OK);
    CHECK(host.core.dispatch(0.125) == VISE_OK);
    CHECK(logs.info_count == 2 && logs.last() == "second handler");
    CHECK(host.core.dispatch(0.125) == VISE_OK && logs.info_count == 3);
    CHECK(host.core.dispatch(0.125) == VISE_OK && logs.info_count == 5);
    CHECK(host.core.dispatch(0) == VISE_OK && logs.info_count == 7);
    CHECK(host.core.dispatch(0) == VISE_OK && logs.info_count == 9);
    CHECK(logs.tick_failures == 0);

    CHECK(host.queue("vise.log('queued edit before stop')") == VISE_OK);
    host.plugin.stop();
    CHECK(host.queue(sample_source) == VISE_ERR_UNAVAILABLE);
    CHECK(host.core.dispatch(0.5) == VISE_OK && logs.info_count == 9);
    CHECK(host.start());
    CHECK(host.core.dispatch(0.5) == VISE_OK && logs.info_count == 9);

    CHECK(host.queue(R"(
        vise.on_tick(function()
            WAIT(60000)
            vise.log("old timer ran")
        end)
    )") == VISE_OK);
    CHECK(host.core.dispatch(0) == VISE_OK);
    CHECK(host.queue(sample_source) == VISE_OK);
    CHECK(host.core.dispatch(61) == VISE_OK);
    CHECK(logs.info_count == 10 && logs.last() == "offline Luau tick 1 at 61");
    return true;
}

bool wait_errors()
{
    Host host;
    CHECK(host.start());
    CHECK(host.queue(R"(
        vise.on_tick(function()
            vise.log("waiting on finite host time")
            WAIT(100)
            vise.log("resumed after finite host time")
        end)
        vise.on_tick(function() WAIT(-1) end)
        vise.on_tick(function() WAIT(60001) end)
        vise.on_tick(function() WAIT(0 / 0) end)
    )") == VISE_OK);

    CHECK(host.core.dispatch(0) == VISE_OK);
    CHECK(host.logs.tick_failures == 3 && host.logs.info_count == 1);
    CHECK(host.logs.last() == "waiting on finite host time");

    CHECK(host.queue("WAIT(0)") == VISE_OK);
    CHECK(host.core.dispatch(0) == VISE_OK);
    CHECK(host.logs.reload_failures == 1 && host.logs.info_count == 1);
    CHECK(host.core.dispatch(std::numeric_limits<double>::quiet_NaN()) == VISE_OK);
    CHECK(host.core.dispatch(-1) == VISE_OK);
    CHECK(host.core.dispatch(0.0625) == VISE_OK && host.logs.info_count == 1);
    CHECK(host.core.dispatch(0.0625) == VISE_OK);
    CHECK(host.logs.tick_failures == 3 && host.logs.info_count == 2);
    CHECK(host.logs.last() == "resumed after finite host time");
    return true;
}

bool limits()
{
    Host host;
    CHECK(host.start());
    auto& logs = host.logs;
    CHECK(host.queue_source({"x", VISE_LUAU_MAX_SOURCE_BYTES + 1}) == VISE_ERR_INVALID_ARG);
    CHECK(host.queue(sample_source) == VISE_OK);
    CHECK(host.core.dispatch(0.5) == VISE_OK && logs.info_count == 1);

    CHECK(host.queue("while true do end") == VISE_OK);
    CHECK(host.core.dispatch(0.5) == VISE_OK);
    CHECK(logs.execution_limits == 1 && logs.last() == "offline Luau tick 2 at 0.5");

    CHECK(host.queue(R"(
        local text = "abcdefgh"
        while true do text ..= text end
    )") == VISE_OK);
    CHECK(host.core.dispatch(0.5) == VISE_OK);
    CHECK(logs.memory_limits == 1 && logs.last() == "offline Luau tick 3 at 0.5");

    CHECK(host.queue("for i = 1, 9 do vise.on_tick(function() end) end") == VISE_OK);
    CHECK(host.core.dispatch(0.5) == VISE_OK);
    CHECK(logs.reload_failures == 3 && logs.last() == "offline Luau tick 4 at 0.5");

    CHECK(host.queue(R"(
        vise.on_tick(function() while true do end end)
        vise.on_tick(function() vise.log("peer handler") end)
    )") == VISE_OK);
    CHECK(host.core.dispatch(0.5) == VISE_OK);
    CHECK(logs.execution_limits == 2 && logs.tick_failures == 1 && logs.last() == "peer handler");
    CHECK(host.core.dispatch(0.5) == VISE_OK);
    CHECK(logs.execution_limits == 2 && logs.tick_failures == 1 && logs.info_count == 6);
    return true;
}

class FixtureDirectory {
public:
    FixtureDirectory()
    {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto root = std::filesystem::path(luau_watch_base) /
                          ("watch-" + std::to_string(nonce));
        if (std::filesystem::create_directory(root))
            path = root;
    }

    ~FixtureDirectory()
    {
        if (path.empty())
            return;
        std::error_code error;
        for (const char* name : {"a.luau", "z.luau", "ignored.txt"})
            std::filesystem::remove(path / name, error);
        std::filesystem::remove(path, error);
    }

    bool write(const char* name, std::string_view source) const
    {
        std::ofstream stream(path / name, std::ios::binary | std::ios::trunc);
        stream.write(source.data(), static_cast<std::streamsize>(source.size()));
        stream.close();
        return !!stream;
    }

    std::filesystem::path path;
};

bool watch()
{
    FixtureDirectory directory;
    CHECK(!directory.path.empty());
    CHECK(directory.write("a.luau", R"(
        local ticks = 0
        vise.on_tick(function()
            ticks += 1
            vise.log("peer " .. ticks)
        end)
    )"));
    CHECK(directory.write("z.luau", sample_source));
    CHECK(directory.write("ignored.txt", "vise.log('wrong extension')"));

    Host host;
    CHECK(host.start() && host.watch_directory);
    CHECK(host.watch_directory(vise::view("relative")) == VISE_ERR_INVALID_ARG);
    const auto utf8_path = directory.path.u8string();
    const std::string path(utf8_path.begin(), utf8_path.end());
    CHECK(host.watch_directory(vise::view(path)) == VISE_OK);
    CHECK(host.watch_directory(vise::view(path)) == VISE_ERR_ALREADY_REGISTERED);
    CHECK(host.queue(sample_source) == VISE_ERR_UNAVAILABLE);
    CHECK(host.core.dispatch(0) == VISE_OK && host.logs.info_count == 0);
    CHECK(host.core.dispatch(0.125) == VISE_OK && host.logs.info_count == 0);
    CHECK(host.core.dispatch(0.125) == VISE_OK && host.logs.info_count == 2);
    CHECK(host.logs.last() == "offline Luau tick 1 at 0.125");

    CHECK(directory.write("z.luau", "vise.log('transient candidate')"));
    CHECK(host.core.dispatch(0.25) == VISE_OK && host.logs.info_count == 4);
    CHECK(directory.write("z.luau", "vise.on_tick(function("));
    CHECK(host.core.dispatch(0.25) == VISE_OK && host.logs.info_count == 6);
    CHECK(host.logs.reload_failures == 0);
    CHECK(host.core.dispatch(0.25) == VISE_OK && host.logs.info_count == 8);
    CHECK(host.logs.reload_failures == 1 && host.logs.last() == "offline Luau tick 4 at 0.25");
    CHECK(host.core.dispatch(0.25) == VISE_OK && host.logs.info_count == 10);
    CHECK(host.logs.reload_failures == 1);

    CHECK(directory.write("z.luau", R"(
        vise.on_tick(function()
            vise.log("replacement")
            WAIT(1000)
            vise.log("removed timer resumed")
        end)
    )"));
    CHECK(host.core.dispatch(0.25) == VISE_OK && host.logs.info_count == 12);
    CHECK(host.core.dispatch(0.25) == VISE_OK && host.logs.info_count == 14);
    CHECK(host.logs.last() == "replacement");

    CHECK(std::filesystem::remove(directory.path / "z.luau"));
    CHECK(host.core.dispatch(0.25) == VISE_OK && host.logs.info_count == 15);
    CHECK(host.core.dispatch(1) == VISE_OK && host.logs.info_count == 16);
    CHECK(host.logs.last() == "peer 9");
    CHECK(directory.write("a.luau", std::string(VISE_LUAU_MAX_SOURCE_BYTES + 1, 'x')));
    CHECK(host.core.dispatch(0.25) == VISE_OK && host.logs.last() == "peer 10");
    host.plugin.stop();
    CHECK(host.core.dispatch(1) == VISE_OK && host.logs.info_count == 17);
    return true;
}

bool watch_undo()
{
    FixtureDirectory directory;
    CHECK(!directory.path.empty());
    constexpr std::string_view original = R"(
        vise.on_tick(function()
            vise.log("timer started")
            WAIT(1000)
            vise.log("timer resumed")
        end)
    )";
    constexpr std::string_view broken = "vise.on_tick(function(";
    CHECK(directory.write("z.luau", original));

    Host host;
    CHECK(host.start() && host.watch_directory);
    const auto utf8_path = directory.path.u8string();
    const std::string path(utf8_path.begin(), utf8_path.end());
    CHECK(host.watch_directory(vise::view(path)) == VISE_OK);
    CHECK(host.core.dispatch(0) == VISE_OK);
    CHECK(host.core.dispatch(0.25) == VISE_OK && host.logs.last() == "timer started");

    CHECK(directory.write("z.luau", broken));
    CHECK(host.core.dispatch(0.25) == VISE_OK);
    CHECK(host.core.dispatch(0.25) == VISE_OK);
    CHECK(host.logs.reload_failures == 1 && host.logs.info_count == 1);

    CHECK(directory.write("z.luau", original));
    CHECK(host.core.dispatch(0.25) == VISE_OK && host.logs.info_count == 1);
    CHECK(host.core.dispatch(0.25) == VISE_OK);
    CHECK(host.logs.info_count == 2 && host.logs.last() == "timer resumed");

    CHECK(directory.write("z.luau", broken));
    CHECK(host.core.dispatch(0.25) == VISE_OK);
    CHECK(host.core.dispatch(0.25) == VISE_OK);
    CHECK(host.logs.reload_failures == 2);
    return true;
}

struct RejectedHost {
    bool script_tick = false;
    unsigned register_calls = 0;

    static vise_status_t VISE_CALL query(void* ctx, vise_str_view_t name, int32_t* present)
    {
        auto& probe = *static_cast<RejectedHost*>(ctx);
        *present = probe.script_tick && vise::view(name) == "script_tick";
        return VISE_OK;
    }

    static vise_status_t VISE_CALL register_tick(void* ctx, vise_tick_fn, void*, vise_handle_t*)
    {
        ++static_cast<RejectedHost*>(ctx)->register_calls;
        return VISE_ERR_OUT_OF_MEMORY;
    }

    static vise_status_t VISE_CALL unregister_tick(void*, vise_handle_t)
    {
        return VISE_ERR_NOT_FOUND;
    }
};

bool lifecycle()
{
    Host host;
    CHECK(host.init && host.shutdown && host.queue_source && host.watch_directory);
    CHECK(host.queue(sample_source) == VISE_ERR_UNAVAILABLE);
    CHECK(host.watch_directory({}) == VISE_ERR_UNAVAILABLE);

    RejectedHost probe;
    vise_host_api_v1 capabilities{};
    capabilities.size = sizeof(capabilities.size);
    capabilities.abi_major = VISE_ABI_MAJOR;
    capabilities.abi_minor = VISE_ABI_MINOR;
    capabilities.ctx = &probe;
    capabilities.query_capability = RejectedHost::query;
    capabilities.register_tick = RejectedHost::register_tick;
    capabilities.unregister_tick = RejectedHost::unregister_tick;
    vise_plugin_info_v1 info{};

    CHECK(host.init(&capabilities, &info) == VISE_ERR_ABI_MISMATCH);
    capabilities.size = sizeof(capabilities);
    CHECK(host.init(&capabilities, &info) == VISE_ERR_NOT_SUPPORTED);
    probe.script_tick = true;
    capabilities.unregister_tick = nullptr;
    CHECK(host.init(&capabilities, &info) == VISE_ERR_NOT_SUPPORTED);
    CHECK(probe.register_calls == 0);
    capabilities.unregister_tick = RejectedHost::unregister_tick;
    CHECK(host.init(&capabilities, &info) == VISE_ERR_OUT_OF_MEMORY);
    CHECK(probe.register_calls == 1);
    CHECK(host.queue(sample_source) == VISE_ERR_UNAVAILABLE);

    CHECK(host.start());
    Core::Plugin competing(host.core);
    CHECK(competing.start(host.init, host.shutdown) == VISE_ERR_ALREADY_REGISTERED);
    competing.stop();
    host.shutdown(&capabilities);

    CHECK(host.queue(R"(
        vise.on_tick(function()
            vise.log("waiting")
            WAIT(500)
            vise.log("resumed after rejected edit")
        end)
    )") == VISE_OK);
    CHECK(host.queue_source({nullptr, 1}) == VISE_ERR_INVALID_ARG);
    CHECK(host.watch_directory(vise::view("unused")) == VISE_ERR_UNAVAILABLE);
    CHECK(host.core.dispatch(0) == VISE_OK && host.logs.last() == "waiting");

    CHECK(host.queue("local missing; missing()") == VISE_OK);
    CHECK(host.core.dispatch(0.25) == VISE_OK);
    CHECK(host.logs.reload_failures == 1 && host.logs.info_count == 1);
    CHECK(host.core.dispatch(0.25) == VISE_OK);
    CHECK(host.logs.info_count == 2 && host.logs.last() == "resumed after rejected edit");

    host.plugin.stop();
    CHECK(host.queue(sample_source) == VISE_ERR_UNAVAILABLE);
    CHECK(host.start());
    CHECK(host.core.dispatch(1) == VISE_OK && host.logs.info_count == 2);
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    const std::string_view scenario = argc == 2 ? argv[1] : "";
    if (scenario == "reload")
        return reload() ? 0 : 1;
    if (scenario == "scheduling")
        return scheduling() ? 0 : 1;
    if (scenario == "limits")
        return limits() ? 0 : 1;
    if (scenario == "watch")
        return watch() ? 0 : 1;

    if (scenario == "lifecycle")
        return lifecycle() ? 0 : 1;
    if (scenario == "watch_undo")
        return watch_undo() ? 0 : 1;
    if (scenario == "wait_errors")
        return wait_errors() ? 0 : 1;
    std::fputs("Expected reload, scheduling, limits, watch, lifecycle, watch_undo, or wait_errors\n", stderr);
    return 2;
}

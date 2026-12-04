#include <vise/offline_core.hpp>

#include <Windows.h>

#include <cstdio>
#include <string_view>

namespace {

void print_log(void*, vise_log_level_t, vise_str_view_t message) noexcept {
    if (message.data && message.len > 0) {
        std::fwrite(message.data, 1, message.len, stdout);
        std::fputc('\n', stdout);
    }
}

int fail(const char* reason) {
    std::fprintf(stderr, "gta6master offline smoke failed: %s\n", reason);
    return 1;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) {
        return fail("usage: gta6master_offline_smoke.exe <path-to-gta6master.asi>");
    }

    HMODULE module = LoadLibraryW(argv[1]);
    if (!module) {
        return fail("LoadLibraryW failed");
    }

    const auto entry = reinterpret_cast<vise_plugin_entry_fn>(
        GetProcAddress(module, "vise_plugin_init"));
    const auto shutdown = reinterpret_cast<vise_plugin_shutdown_fn>(
        GetProcAddress(module, "vise_plugin_shutdown"));

    if (!entry) {
        FreeLibrary(module);
        return fail("missing vise_plugin_init export");
    }
    if (!shutdown) {
        FreeLibrary(module);
        return fail("missing vise_plugin_shutdown export");
    }

    {
        vise::offline::Core core(&print_log);
        vise::offline::Core::Plugin session(core);
        const vise_status_t st = session.start(entry, shutdown);
        if (st != VISE_OK) {
            FreeLibrary(module);
            return fail("vise_plugin_init did not return VISE_OK");
        }
        const auto* info = session.info();
        if (!info || std::string_view(info->name.data, info->name.len) != "gta6master") {
            session.stop();
            FreeLibrary(module);
            return fail("unexpected plugin metadata name");
        }
        if (core.dispatch(0.016) != VISE_OK || core.dispatch(0.016) != VISE_OK) {
            session.stop();
            FreeLibrary(module);
            return fail("core.dispatch failed while loaded");
        }
        session.stop();
        if (core.dispatch(0.016) != VISE_OK) {
            FreeLibrary(module);
            return fail("core.dispatch failed after shutdown");
        }
    }

    FreeLibrary(module);
    std::puts("gta6master offline smoke passed.");
    return 0;
}

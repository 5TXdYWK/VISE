#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <vise/offline_core.hpp>
#include <vise.hpp>

#include "../src/natives.hpp"

#include <cstdio>
#include <cstdint>
#include <string>
#include <string_view>

namespace {

struct SmokeLogState {
    int loaded_offline = 0;
    int unloaded_cleanly = 0;
};

void smoke_log(void* ctx, vise_log_level_t /*level*/, vise_str_view_t message) noexcept {
    auto* st = static_cast<SmokeLogState*>(ctx);
    const std::string_view text = message.data ? vise::view(message) : std::string_view{};
    if (text.find("offline mode") != std::string_view::npos) {
        ++st->loaded_offline;
    }
    if (text.find("unloaded cleanly") != std::string_view::npos) {
        ++st->unloaded_cleanly;
    }
    if (!text.empty()) {
        std::fwrite(text.data(), 1, text.size(), stdout);
        std::fputc('\n', stdout);
    }
}

BOOL CALLBACK count_visible_process_windows(HWND hwnd, LPARAM lparam) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(hwnd)) {
        auto* count = reinterpret_cast<int*>(lparam);
        ++(*count);
    }
    return TRUE;
}

int fail(const char* reason) {
    std::fprintf(stderr, "vise_menu_offline_smoke FAIL: %s\n", reason);
    return 1;
}

bool verify_hashes() {
    using vise_menu::natives::joaat32;
    using vise_menu::natives::model_hash64;

    // Standard case-insensitive JOAAT32 vectors.
    if (joaat32("") != 0x00000000u) return false;
    if (joaat32("chassis") != 0xD418625Eu) return false;
    if (joaat32("CHASSIS") != 0xD418625Eu) return false;
    if (joaat32("player") != 0x6F0783F5u) return false;
    if (joaat32("extrasunny") != joaat32("EXTRASUNNY")) return false;
    if (joaat32("weaponspec_pistol_polymer_default") == 0u) return false;

    // Standard case-insensitive MurmurHash3_x64_128 (seed 0, low 64 bits) vectors.
    if (model_hash64("") != 0x0000000000000000ULL) return false;
    if (model_hash64("banshee") != model_hash64("BANSHEE")) return false;
    if (model_hash64("banshee") != 0x4892BE1F9E76DE37ULL) return false;
    if (model_hash64("cheetah2") != 0xA7F6AF9F0637077CULL) return false;
    if (model_hash64("cheetah2") != model_hash64("Cheetah2")) return false;
    if (model_hash64("rhino") != 0x833F7939ECB6A4E3ULL) return false;

    // Exercise 16-byte block loop + tail switch (> 16 bytes).
    const uint64_t long_lo = model_hash64("weaponspec_pistol_polymer_default");
    const uint64_t long_hi = model_hash64("WEAPONSPEC_PISTOL_POLYMER_DEFAULT");
    if (long_lo != 0xD4088950DC370E89ULL || long_lo != long_hi) return false;

    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (!verify_hashes()) {
        return fail("joaat32 / model_hash64 verification failed");
    }

    if (argc < 2 || argv[1] == nullptr || argv[1][0] == '\0') {
        return fail("missing path to vise-menu.asi");
    }

    HMODULE mod = LoadLibraryA(argv[1]);
    if (mod == nullptr) {
        std::fprintf(stderr, "LoadLibraryA(%s) failed with error %lu\n",
                     argv[1], static_cast<unsigned long>(GetLastError()));
        return 1;
    }

    auto entry = reinterpret_cast<vise_plugin_entry_fn>(GetProcAddress(mod, "vise_plugin_init"));
    auto shutdown = reinterpret_cast<vise_plugin_shutdown_fn>(GetProcAddress(mod, "vise_plugin_shutdown"));
    if (entry == nullptr) {
        FreeLibrary(mod);
        return fail("missing vise_plugin_init export");
    }
    if (shutdown == nullptr) {
        FreeLibrary(mod);
        return fail("missing vise_plugin_shutdown export");
    }

    SmokeLogState logs{};
    {
        vise::offline::Core core(&smoke_log, &logs, false);
        vise::offline::Core::Plugin session(core);

        const auto st = session.start(entry, shutdown);
        if (st != VISE_OK) {
            FreeLibrary(mod);
            return fail("plugin start returned non-OK status");
        }
        if (session.info() == nullptr || vise::view(session.info()->name) != "vise-menu") {
            session.stop();
            FreeLibrary(mod);
            return fail("unexpected plugin metadata name");
        }

        for (int i = 0; i < 3; ++i) {
            if (core.dispatch(1.0 / 60.0) != VISE_OK) {
                session.stop();
                FreeLibrary(mod);
                return fail("core.dispatch failed during offline tick");
            }
            if (session.faulted()) {
                session.stop();
                FreeLibrary(mod);
                return fail("plugin faulted during offline tick");
            }
        }

        int visible_windows = 0;
        EnumWindows(&count_visible_process_windows, reinterpret_cast<LPARAM>(&visible_windows));
        if (visible_windows != 0) {
            session.stop();
            FreeLibrary(mod);
            return fail("overlay window popped in offline mode");
        }

        session.stop();
    }

    FreeLibrary(mod);

    if (logs.loaded_offline != 1) {
        return fail("expected offline-mode startup log");
    }
    if (logs.unloaded_cleanly != 1) {
        return fail("expected clean shutdown log");
    }

    std::puts("vise_menu_offline_smoke PASS");
    return 0;
}

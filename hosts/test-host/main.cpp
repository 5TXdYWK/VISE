#include <vise/offline_core.hpp>
#include <vise.hpp>

#include "fixtures.hpp"

#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>

#include "../offline_plugin.hpp"

namespace {

using vise::offline::Core;
using vise::offline::PluginLoadError;

struct FixtureLogs {
    unsigned hello_init = 0;
    unsigned hello_ticks = 0;
    unsigned rejected_init = 0;
    unsigned rejected_ticks = 0;
    unsigned c_ticks = 0;
    unsigned c_stops = 0;
    unsigned incompatible_abi_init = 0;
    unsigned incompatible_abi_ticks = 0;
    unsigned incompatible_abi_stops = 0;
};

void log(void* ctx, vise_log_level_t, vise_str_view_t message) noexcept
{
    auto& logs = *static_cast<FixtureLogs*>(ctx);
    const auto text = message.data ? vise::view(message) : std::string_view{};
    if (text == "hello-asi loaded")
        ++logs.hello_init;
    if (text == "hello-asi tick")
        ++logs.hello_ticks;
    if (text == "rejected fixture registered")
        ++logs.rejected_init;
    if (text == "rejected fixture tick")
        ++logs.rejected_ticks;
    if (text == "C fixture tick")
        ++logs.c_ticks;
    if (text == "C fixture shutdown")
        ++logs.c_stops;
    if (text == "incompatible ABI fixture registered")
        ++logs.incompatible_abi_init;
    if (text == "incompatible ABI fixture tick")
        ++logs.incompatible_abi_ticks;
    if (text == "incompatible ABI fixture shutdown")
        ++logs.incompatible_abi_stops;
    if (!text.empty())
        std::fwrite(text.data(), 1, text.size(), stdout);
    std::fputc('\n', stdout);
}

int fail(const char* reason)
{
    std::fprintf(stderr, "VISE smoke: %s\n", reason);
    return 1;
}

bool contains(std::string_view text, std::string_view needle) noexcept
{
    return text.find(needle) != std::string_view::npos;
}

int run()
{
    FixtureLogs logs;
    Core core(log, &logs);
    {
        // Declare the session after the module so it is stopped before unload
        // even if a check returns early.
        OfflineModule module(hello_fixture);
        const auto init = module.symbol<vise_plugin_entry_fn>("vise_plugin_init");
        if (!init)
            return fail("could not resolve hello fixture entry");

        vise_host_api_v1 incompatible{};
        incompatible.size = sizeof(incompatible);
        incompatible.abi_major = static_cast<uint16_t>(VISE_ABI_MAJOR + 1);
        vise_plugin_info_v1 rejected{};
        if (init(&incompatible, &rejected) != VISE_ERR_ABI_MISMATCH)
            return fail("hello fixture accepted an incompatible host ABI");

        Core::Plugin hello(core);
        const auto diag = vise::offline::start_offline_plugin(module, hello);
        if (diag.error != PluginLoadError::none || diag.status != VISE_OK) {
            std::fprintf(stderr, "hello init failed: %s\n", diag.message.c_str());
            return fail("hello fixture init failed");
        }
        const auto* info = hello.info();
        if (!info || !info->name.data || vise::view(info->name) != "hello-asi" ||
            logs.hello_init != 1 || logs.hello_ticks != 0)
            return fail("unexpected hello metadata or init log");

        if (core.dispatch(0.016) != VISE_OK || logs.hello_ticks != 1)
            return fail("hello callback did not execute exactly once");
        hello.stop();
        if (core.dispatch(0.016) != VISE_OK || logs.hello_ticks != 1)
            return fail("hello callback executed after stop");
    }
    {
        OfflineModule module(rejected_fixture);
        Core::Plugin rejected(core);
        const auto diag = vise::offline::start_offline_plugin(module, rejected);
        if (diag.error != PluginLoadError::init_failed || diag.status != VISE_ERR_INTERNAL ||
            rejected.info() || logs.rejected_init != 1)
            return fail("expected rejection after the fixture registered its callback");
    }
    if (core.dispatch(0.016) != VISE_OK || logs.hello_ticks != 1 || logs.rejected_ticks != 0)
        return fail("callback remained after fixture unload");

    std::puts("VISE smoke: ABI rejection, init, tick, stop, and failed-init cleanup passed");
    return 0;
}

int run_c_abi()
{
    FixtureLogs logs;
    Core core(log, &logs);
    {
        OfflineModule module(c_fixture);
        if (!module.symbol<vise_plugin_shutdown_fn>("vise_plugin_shutdown"))
            return fail("missing C fixture shutdown export");

        Core::Plugin session(core);
        for (unsigned i = 1; i <= 2; ++i) {
            const auto diag = vise::offline::start_offline_plugin(module, session);
            if (diag.error != PluginLoadError::none || diag.status != VISE_OK) {
                std::fprintf(stderr, "C fixture init failed: %s\n", diag.message.c_str());
                return fail("C fixture init failed");
            }
            const auto* info = session.info();
            if (!info || vise::view(info->name) != "c-abi-fixture")
                return fail("unexpected C fixture metadata");
            if (core.dispatch(0.375) != VISE_OK || logs.c_ticks != i || logs.c_stops != i - 1)
                return fail("C fixture callback or delta did not cross the ABI");
            session.stop();
            if (logs.c_stops != i || core.dispatch(0.375) != VISE_OK || logs.c_ticks != i)
                return fail("C fixture did not unregister during shutdown");
        }
    }
    if (core.dispatch(0.375) != VISE_OK || logs.c_ticks != 2 || logs.c_stops != 2)
        return fail("C fixture remained active after unload");

    std::puts("VISE smoke: C ABI layout, tick, shutdown, and restart passed");
    return 0;
}

int run_diagnostics()
{
    FixtureLogs logs;
    Core core(log, &logs);

    {
        OfflineModule module(missing_export_fixture);
        Core::Plugin session(core);
        const auto diag = vise::offline::start_offline_plugin(module, session);
        if (diag.error != PluginLoadError::missing_required_export ||
            diag.missing_export != "vise_plugin_init" ||
            session.info() != nullptr ||
            !contains(diag.message, "missing-export.asi") ||
            !contains(diag.message, "missing required export 'vise_plugin_init'")) {
            std::fprintf(stderr, "unexpected missing-export diagnostic: %s\n",
                         diag.message.c_str());
            return fail("missing export diagnostic check failed");
        }
        std::fprintf(stdout, "diagnostic[missing_export]: %s\n", diag.message.c_str());
    }

    {
        const auto missing_path =
            std::filesystem::path(hello_fixture).parent_path() / "missing-module.asi";
        OfflineModule module(missing_path);
        Core::Plugin session(core);
        const auto diag = vise::offline::start_offline_plugin(module, session);
        if (diag.error != PluginLoadError::module_load_failed ||
            session.info() != nullptr ||
            !contains(diag.message, "failed to load plugin module") ||
            !contains(diag.message, "missing-module.asi") ||
            contains(diag.message, "vise_plugin_init")) {
            std::fprintf(stderr, "unexpected module-load diagnostic: %s\n", diag.message.c_str());
            return fail("missing module diagnostic check failed");
        }
        std::fprintf(stdout, "diagnostic[module_load_failed]: %s\n", diag.message.c_str());
    }

    {
        OfflineModule module(incompatible_abi_fixture);
        Core::Plugin session(core);
        const auto diag = vise::offline::start_offline_plugin(module, session);
        if (diag.error != PluginLoadError::incompatible_abi ||
            diag.status != VISE_ERR_ABI_MISMATCH ||
            diag.start.failure != Core::StartFailure::abi_major_mismatch ||
            diag.start.reported_abi_major != VISE_ABI_MAJOR + 1 ||
            diag.start.reported_abi_minor != 0 ||
            session.info() != nullptr ||
            logs.incompatible_abi_init != 1 ||
            logs.incompatible_abi_stops != 1 ||
            !contains(diag.message, "incompatible-abi.asi") ||
            !contains(diag.message, "declared incompatible ABI 2.0") ||
            !contains(diag.message, "host ABI is 1.0")) {
            std::fprintf(stderr, "unexpected incompatible-abi diagnostic: %s\n",
                         diag.message.c_str());
            return fail("incompatible ABI major diagnostic check failed");
        }
        std::fprintf(stdout, "diagnostic[abi_major_mismatch]: %s\n", diag.message.c_str());
    }
    if (core.dispatch(0.016) != VISE_OK || logs.incompatible_abi_ticks != 0)
        return fail("incompatible ABI fixture tick executed after rejection");

    {
        OfflineModule module(incompatible_minor_fixture);
        Core::Plugin session(core);
        const auto diag = vise::offline::start_offline_plugin(module, session);
        if (diag.error != PluginLoadError::incompatible_abi ||
            diag.status != VISE_ERR_ABI_MISMATCH ||
            diag.start.failure != Core::StartFailure::abi_minor_too_new ||
            diag.start.reported_abi_major != VISE_ABI_MAJOR ||
            diag.start.reported_abi_minor != VISE_ABI_MINOR + 1 ||
            session.info() != nullptr ||
            !contains(diag.message, "incompatible-minor.asi") ||
            !contains(diag.message, "declared incompatible ABI 1.1") ||
            !contains(diag.message, "host ABI is 1.0")) {
            std::fprintf(stderr, "unexpected incompatible-minor diagnostic: %s\n",
                         diag.message.c_str());
            return fail("incompatible ABI minor diagnostic check failed");
        }
        std::fprintf(stdout, "diagnostic[abi_minor_too_new]: %s\n", diag.message.c_str());
    }

    {
        Core::StartDiagnostic small_no_abi{};
        small_no_abi.failure = Core::StartFailure::info_size_too_small;
        small_no_abi.status = VISE_ERR_ABI_MISMATCH;
        small_no_abi.reported_info_size = 4;
        small_no_abi.has_reported_abi = false;
        const auto small_no_abi_msg =
            vise::offline::format_start_diagnostic("tiny-info.asi", small_no_abi);
        if (!contains(small_no_abi_msg, "tiny-info.asi") ||
            !contains(small_no_abi_msg, "vise_plugin_info_v1 size 4") ||
            !contains(small_no_abi_msg, "host requires at least")) {
            std::fprintf(stderr, "unexpected info_size_too_small diagnostic: %s\n",
                         small_no_abi_msg.c_str());
            return fail("info_size_too_small formatting check failed");
        }
        std::fprintf(stdout, "diagnostic[info_size_too_small]: %s\n", small_no_abi_msg.c_str());

        Core::StartDiagnostic small_with_abi{};
        small_with_abi.failure = Core::StartFailure::info_size_too_small;
        small_with_abi.status = VISE_ERR_ABI_MISMATCH;
        small_with_abi.reported_info_size = 8;
        small_with_abi.reported_abi_major = VISE_ABI_MAJOR;
        small_with_abi.reported_abi_minor = VISE_ABI_MINOR;
        small_with_abi.has_reported_abi = true;
        const auto small_with_abi_msg =
            vise::offline::format_start_diagnostic("short-info.asi", small_with_abi);
        if (!contains(small_with_abi_msg, "short-info.asi") ||
            !contains(small_with_abi_msg, "vise_plugin_info_v1 size 8 for ABI 1.0") ||
            !contains(small_with_abi_msg, "host requires at least")) {
            std::fprintf(stderr, "unexpected info_size_too_small (with ABI) diagnostic: %s\n",
                         small_with_abi_msg.c_str());
            return fail("info_size_too_small (with ABI) formatting check failed");
        }
        std::fprintf(stdout, "diagnostic[info_size_too_small_abi]: %s\n",
                     small_with_abi_msg.c_str());

        Core::StartDiagnostic rejected_no_abi{};
        rejected_no_abi.failure = Core::StartFailure::plugin_rejected_host_abi;
        rejected_no_abi.status = VISE_ERR_ABI_MISMATCH;
        rejected_no_abi.has_reported_abi = false;
        const auto rejected_no_abi_msg =
            vise::offline::format_start_diagnostic("reject-host.asi", rejected_no_abi);
        if (!contains(rejected_no_abi_msg, "reject-host.asi") ||
            !contains(rejected_no_abi_msg, "rejected host ABI 1.0") ||
            !contains(rejected_no_abi_msg, "abi_mismatch")) {
            std::fprintf(stderr, "unexpected plugin_rejected_host_abi diagnostic: %s\n",
                         rejected_no_abi_msg.c_str());
            return fail("plugin_rejected_host_abi formatting check failed");
        }
        std::fprintf(stdout, "diagnostic[plugin_rejected_host_abi]: %s\n",
                     rejected_no_abi_msg.c_str());

        Core::StartDiagnostic rejected_with_abi{};
        rejected_with_abi.failure = Core::StartFailure::plugin_rejected_host_abi;
        rejected_with_abi.status = VISE_ERR_ABI_MISMATCH;
        rejected_with_abi.reported_abi_major = VISE_ABI_MAJOR;
        rejected_with_abi.reported_abi_minor = static_cast<uint16_t>(VISE_ABI_MINOR + 1);
        rejected_with_abi.has_reported_abi = true;
        const auto rejected_with_abi_msg =
            vise::offline::format_start_diagnostic("reject-host-abi.asi", rejected_with_abi);
        if (!contains(rejected_with_abi_msg, "reject-host-abi.asi") ||
            !contains(rejected_with_abi_msg, "rejected host ABI 1.0") ||
            !contains(rejected_with_abi_msg, "plugin declared ABI 1.1") ||
            !contains(rejected_with_abi_msg, "abi_mismatch")) {
            std::fprintf(stderr, "unexpected plugin_rejected_host_abi (with ABI) diagnostic: %s\n",
                         rejected_with_abi_msg.c_str());
            return fail("plugin_rejected_host_abi (with ABI) formatting check failed");
        }
        std::fprintf(stdout, "diagnostic[plugin_rejected_host_abi_abi]: %s\n",
                     rejected_with_abi_msg.c_str());
    }

    std::puts("VISE smoke: plugin load and ABI diagnostics passed");
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "c_abi")
        return run_c_abi();
    if (argc == 2 && std::string_view(argv[1]) == "diagnostics")
        return run_diagnostics();
    if (argc != 1)
        return fail("fixture paths are supplied by the build");
    return run();
}

#include <vise/offline_core.hpp>
#include <vise.hpp>

#include "fixtures.hpp"

#include <cstdio>
#include <filesystem>
#include <string_view>

#include "../offline_module.hpp"

namespace {

using vise::offline::Core;

struct FixtureLogs {
    unsigned hello_init = 0;
    unsigned hello_ticks = 0;
    unsigned rejected_init = 0;
    unsigned rejected_ticks = 0;
    unsigned c_ticks = 0;
    unsigned c_stops = 0;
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
    if (!text.empty())
        std::fwrite(text.data(), 1, text.size(), stdout);
    std::fputc('\n', stdout);
}

int fail(const char* reason)
{
    std::fprintf(stderr, "VISE smoke: %s\n", reason);
    return 1;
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
        incompatible.abi_major = VISE_ABI_MAJOR + 1;
        vise_plugin_info_v1 rejected{};
        if (init(&incompatible, &rejected) != VISE_ERR_ABI_MISMATCH)
            return fail("hello fixture accepted an incompatible host ABI");

        Core::Plugin hello(core);
        const auto status = hello.start(init);
        if (status != VISE_OK) {
            std::fprintf(stderr, "hello init returned %s\n", vise_status_name(status));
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
        const auto init = module.symbol<vise_plugin_entry_fn>("vise_plugin_init");
        if (!init)
            return fail("could not resolve rejected fixture entry");

        Core::Plugin rejected(core);
        if (rejected.start(init) != VISE_ERR_INTERNAL || rejected.info() ||
            logs.rejected_init != 1)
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
        const auto init = module.symbol<vise_plugin_entry_fn>("vise_plugin_init");
        const auto shutdown = module.symbol<vise_plugin_shutdown_fn>("vise_plugin_shutdown");
        if (!init || !shutdown)
            return fail("missing C fixture exports");

        Core::Plugin session(core);
        for (unsigned i = 1; i <= 2; ++i) {
            if (session.start(init, shutdown) != VISE_OK)
                return fail("C fixture init failed");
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

} // namespace

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "c_abi")
        return run_c_abi();
    if (argc != 1)
        return fail("fixture paths are supplied by the build");
    return run();
}

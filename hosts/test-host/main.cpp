#include <vise/offline_core.hpp>
#include <vise.hpp>

#include "fixtures.hpp"

#include <cstdio>
#include <filesystem>
#include <string_view>

#include "fixture_module.hpp"

namespace {

using vise::offline::Core;

struct FixtureLogs {
    unsigned hello_init = 0;
    unsigned hello_ticks = 0;
    unsigned rejected_init = 0;
    unsigned rejected_ticks = 0;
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
        FixtureModule module(hello_fixture);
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
        FixtureModule module(rejected_fixture);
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

} // namespace

int main(int argc, char**)
{
    if (argc != 1)
        return fail("fixture paths are supplied by the build");
    return run();
}

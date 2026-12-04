#include <vise/offline_core.hpp>

#include "../offline_module.hpp"

#include <cstdio>
#include <exception>
#include <filesystem>

namespace {

void print_log(void*, vise_log_level_t, vise_str_view_t message) noexcept
{
    if (message.data)
        std::fwrite(message.data, 1, message.len, stdout);
    std::fputc('\n', stdout);
}

int fail(const char* message)
{
    std::fprintf(stderr, "VISE SDK host: %s\n", message);
    return 1;
}

int run(const std::filesystem::path& path)
{
    if (!path.is_absolute() || !std::filesystem::is_regular_file(path))
        return fail("expected the absolute path to a trusted plugin file");

    OfflineModule module(path);
    const auto init = module.symbol<vise_plugin_entry_fn>("vise_plugin_init");
    const auto shutdown = module.symbol<vise_plugin_shutdown_fn>("vise_plugin_shutdown");
    if (!init)
        return fail("required vise_plugin_init export was not found");

    vise::offline::Core core(print_log);
    vise::offline::Core::Plugin session(core);
    if (const auto status = session.start(init, shutdown); status != VISE_OK)
        return fail(vise_status_name(status));

    if (core.dispatch(0.125) != VISE_OK || core.dispatch(0.25) != VISE_OK)
        return fail("host could not dispatch ticks");
    session.stop();
    if (core.dispatch(0.375) != VISE_OK)
        return fail("host could not dispatch after shutdown");

    std::puts("VISE SDK host finished.");
    return 0;
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc != 2)
        return fail("usage: vise-sdk-host.exe <absolute-path-to-trusted-plugin>");
    try {
        return run(argv[1]);
    } catch (const std::exception& error) {
        return fail(error.what());
    }
}

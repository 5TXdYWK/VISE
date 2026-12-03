#include <vise.h>

#include <cstdio>
#include <filesystem>
#include <string_view>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#else
#  include <dlfcn.h>
#endif

namespace {

// This host deliberately supports one trusted fixture and one tick slot.
// It is a test for the ABI, not the production plugin manager.
struct FixtureHost {
    vise_tick_fn tick = nullptr;
    void* user = nullptr;
    uint32_t generation = 0;
    unsigned init_messages = 0;
    unsigned tick_messages = 0;
};

bool equals(vise_str_view_t view, std::string_view value) noexcept
{
    return view.data && std::string_view(view.data, view.len) == value;
}

void VISE_CALL log(void* ctx, vise_log_level_t, vise_str_view_t message) noexcept
{
    auto& host = *static_cast<FixtureHost*>(ctx);
    if (equals(message, "hello-asi loaded"))
        ++host.init_messages;
    if (equals(message, "hello-asi tick"))
        ++host.tick_messages;
    if (message.data && message.len)
        std::fwrite(message.data, 1, message.len, stdout);
    std::fputc('\n', stdout);
}

vise_status_t VISE_CALL register_tick(void* ctx, vise_tick_fn fn, void* user,
                                      vise_handle_t* out) noexcept
{
    if (!fn || !out)
        return VISE_ERR_INVALID_ARG;
    auto& host = *static_cast<FixtureHost*>(ctx);
    if (host.tick)
        return VISE_ERR_ALREADY_REGISTERED;
    if (++host.generation == 0)
        ++host.generation;
    host.tick = fn;
    host.user = user;
    *out = {1, host.generation};
    return VISE_OK;
}

vise_status_t VISE_CALL unregister_tick(void* ctx, vise_handle_t handle) noexcept
{
    auto& host = *static_cast<FixtureHost*>(ctx);
    if (handle.id != 1 || handle.generation != host.generation || !host.tick)
        return VISE_ERR_NOT_FOUND;
    host.tick = nullptr;
    host.user = nullptr;
    return VISE_OK;
}

vise_status_t VISE_CALL query(void*, vise_str_view_t name, int32_t* out) noexcept
{
    if (!out || (!name.data && name.len))
        return VISE_ERR_INVALID_ARG;
    *out = equals(name, "script_tick") ? 1 : 0;
    return VISE_OK;
}

vise_status_t VISE_CALL register_ui(void*, vise_str_view_t, vise_ui_fn, void*,
                                    vise_handle_t*) noexcept
{
    return VISE_ERR_NOT_SUPPORTED;
}

vise_status_t VISE_CALL unregister_ui(void*, vise_handle_t) noexcept
{
    return VISE_ERR_NOT_SUPPORTED;
}

class FixtureModule {
public:
    explicit FixtureModule(const std::filesystem::path& file) noexcept
    {
#ifdef _WIN32
        module_ = LoadLibraryExW(file.c_str(), nullptr,
                                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                                LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module_)
            std::fprintf(stderr, "LoadLibraryExW failed: %lu\n",
                         static_cast<unsigned long>(GetLastError()));
#else
        module_ = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!module_)
            std::fprintf(stderr, "dlopen failed: %s\n", dlerror());
#endif
    }
    ~FixtureModule()
    {
        if (!module_)
            return;
#ifdef _WIN32
        FreeLibrary(module_);
#else
        dlclose(module_);
#endif
    }
    FixtureModule(const FixtureModule&) = delete;
    FixtureModule& operator=(const FixtureModule&) = delete;

    vise_plugin_entry_fn entry() const noexcept
    {
        if (!module_)
            return nullptr;
#ifdef _WIN32
        return reinterpret_cast<vise_plugin_entry_fn>(
            GetProcAddress(module_, "vise_plugin_init"));
#else
        return reinterpret_cast<vise_plugin_entry_fn>(
            dlsym(module_, "vise_plugin_init"));
#endif
    }
private:
#ifdef _WIN32
    HMODULE module_ = nullptr;
#else
    void* module_ = nullptr;
#endif
};

int fail(const char* reason)
{
    std::fprintf(stderr, "VISE smoke: %s\n", reason);
    return 1;
}

int run(const std::filesystem::path& fixture)
{
    if (!fixture.is_absolute() || fixture.filename() != "hello.asi")
        return fail("expected the absolute path to the built hello.asi fixture");

    FixtureHost host;
    vise_host_api_v1 api{sizeof(vise_host_api_v1), VISE_ABI_MAJOR, VISE_ABI_MINOR,
                         &host, log, register_tick, unregister_tick, query,
                         register_ui, unregister_ui};
    FixtureModule module(fixture);
    const auto init = module.entry();
    if (!init)
        return fail("could not resolve vise_plugin_init");

    auto incompatible = api;
    ++incompatible.abi_major;
    vise_plugin_info_v1 rejected{};
    if (init(&incompatible, &rejected) != VISE_ERR_ABI_MISMATCH ||
        host.tick || host.init_messages != 0)
        return fail("plugin did not reject incompatible ABI before registration");

    vise_plugin_info_v1 info{};
    const auto status = init(&api, &info);
    if (status != VISE_OK) {
        std::fprintf(stderr, "init returned %s\n", vise_status_name(status));
        return fail("plugin init failed");
    }
    if (info.size != sizeof(info) || info.abi_major != api.abi_major ||
        info.abi_minor > api.abi_minor || !equals(info.name, "hello-asi"))
        return fail("plugin returned unexpected ABI metadata");
    if (!host.tick || host.init_messages != 1 || host.tick_messages != 0)
        return fail("expected one init log and a registered tick");

    host.tick(host.user, 0.016);
    if (host.tick_messages != 1)
        return fail("registered callback did not execute exactly once");

    const vise_handle_t handle{1, host.generation};
    if (unregister_tick(&host, handle) != VISE_OK ||
        unregister_tick(&host, handle) != VISE_ERR_NOT_FOUND || host.tick)
        return fail("unregistering did not invalidate the callback handle");

    std::puts("VISE smoke: ABI guard, init, tick, and unregister passed");
    return 0;
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
#else
int main(int argc, char** argv)
#endif
{
    if (argc != 2)
        return fail("usage: vise_offline_smoke <absolute-path-to-hello.asi>");
    return run(argv[1]);
}

#include <vise/offline_core.hpp>
#include <vise.hpp>

#include <lua.h>
#include <luacode.h>
#include <lualib.h>

#include "tick_source.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {

using vise::offline::Core;

class Script {
public:
    explicit Script(vise::Host host) : host_(host), vm_(luaL_newstate(), lua_close)
    {
    }

    bool load(const std::string& source)
    {
        if (!vm_) {
            host_.log(VISE_LOG_ERROR, "Luau reload rejected: cannot create VM");
            return false;
        }

        auto* vm = vm_.get();
        lua_callbacks(vm)->userdata = this;
        std::size_t bytecode_size = 0;
        const std::unique_ptr<char, decltype(&std::free)> bytecode(
            luau_compile(source.data(), source.size(), nullptr, &bytecode_size), std::free);
        if (!bytecode) {
            host_.log(VISE_LOG_ERROR, "Luau reload rejected: cannot allocate bytecode");
            return false;
        }
        if (lua_cpcall(vm, install_api, nullptr) != LUA_OK ||
            luau_load(vm, "=offline fixture", bytecode.get(), bytecode_size, 0) != LUA_OK ||
            lua_pcall(vm, 0, 0, 0) != LUA_OK) {
            report("Luau reload rejected");
            return false;
        }
        if (tick_ref_ == LUA_NOREF) {
            host_.log(VISE_LOG_ERROR, "Luau reload rejected: missing tick callback");
            return false;
        }

        loading_ = false;
        return true;
    }

    void tick(double dt_seconds)
    {
        if (tick_ref_ == LUA_NOREF)
            return;

        auto* vm = vm_.get();
        lua_getref(vm, tick_ref_);
        lua_pushnumber(vm, dt_seconds);
        if (lua_pcall(vm, 1, 0, 0) != LUA_OK) {
            report("Luau tick failed");
            lua_unref(vm, tick_ref_);
            tick_ref_ = LUA_NOREF;
        }
    }

private:
    static Script& script(lua_State* vm)
    {
        return *static_cast<Script*>(lua_callbacks(vm)->userdata);
    }

    static int install_api(lua_State* vm)
    {
        // The new VM has no standard libraries. Give the script two bindings.
        lua_createtable(vm, 0, 2);
        lua_pushcfunction(vm, log, "vise.log");
        lua_setfield(vm, -2, "log");
        lua_pushcfunction(vm, on_tick, "vise.on_tick");
        lua_setfield(vm, -2, "on_tick");
        lua_setreadonly(vm, -1, true);
        lua_setglobal(vm, "vise");
        luaL_sandbox(vm);
        return 0;
    }

    static int log(lua_State* vm)
    {
        std::size_t size = 0;
        const char* message = luaL_checklstring(vm, 1, &size);
        script(vm).host_.log(VISE_LOG_INFO, std::string_view(message, size));
        return 0;
    }

    static int on_tick(lua_State* vm)
    {
        auto& self = script(vm);
        luaL_checktype(vm, 1, LUA_TFUNCTION);
        if (!self.loading_ || self.tick_ref_ != LUA_NOREF)
            luaL_error(vm, "register one tick callback during initialization");
        self.tick_ref_ = lua_ref(vm, 1);
        return 0;
    }

    void report(std::string_view category)
    {
        host_.log(VISE_LOG_ERROR, category);
        if (const char* error = lua_tostring(vm_.get(), -1))
            host_.log(VISE_LOG_ERROR, error);
        lua_pop(vm_.get(), 1);
    }

    vise::Host host_;
    std::unique_ptr<lua_State, decltype(&lua_close)> vm_;
    int tick_ref_ = LUA_NOREF;
    bool loading_ = true;
};

class Fixture {
public:
    void queue_reload(std::string source)
    {
        pending_ = std::move(source);
    }

    vise_status_t init(const vise_host_api_v1* host, vise_plugin_info_v1* info)
    {
        const vise::Host api(host);
        if (const auto status = api.check(); status != VISE_OK)
            return status;
        if (const auto status = vise::fill_info(info, "offline-luau", "0.1.0", "VISE");
            status != VISE_OK)
            return status;

        vise_handle_t handle{};
        const auto status = api.register_tick(tick, this, &handle);
        if (status == VISE_OK)
            host_ = api;
        return status;
    }

private:
    static void VISE_CALL tick(void* user, double dt_seconds)
    {
        static_cast<Fixture*>(user)->advance(dt_seconds);
    }

    void advance(double dt_seconds)
    {
        if (pending_) {
            auto source = std::move(*pending_);
            pending_.reset();
            try {
                auto candidate = std::make_unique<Script>(host_);
                if (candidate->load(source))
                    active_ = std::move(candidate);
            } catch (const std::bad_alloc&) {
                host_.log(VISE_LOG_ERROR, "Luau reload rejected: allocation failed");
            }
        }

        if (active_)
            active_->tick(dt_seconds);
    }

    vise::Host host_{nullptr};
    std::optional<std::string> pending_;
    std::unique_ptr<Script> active_;
};

Fixture& fixture()
{
    static Fixture instance;
    return instance;
}

vise_status_t VISE_CALL init_fixture(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    return fixture().init(host, info);
}

struct Logs {
    std::array<char, 128> last_info{};
    std::size_t info_size = 0;
    unsigned info_count = 0;
    unsigned reload_failures = 0;
    unsigned tick_failures = 0;

    std::string_view last() const noexcept
    {
        return {last_info.data(), info_size};
    }
};

void log(void* ctx, vise_log_level_t level, vise_str_view_t message) noexcept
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
    }
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fputc('\n', stdout);
}

#define CHECK(condition) do { \
    if (!(condition)) { \
        std::fprintf(stderr, "Luau smoke line %d: %s\n", __LINE__, #condition); \
        return 1; \
    } \
} while (false)

} // namespace

int main()
{
    Logs logs;
    Core core(log, &logs);
    Core::Plugin plugin(core);
    CHECK(plugin.start(init_fixture) == VISE_OK);
    auto& runtime = fixture();

    runtime.queue_reload(sample_source);
    CHECK(logs.info_count == 0);
    CHECK(core.dispatch(0.25) == VISE_OK && logs.last() == "offline Luau tick 1 at 0.25");

    runtime.queue_reload("vise.on_tick(function(");
    CHECK(logs.reload_failures == 0 && logs.info_count == 1);
    CHECK(core.dispatch(0.5) == VISE_OK && logs.last() == "offline Luau tick 2 at 0.5");
    CHECK(logs.reload_failures == 1 && logs.info_count == 2);

    runtime.queue_reload(R"(
        vise.on_tick(function() vise.log("abandoned callback") end)
        local missing
        missing()
    )");
    CHECK(core.dispatch(0.5) == VISE_OK && logs.last() == "offline Luau tick 3 at 0.5");
    CHECK(logs.reload_failures == 2 && logs.info_count == 3);

    runtime.queue_reload(R"(
        if os or io or loadfile or dofile or require or debug then
            local unexpected_library
            unexpected_library()
        end
        vise.on_tick(function()
            vise.log("replacement callback")
            local missing
            missing()
        end)
    )");
    CHECK(core.dispatch(0.5) == VISE_OK && logs.last() == "replacement callback");
    CHECK(logs.tick_failures == 1 && logs.info_count == 4);
    CHECK(core.dispatch(0.5) == VISE_OK && logs.tick_failures == 1 && logs.info_count == 4);

    runtime.queue_reload(sample_source);
    CHECK(core.dispatch(0.5) == VISE_OK && logs.last() == "offline Luau tick 1 at 0.5");
    CHECK(logs.info_count == 5);
    plugin.stop();
    CHECK(core.dispatch(0.5) == VISE_OK && logs.info_count == 5);

    std::puts("VISE Luau smoke: protected errors and last-good reload passed");
}

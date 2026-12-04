#include <vise.hpp>
#include <vise_luau.h>

#include "directory_watch.hpp"

#include <lua.h>
#include <luacode.h>
#include <lualib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <utility>

namespace {

constexpr std::size_t vm_quota = 1024 * 1024;
constexpr unsigned interrupt_limit = 20000;
constexpr std::size_t handler_limit = 8;
constexpr std::size_t log_limit = 16;
constexpr std::size_t log_length = 256;

class Script {
public:
    explicit Script(vise::Host host) : host_(host), vm_(lua_newstate(allocate, this), lua_close)
    {
    }

    bool load(const std::string& source, const char* chunk = "=offline Luau");
    void tick(double dt);
    void publish_init_logs() const noexcept;

private:
    struct Handler {
        int function = LUA_NOREF;
        int thread_ref = LUA_NOREF;
        lua_State* thread = nullptr;
        double remaining = 0;
    };

    struct LogLine {
        std::array<char, log_length> text{};
        std::size_t length = 0;
    };

    static Script& script(lua_State* vm)
    {
        return *static_cast<Script*>(lua_callbacks(vm)->userdata);
    }

    static void* allocate(void* userdata, void* block, std::size_t old_size,
                          std::size_t new_size) noexcept;
    static void interrupt(lua_State*, int gc);
    static int install_api(lua_State*);
    static int log(lua_State*);
    static int register_tick(lua_State*);
    static int wait(lua_State*);
    static int prepare_thread(lua_State*);
    void step(Handler& handler, double dt);
    void release_thread(Handler& handler);
    void report(lua_State* vm, std::string_view phase);
    void reset_execution() noexcept;

    vise::Host host_;
    std::size_t used_ = 0;
    bool allocation_denied_ = false;
    std::unique_ptr<lua_State, decltype(&lua_close)> vm_;
    std::array<Handler, handler_limit> handlers_{};
    std::size_t handler_count_ = 0;
    Handler* current_ = nullptr;
    unsigned interrupts_ = 0;
    bool loading_ = true;
    std::array<LogLine, log_limit> init_logs_{};
    std::size_t init_log_count_ = 0;
    std::size_t tick_log_count_ = 0;
};

void* Script::allocate(void* userdata, void* block, std::size_t old_size,
                       std::size_t new_size) noexcept
{
    auto& self = *static_cast<Script*>(userdata);
    const auto retained = self.used_ - (block ? old_size : 0);
    if (new_size == 0) {
        std::free(block);
        self.used_ = retained;
        return nullptr;
    }
    if (new_size > vm_quota - retained) {
        self.allocation_denied_ = true;
        return nullptr;
    }

    void* result = std::realloc(block, new_size);
    if (result)
        self.used_ = retained + new_size;
    return result;
}

void Script::interrupt(lua_State* vm, int gc)
{
    if (gc < 0 && ++script(vm).interrupts_ >= interrupt_limit)
        luaL_error(vm, "Luau execution budget exceeded");
}

void Script::reset_execution() noexcept
{
    interrupts_ = 0;
    allocation_denied_ = false;
}

bool Script::load(const std::string& source, const char* chunk)
{
    if (!vm_) {
        host_.log(VISE_LOG_ERROR, "Luau reload rejected: cannot create VM");
        return false;
    }

    std::size_t length = 0;
    const std::unique_ptr<char, decltype(&std::free)> bytecode(
        luau_compile(source.data(), source.size(), nullptr, &length), std::free);
    if (!bytecode) {
        host_.log(VISE_LOG_ERROR, "Luau reload rejected: cannot allocate bytecode");
        return false;
    }

    auto* vm = vm_.get();
    auto* callbacks = lua_callbacks(vm);
    callbacks->userdata = this;
    callbacks->interrupt = interrupt;
    reset_execution();
    if (lua_cpcall(vm, install_api, nullptr) != LUA_OK ||
        luau_load(vm, chunk, bytecode.get(), length, 0) != LUA_OK ||
        lua_pcall(vm, 0, 0, 0) != LUA_OK) {
        report(vm, "Luau reload rejected");
        return false;
    }
    loading_ = false;
    return true;
}

int Script::install_api(lua_State* vm)
{
    lua_createtable(vm, 0, 3);
    lua_pushcfunction(vm, log, "vise.log");
    lua_setfield(vm, -2, "log");
    lua_pushcfunction(vm, register_tick, "vise.on_tick");
    lua_setfield(vm, -2, "on_tick");
    lua_pushcfunction(vm, wait, "WAIT");
    lua_pushvalue(vm, -1);
    lua_setglobal(vm, "WAIT");
    lua_setfield(vm, -2, "wait");
    lua_setreadonly(vm, -1, true);
    lua_setglobal(vm, "vise");
    luaL_sandbox(vm);
    return 0;
}

int Script::log(lua_State* vm)
{
    auto& self = script(vm);
    std::size_t length = 0;
    const char* text = luaL_checklstring(vm, 1, &length);
    length = std::min(length, log_length);

    if (self.loading_) {
        if (self.init_log_count_ < self.init_logs_.size()) {
            auto& line = self.init_logs_[self.init_log_count_++];
            std::copy_n(text, length, line.text.data());
            line.length = length;
        }
    } else if (self.tick_log_count_ < log_limit) {
        ++self.tick_log_count_;
        self.host_.log(VISE_LOG_INFO, std::string_view(text, length));
    }
    return 0;
}

int Script::register_tick(lua_State* vm)
{
    auto& self = script(vm);
    luaL_checktype(vm, 1, LUA_TFUNCTION);
    if (!self.loading_)
        luaL_error(vm, "register tick handlers during initialization");
    if (self.handler_count_ == self.handlers_.size())
        luaL_error(vm, "Luau tick handler limit exceeded");

    self.handlers_[self.handler_count_].function = lua_ref(vm, 1);
    ++self.handler_count_;
    return 0;
}

int Script::wait(lua_State* vm)
{
    auto* handler = script(vm).current_;
    if (!handler || handler->thread != vm)
        luaL_error(vm, "WAIT requires a running tick handler");
    const auto milliseconds = luaL_checknumber(vm, 1);
    if (!std::isfinite(milliseconds) || milliseconds < 0 || milliseconds > 60000)
        luaL_error(vm, "WAIT expects 0 to 60000 milliseconds");

    handler->remaining = milliseconds / 1000.0;
    return lua_yield(vm, 0);
}

void Script::report(lua_State* vm, std::string_view phase)
{
    host_.log(VISE_LOG_ERROR, phase);
    if (allocation_denied_) {
        host_.log(VISE_LOG_ERROR, "Luau VM memory budget exceeded");
    } else if (lua_type(vm, -1) == LUA_TSTRING) {
        std::size_t length = 0;
        const char* text = lua_tolstring(vm, -1, &length);
        host_.log(VISE_LOG_ERROR, std::string_view(text, std::min(length, log_length)));
    }
}

void Script::publish_init_logs() const noexcept
{
    for (std::size_t i = 0; i < init_log_count_; ++i) {
        const auto& line = init_logs_[i];
        host_.log(VISE_LOG_INFO, std::string_view(line.text.data(), line.length));
    }
}

int Script::prepare_thread(lua_State* parent)
{
    auto& handler = *static_cast<Handler*>(lua_touserdata(parent, 1));
    auto* thread = lua_newthread(parent);
    handler.thread_ref = lua_ref(parent, -1);
    handler.thread = thread;
    lua_getref(thread, handler.function);
    return 0;
}

void Script::release_thread(Handler& handler)
{
    if (handler.thread_ref != LUA_NOREF)
        lua_unref(vm_.get(), handler.thread_ref);
    handler.thread_ref = LUA_NOREF;
    handler.thread = nullptr;
    handler.remaining = 0;
}

void Script::step(Handler& handler, double dt)
{
    if (handler.function == LUA_NOREF)
        return;
    if (handler.remaining > dt) {
        handler.remaining -= dt;
        return;
    }
    handler.remaining = 0;

    reset_execution();
    auto* parent = vm_.get();
    const bool starting = handler.thread == nullptr;
    if (starting && lua_cpcall(parent, prepare_thread, &handler) != LUA_OK) {
        report(parent, "Luau tick failed");
        lua_pop(parent, 1);
    } else {
        if (starting)
            lua_pushnumber(handler.thread, dt);

        current_ = &handler;
        const int status = lua_resume(handler.thread, parent, starting ? 1 : 0);
        current_ = nullptr;
        if (status == LUA_YIELD)
            return;
        if (status == LUA_OK) {
            release_thread(handler);
            return;
        }
        report(handler.thread, "Luau tick failed");
    }

    release_thread(handler);
    lua_unref(parent, handler.function);
    handler.function = LUA_NOREF;
}

void Script::tick(double dt)
{
    tick_log_count_ = 0;
    const double elapsed = std::isfinite(dt) && dt > 0 ? dt : 0;
    for (std::size_t i = 0; i < handler_count_; ++i)
        step(handlers_[i], elapsed);
}

struct Runtime {
    explicit Runtime(const vise_host_api_v1* api) : host(api) {}

    static void VISE_CALL tick(void* userdata, double dt) noexcept
    {
        auto& self = *static_cast<Runtime*>(userdata);
        try {
            if (self.directory) {
                self.poll_directory(dt);
            } else if (self.pending) {
                auto source = std::move(*self.pending);
                self.pending.reset();
                self.replace(self.active, source, "=offline Luau");
            }
        } catch (const std::bad_alloc&) {
            self.host.log(VISE_LOG_ERROR, "Luau reload rejected: allocation failed");
        } catch (const std::filesystem::filesystem_error&) {
            self.host.log(VISE_LOG_ERROR, "Luau directory scan failed");
        }
        if (self.active)
            self.active->tick(dt);
        for (auto& entry : self.watched) {
            if (entry.second.active)
                entry.second.active->tick(dt);
        }
    }

    bool replace(std::unique_ptr<Script>& script, const std::string& source, const char* chunk)
    {
        auto candidate = std::make_unique<Script>(host);
        if (!candidate->load(source, chunk))
            return false;

        script = std::move(candidate);
        script->publish_init_logs();
        return true;
    }

    void poll_directory(double dt)
    {
        const bool was_unavailable = directory->unavailable();
        const auto* sources = directory->poll(dt);
        if (!was_unavailable && directory->unavailable())
            host.log(VISE_LOG_WARN, "Luau directory unavailable or over its limits");
        if (!sources)
            return;

        std::erase_if(watched, [sources](const auto& entry) {
            return !sources->contains(entry.first);
        });
        for (const auto& [name, source] : *sources) {
            auto& entry = watched[name];
            if (entry.loaded_source == source) {
                entry.rejected_source.reset();
                continue;
            }
            if (entry.rejected_source == source)
                continue;

            std::string candidate_source = source;
            const std::string chunk = "@" + std::string(name.begin(), name.end());
            if (replace(entry.active, source, chunk.c_str())) {
                entry.loaded_source = std::move(candidate_source);
                entry.rejected_source.reset();
            } else {
                entry.rejected_source = std::move(candidate_source);
            }
        }
        directory->accept();
    }

    struct WatchedScript {
        std::optional<std::string> loaded_source;
        std::optional<std::string> rejected_source;
        std::unique_ptr<Script> active;
    };

    vise::Host host;
    vise_handle_t tick_handle{};
    std::optional<std::string> pending;
    std::unique_ptr<Script> active;
    std::optional<vise::luau::DirectoryWatch> directory;
    std::map<std::u8string, WatchedScript> watched;
};

std::unique_ptr<Runtime> runtime;

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    const vise::Host api(host);
    if (const auto status = api.check(); status != VISE_OK)
        return status;
    if (runtime)
        return VISE_ERR_ALREADY_REGISTERED;
    if (!host->register_tick || !host->unregister_tick || !api.has_capability("script_tick"))
        return VISE_ERR_NOT_SUPPORTED;
    if (const auto status = vise::fill_info(info, "vise-luau", "0.1.0", "VISE");
        status != VISE_OK)
        return status;

    auto candidate = std::unique_ptr<Runtime>(new (std::nothrow) Runtime(host));
    if (!candidate)
        return VISE_ERR_OUT_OF_MEMORY;
    const auto status = api.register_tick(Runtime::tick, candidate.get(), &candidate->tick_handle);
    if (status == VISE_OK)
        runtime = std::move(candidate);
    return status;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    if (runtime && runtime->host.get() == host) {
        runtime->host.unregister_tick(runtime->tick_handle);
        runtime.reset();
    }
}

VISE_LUAU_QUEUE_SOURCE(vise_str_view_t source)
{
    if (!runtime)
        return VISE_ERR_UNAVAILABLE;
    if (runtime->directory)
        return VISE_ERR_UNAVAILABLE;
    if ((!source.data && source.len) || source.len > VISE_LUAU_MAX_SOURCE_BYTES)
        return VISE_ERR_INVALID_ARG;
    try {
        std::string edit(source.data ? source.data : "", source.len);
        runtime->pending = std::move(edit);
        return VISE_OK;
    } catch (const std::bad_alloc&) {
        return VISE_ERR_OUT_OF_MEMORY;
    }
}

VISE_LUAU_WATCH_DIRECTORY(vise_str_view_t directory)
{
    if (!runtime)
        return VISE_ERR_UNAVAILABLE;
    if (runtime->directory)
        return VISE_ERR_ALREADY_REGISTERED;
    if (runtime->pending || runtime->active)
        return VISE_ERR_UNAVAILABLE;
    if (!directory.data || directory.len == 0 || directory.len > 4096)
        return VISE_ERR_INVALID_ARG;

    const auto utf8 = vise::view(directory);
    if (utf8.find('\0') != std::string_view::npos)
        return VISE_ERR_INVALID_ARG;

    try {
        std::filesystem::path path(std::u8string(utf8.begin(), utf8.end()));
        if (!path.is_absolute())
            return VISE_ERR_INVALID_ARG;
#ifdef _WIN32
        const auto drive = path.root_name().native();
        if (drive.size() != 2 || drive[1] != L':')
            return VISE_ERR_INVALID_ARG;
#endif
        std::error_code error;
        if (!std::filesystem::is_directory(std::filesystem::symlink_status(path, error)) || error)
            return VISE_ERR_INVALID_ARG;
        runtime->directory.emplace(std::move(path));
        return VISE_OK;
    } catch (const std::bad_alloc&) {
        return VISE_ERR_OUT_OF_MEMORY;
    } catch (const std::filesystem::filesystem_error&) {
        return VISE_ERR_INVALID_ARG;
    }
}

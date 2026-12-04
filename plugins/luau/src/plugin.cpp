#include <vise.hpp>
#include <vise_luau.h>

#include "directory_watch.hpp"

#include <lua.h>
#include <luacode.h>
#include <lualib.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <mutex>
#endif

namespace {

constexpr std::size_t vm_quota = 1024 * 1024;
constexpr unsigned interrupt_limit = 20000;
constexpr std::size_t handler_limit = 8;
constexpr std::size_t log_limit = 16;
constexpr std::size_t log_length = 256;
constexpr int color_stack_limit = 64;

// Lightweight mutex using SRWLOCK on Windows so vise-luau.asi keeps strictly
// KERNEL32.dll-only static imports and avoids DLL unload destructor ordering issues.
class LightweightMutex {
public:
    void lock() noexcept
    {
#ifdef _WIN32
        ::AcquireSRWLockExclusive(&lock_);
#else
        lock_.lock();
#endif
    }

    void unlock() noexcept
    {
#ifdef _WIN32
        ::ReleaseSRWLockExclusive(&lock_);
#else
        lock_.unlock();
#endif
    }

private:
#ifdef _WIN32
    SRWLOCK lock_ = SRWLOCK_INIT;
#else
    std::mutex lock_;
#endif
};

class ScopedLock {
public:
    explicit ScopedLock(LightweightMutex& mutex) noexcept : mutex_(mutex) { mutex_.lock(); }
    ~ScopedLock() noexcept { mutex_.unlock(); }
    ScopedLock(const ScopedLock&) = delete;
    ScopedLock& operator=(const ScopedLock&) = delete;

private:
    LightweightMutex& mutex_;
};

// Case-insensitive ASCII Jenkins One-At-A-Time hash (RAGE engine convention).
uint32_t compute_joaat(std::string_view text) noexcept
{
    uint32_t hash = 0;
    for (char ch : text) {
        auto byte = static_cast<unsigned char>(ch);
        if (byte >= 'A' && byte <= 'Z')
            byte = static_cast<unsigned char>(byte - 'A' + 'a');
        hash += static_cast<uint32_t>(byte);
        hash += (hash << 10u);
        hash ^= (hash >> 6u);
    }
    hash += (hash << 3u);
    hash ^= (hash >> 11u);
    hash += (hash << 15u);
    return hash;
}

int hex_digit(char ch) noexcept
{
    if (ch >= '0' && ch <= '9')
        return ch - '0';
    if (ch >= 'a' && ch <= 'f')
        return 10 + (ch - 'a');
    if (ch >= 'A' && ch <= 'F')
        return 10 + (ch - 'A');
    return -1;
}

bool parse_hex_u64(std::string_view raw, uint64_t& out) noexcept
{
    if (raw.size() < 3u || raw[0] != '0' || (raw[1] != 'x' && raw[1] != 'X'))
        return false;
    const std::size_t hex_len = raw.size() - 2u;
    if (hex_len == 0u || hex_len > 16u)
        return false;
    uint64_t value = 0;
    for (std::size_t i = 2u; i < raw.size(); ++i) {
        const int digit = hex_digit(raw[i]);
        if (digit < 0)
            return false;
        value = (value << 4u) | static_cast<uint64_t>(digit);
    }
    out = value;
    return true;
}

bool parse_u64_string(std::string_view raw, uint64_t& out) noexcept
{
    if (raw.empty())
        return false;
    if (raw.size() >= 2u && raw[0] == '0' && (raw[1] == 'x' || raw[1] == 'X'))
        return parse_hex_u64(raw, out);
    uint64_t value = 0;
    for (char ch : raw) {
        if (ch < '0' || ch > '9')
            return false;
        const auto digit = static_cast<uint64_t>(ch - '0');
        if (value > (std::numeric_limits<uint64_t>::max() - digit) / 10u)
            return false;
        value = value * 10u + digit;
    }
    out = value;
    return true;
}

bool parse_i64_string(std::string_view raw, int64_t& out) noexcept
{
    if (raw.empty())
        return false;
    if (raw[0] == '-') {
        uint64_t mag = 0;
        if (!parse_u64_string(raw.substr(1u), mag))
            return false;
        constexpr uint64_t max_neg =
            static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) + 1u;
        if (mag > max_neg)
            return false;
        out = static_cast<int64_t>(0u - mag);
        return true;
    }
    if (raw.size() >= 2u && raw[0] == '0' && (raw[1] == 'x' || raw[1] == 'X')) {
        uint64_t bits = 0;
        if (!parse_hex_u64(raw, bits))
            return false;
        out = static_cast<int64_t>(bits);
        return true;
    }
    uint64_t mag = 0;
    if (!parse_u64_string(raw, mag) ||
        mag > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        return false;
    }
    out = static_cast<int64_t>(mag);
    return true;
}

void format_hex_u64(uint64_t value, std::array<char, 18>& out) noexcept
{
    static constexpr char digits[] = "0123456789ABCDEF";
    out[0] = '0';
    out[1] = 'x';
    for (std::size_t i = 0; i < 16u; ++i) {
        const auto shift = static_cast<unsigned>((15u - i) * 4u);
        out[2u + i] = digits[(value >> shift) & 0x0Fu];
    }
}

std::string_view trim_ascii(std::string_view text) noexcept
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
        text.remove_prefix(1u);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t'))
        text.remove_suffix(1u);
    return text;
}

// Marshaled slot types for vise.native.call / vise.native.interface_call.
// Notes on 64-bit precision:
//   - i32 / u32 / f32 / i64 return Lua numbers (exact for all 32-bit integers and <= 2^53).
//   - u64 returns an uppercase "0x%016llX" hex string (100% lossless, consistent with resolve()).
//   - h / handle spans 2 consecutive 64-bit slots (16-byte raw Lua string, lossless).
//   - v3 / vec3 spans 2 consecutive 64-bit slots (lo = x|y<<32, hi = z|0<<32; 3 Lua numbers).
enum class NativeSlotType : uint8_t {
    i32,
    u32,
    boolean,
    f32,
    i64,
    u64,
    handle,
    vec3,
};

struct ParsedSignature {
    std::array<NativeSlotType, VISE_NATIVE_MAX_ARGS> args{};
    std::size_t arg_type_count = 0;
    std::size_t arg_slot_count = 0;
    std::size_t arg_lua_count = 0;

    std::array<NativeSlotType, VISE_NATIVE_MAX_RETURNS> rets{};
    std::size_t ret_type_count = 0;
    std::size_t ret_slot_count = 0;
    std::size_t ret_lua_count = 0;
};

bool parse_slot_type(std::string_view token, NativeSlotType& out, std::size_t& out_slots,
                     std::size_t& out_lua_values) noexcept
{
    if (token == "i32") {
        out = NativeSlotType::i32;
        out_slots = 1u;
        out_lua_values = 1u;
        return true;
    }
    if (token == "u32") {
        out = NativeSlotType::u32;
        out_slots = 1u;
        out_lua_values = 1u;
        return true;
    }
    if (token == "b" || token == "bool") {
        out = NativeSlotType::boolean;
        out_slots = 1u;
        out_lua_values = 1u;
        return true;
    }
    if (token == "f32") {
        out = NativeSlotType::f32;
        out_slots = 1u;
        out_lua_values = 1u;
        return true;
    }
    if (token == "i64") {
        out = NativeSlotType::i64;
        out_slots = 1u;
        out_lua_values = 1u;
        return true;
    }
    if (token == "u64") {
        out = NativeSlotType::u64;
        out_slots = 1u;
        out_lua_values = 1u;
        return true;
    }
    if (token == "h" || token == "handle") {
        out = NativeSlotType::handle;
        out_slots = 2u;
        out_lua_values = 1u;
        return true;
    }
    if (token == "v3" || token == "vec3") {
        out = NativeSlotType::vec3;
        out_slots = 2u;
        out_lua_values = 3u;
        return true;
    }
    return false;
}

template <std::size_t MaxSlots>
bool parse_type_list(std::string_view list, std::array<NativeSlotType, MaxSlots>& out_types,
                     std::size_t& out_type_count, std::size_t& out_slot_count,
                     std::size_t& out_lua_count, const char*& err_msg) noexcept
{
    out_type_count = 0;
    out_slot_count = 0;
    out_lua_count = 0;
    list = trim_ascii(list);
    if (list.empty())
        return true;

    std::size_t pos = 0;
    while (true) {
        const std::size_t comma = list.find(',', pos);
        const std::string_view token = trim_ascii(
            comma == std::string_view::npos ? list.substr(pos) : list.substr(pos, comma - pos));
        if (token.empty()) {
            err_msg = "empty type token in native signature";
            return false;
        }
        NativeSlotType type{};
        std::size_t slots = 0;
        std::size_t lua_values = 0;
        if (!parse_slot_type(token, type, slots, lua_values)) {
            err_msg = "unknown type in native signature";
            return false;
        }
        if (out_slot_count + slots > MaxSlots || out_type_count >= MaxSlots) {
            err_msg = "native signature exceeds slot capacity";
            return false;
        }
        out_types[out_type_count++] = type;
        out_slot_count += slots;
        out_lua_count += lua_values;

        if (comma == std::string_view::npos)
            break;
        pos = comma + 1u;
    }
    return true;
}

bool parse_signature(std::string_view sig, ParsedSignature& out, const char*& err_msg) noexcept
{
    const std::size_t arrow = sig.find("->");
    if (arrow == std::string_view::npos) {
        err_msg = "native signature must contain '->'";
        return false;
    }
    if (!parse_type_list(sig.substr(0, arrow), out.args, out.arg_type_count, out.arg_slot_count,
                         out.arg_lua_count, err_msg)) {
        return false;
    }
    if (!parse_type_list(sig.substr(arrow + 2u), out.rets, out.ret_type_count, out.ret_slot_count,
                         out.ret_lua_count, err_msg)) {
        return false;
    }
    return true;
}

// Dynamically resolve user32!GetAsyncKeyState so vise-luau.asi keeps strictly
// KERNEL32.dll-only static imports on Windows.
bool is_virtual_key_down(int vk) noexcept
{
#ifdef _WIN32
    using GetAsyncKeyStateFn = SHORT(WINAPI*)(int);
    const HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    if (!user32)
        return false;
    const auto fn =
        reinterpret_cast<GetAsyncKeyStateFn>(::GetProcAddress(user32, "GetAsyncKeyState"));
    if (!fn)
        return false;
    return (fn(vk) & 0x8000) != 0;
#else
    (void)vk;
    return false;
#endif
}

void open_library(lua_State* vm, const char* name, lua_CFunction loader)
{
    lua_pushcfunction(vm, loader, name);
    lua_pushstring(vm, name);
    lua_call(vm, 1, 0);
}

float check_finite_float(lua_State* vm, int idx, const char* err_msg)
{
    const double val = luaL_checknumber(vm, idx);
    if (!std::isfinite(val))
        luaL_argerror(vm, idx, err_msg);
    return static_cast<float>(val);
}

float opt_finite_float(lua_State* vm, int idx, float fallback, const char* err_msg)
{
    if (lua_isnoneornil(vm, idx))
        return fallback;
    return check_finite_float(vm, idx, err_msg);
}

uint32_t parse_ui_color_target(lua_State* vm, int idx)
{
    const int arg_type = lua_type(vm, idx);
    if (arg_type == LUA_TNUMBER) {
        const double num = lua_tonumber(vm, idx);
        if (!std::isfinite(num) || std::trunc(num) != num || num < 0.0 ||
            num > static_cast<double>(VISE_LUAU_UI_COLOR_TITLE_BG)) {
            luaL_argerror(vm, idx, "UI color target id must be 0..5");
        }
        return static_cast<uint32_t>(num);
    }
    if (arg_type == LUA_TSTRING) {
        std::size_t len = 0;
        const char* name = lua_tolstring(vm, idx, &len);
        const std::string_view key(name, len);
        if (key == "window_bg")
            return VISE_LUAU_UI_COLOR_WINDOW_BG;
        if (key == "text")
            return VISE_LUAU_UI_COLOR_TEXT;
        if (key == "button")
            return VISE_LUAU_UI_COLOR_BUTTON;
        if (key == "button_hover")
            return VISE_LUAU_UI_COLOR_BUTTON_HOVER;
        if (key == "border")
            return VISE_LUAU_UI_COLOR_BORDER;
        if (key == "title_bg")
            return VISE_LUAU_UI_COLOR_TITLE_BG;
        luaL_argerror(vm, idx, "unknown UI color target");
    }
    luaL_typeerror(vm, idx, "number or string");
}

float read_opt_table_float(lua_State* vm, int table_idx, const char* field, float fallback)
{
    lua_getfield(vm, table_idx, field);
    if (lua_isnil(vm, -1)) {
        lua_pop(vm, 1);
        return fallback;
    }
    if (!lua_isnumber(vm, -1)) {
        lua_pop(vm, 1);
        luaL_errorL(vm, "window option '%s' must be a finite number", field);
    }
    const double val = lua_tonumber(vm, -1);
    lua_pop(vm, 1);
    if (!std::isfinite(val))
        luaL_errorL(vm, "window option '%s' must be a finite number", field);
    return static_cast<float>(val);
}

bool read_opt_table_bool(lua_State* vm, int table_idx, const char* field)
{
    lua_getfield(vm, table_idx, field);
    if (lua_isnil(vm, -1)) {
        lua_pop(vm, 1);
        return false;
    }
    if (!lua_isboolean(vm, -1)) {
        lua_pop(vm, 1);
        luaL_errorL(vm, "window option '%s' must be a boolean", field);
    }
    const bool result = lua_toboolean(vm, -1) != 0;
    lua_pop(vm, 1);
    return result;
}

bool read_color_channel(lua_State* vm, int table_idx, const char* key, int index,
                        bool optional, float fallback, float& out)
{
    lua_getfield(vm, table_idx, key);
    if (lua_isnil(vm, -1)) {
        lua_pop(vm, 1);
        lua_rawgeti(vm, table_idx, index);
    }
    if (lua_isnil(vm, -1)) {
        lua_pop(vm, 1);
        if (optional) {
            out = fallback;
            return true;
        }
        return false;
    }
    if (!lua_isnumber(vm, -1)) {
        lua_pop(vm, 1);
        return false;
    }
    const double val = lua_tonumber(vm, -1);
    lua_pop(vm, 1);
    if (!std::isfinite(val))
        return false;
    out = static_cast<float>(val);
    return true;
}

bool read_opt_bg_color(lua_State* vm, int table_idx, std::array<float, 4>& rgba)
{
    lua_getfield(vm, table_idx, "bg");
    if (lua_isnil(vm, -1)) {
        lua_pop(vm, 1);
        return false;
    }
    if (!lua_istable(vm, -1)) {
        lua_pop(vm, 1);
        luaL_errorL(vm, "window option 'bg' must be a {r, g, b, a} table");
    }
    const int bg_idx = lua_gettop(vm);
    const bool ok = read_color_channel(vm, bg_idx, "r", 1, false, 0.0f, rgba[0]) &&
                    read_color_channel(vm, bg_idx, "g", 2, false, 0.0f, rgba[1]) &&
                    read_color_channel(vm, bg_idx, "b", 3, false, 0.0f, rgba[2]) &&
                    read_color_channel(vm, bg_idx, "a", 4, true, 1.0f, rgba[3]);
    lua_pop(vm, 1);
    if (!ok)
        luaL_errorL(vm, "window option 'bg' requires finite numeric r, g, b[, a]");
    return true;
}

struct FreeDeleter {
    void operator()(char* ptr) const noexcept
    {
        std::free(ptr);
    }
};

struct LuaStateDeleter {
    void operator()(lua_State* vm) const noexcept
    {
        lua_close(vm);
    }
};

class Script {
public:
    Script(vise::Host host, const std::optional<vise_luau_ui_bridge_v1>* ui_bridge_slot)
        : host_(host), ui_bridge_slot_(ui_bridge_slot),
          vm_(lua_newstate(allocate, this))
    {
        menu_handlers_.fill(LUA_NOREF);
        hud_handlers_.fill(LUA_NOREF);
    }

    bool load(const std::string& source, const char* chunk = "=offline Luau");
    void tick(double dt);
    void dispatch_ui(bool overlay_open, const vise_luau_ui_bridge_v1& bridge);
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
    static int joaat(lua_State*);
    static int native_available(lua_State*);
    static int native_resolve(lua_State*);
    static int native_handle_valid(lua_State*);
    static int native_call(lua_State*);
    static int native_interface_call(lua_State*);
    static int input_is_key_down(lua_State*);
    static int ui_available(lua_State*);
    static int ui_on_menu(lua_State*);
    static int ui_on_hud(lua_State*);
    static int ui_window(lua_State*);
    static int ui_text(lua_State*);
    static int ui_button(lua_State*);
    static int ui_checkbox(lua_State*);
    static int ui_slider_float(lua_State*);
    static int ui_slider_int(lua_State*);
    static int ui_separator(lua_State*);
    static int ui_same_line(lua_State*);
    static int ui_push_color(lua_State*);
    static int ui_pop_color(lua_State*);
    static int ui_draw_rect(lua_State*);
    static int ui_draw_text(lua_State*);
    static int ui_draw_line(lua_State*);
    static int prepare_thread(lua_State*);
    const vise_luau_ui_bridge_v1& require_ui_bridge(lua_State* vm, const char* fn_name) const;
    void step(Handler& handler, double dt);
    void run_ui_handler(int& handler_ref, const vise_luau_ui_bridge_v1& bridge);
    void release_thread(Handler& handler);
    void report(lua_State* vm, std::string_view phase);
    void reset_execution() noexcept;

    vise::Host host_;
    const std::optional<vise_luau_ui_bridge_v1>* ui_bridge_slot_ = nullptr;
    const vise_luau_ui_bridge_v1* ui_bridge_active_ = nullptr;
    std::size_t used_ = 0;
    bool allocation_denied_ = false;
    std::unique_ptr<lua_State, LuaStateDeleter> vm_;
    std::array<Handler, handler_limit> handlers_{};
    std::size_t handler_count_ = 0;
    std::array<int, handler_limit> menu_handlers_{};
    std::size_t menu_handler_count_ = 0;
    std::array<int, handler_limit> hud_handlers_{};
    std::size_t hud_handler_count_ = 0;
    Handler* current_ = nullptr;
    unsigned interrupts_ = 0;
    int color_stack_depth_ = 0;
    bool loading_ = true;
    std::array<LogLine, log_limit> init_logs_{};
    std::size_t init_log_count_ = 0;
    std::size_t tick_log_count_ = 0;
    std::size_t ui_log_count_ = 0;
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
        luaL_errorL(vm, "Luau execution budget exceeded");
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
    const std::unique_ptr<char, FreeDeleter> bytecode(
        luau_compile(source.data(), source.size(), nullptr, &length));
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
    open_library(vm, "", luaopen_base);
    // Keep host log sink as the sole output channel.
    lua_pushnil(vm);
    lua_setglobal(vm, "print");
    open_library(vm, LUA_MATHLIBNAME, luaopen_math);
    open_library(vm, LUA_STRLIBNAME, luaopen_string);
    open_library(vm, LUA_TABLIBNAME, luaopen_table);
    open_library(vm, LUA_BITLIBNAME, luaopen_bit32);

    lua_createtable(vm, 0, 7);
    lua_pushcfunction(vm, log, "vise.log");
    lua_setfield(vm, -2, "log");
    lua_pushcfunction(vm, register_tick, "vise.on_tick");
    lua_setfield(vm, -2, "on_tick");
    lua_pushcfunction(vm, wait, "WAIT");
    lua_pushvalue(vm, -1);
    lua_setglobal(vm, "WAIT");
    lua_setfield(vm, -2, "wait");
    lua_pushcfunction(vm, joaat, "vise.joaat");
    lua_setfield(vm, -2, "joaat");

    lua_createtable(vm, 0, 5);
    lua_pushcfunction(vm, native_available, "vise.native.available");
    lua_setfield(vm, -2, "available");
    lua_pushcfunction(vm, native_resolve, "vise.native.resolve");
    lua_setfield(vm, -2, "resolve");
    lua_pushcfunction(vm, native_handle_valid, "vise.native.handle_valid");
    lua_setfield(vm, -2, "handle_valid");
    lua_pushcfunction(vm, native_call, "vise.native.call");
    lua_setfield(vm, -2, "call");
    lua_pushcfunction(vm, native_interface_call, "vise.native.interface_call");
    lua_setfield(vm, -2, "interface_call");
    lua_setreadonly(vm, -1, true);
    lua_setfield(vm, -2, "native");

    lua_createtable(vm, 0, 1);
    lua_pushcfunction(vm, input_is_key_down, "vise.input.is_key_down");
    lua_setfield(vm, -2, "is_key_down");
    lua_setreadonly(vm, -1, true);
    lua_setfield(vm, -2, "input");

    lua_createtable(vm, 0, 16);
    lua_pushcfunction(vm, ui_available, "vise.ui.available");
    lua_setfield(vm, -2, "available");
    lua_pushcfunction(vm, ui_on_menu, "vise.ui.on_menu");
    lua_setfield(vm, -2, "on_menu");
    lua_pushcfunction(vm, ui_on_hud, "vise.ui.on_hud");
    lua_setfield(vm, -2, "on_hud");
    lua_pushcfunction(vm, ui_window, "vise.ui.window");
    lua_setfield(vm, -2, "window");
    lua_pushcfunction(vm, ui_text, "vise.ui.text");
    lua_setfield(vm, -2, "text");
    lua_pushcfunction(vm, ui_button, "vise.ui.button");
    lua_setfield(vm, -2, "button");
    lua_pushcfunction(vm, ui_checkbox, "vise.ui.checkbox");
    lua_setfield(vm, -2, "checkbox");
    lua_pushcfunction(vm, ui_slider_float, "vise.ui.slider_float");
    lua_setfield(vm, -2, "slider_float");
    lua_pushcfunction(vm, ui_slider_int, "vise.ui.slider_int");
    lua_setfield(vm, -2, "slider_int");
    lua_pushcfunction(vm, ui_separator, "vise.ui.separator");
    lua_setfield(vm, -2, "separator");
    lua_pushcfunction(vm, ui_same_line, "vise.ui.same_line");
    lua_setfield(vm, -2, "same_line");
    lua_pushcfunction(vm, ui_push_color, "vise.ui.push_color");
    lua_setfield(vm, -2, "push_color");
    lua_pushcfunction(vm, ui_pop_color, "vise.ui.pop_color");
    lua_setfield(vm, -2, "pop_color");
    lua_pushcfunction(vm, ui_draw_rect, "vise.ui.draw_rect");
    lua_setfield(vm, -2, "draw_rect");
    lua_pushcfunction(vm, ui_draw_text, "vise.ui.draw_text");
    lua_setfield(vm, -2, "draw_text");
    lua_pushcfunction(vm, ui_draw_line, "vise.ui.draw_line");
    lua_setfield(vm, -2, "draw_line");
    lua_setreadonly(vm, -1, true);
    lua_setfield(vm, -2, "ui");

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
    } else if (self.ui_bridge_active_ != nullptr) {
        if (self.ui_log_count_ < log_limit) {
            ++self.ui_log_count_;
            self.host_.log(VISE_LOG_INFO, std::string_view(text, length));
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
        luaL_errorL(vm, "register tick handlers during initialization");
    if (self.handler_count_ == self.handlers_.size())
        luaL_errorL(vm, "Luau tick handler limit exceeded");

    self.handlers_[self.handler_count_].function = lua_ref(vm, 1);
    ++self.handler_count_;
    return 0;
}

int Script::wait(lua_State* vm)
{
    auto* handler = script(vm).current_;
    if (!handler || handler->thread != vm)
        luaL_errorL(vm, "WAIT requires a running tick handler");
    const auto milliseconds = luaL_checknumber(vm, 1);
    if (!std::isfinite(milliseconds) || milliseconds < 0 || milliseconds > 60000)
        luaL_errorL(vm, "WAIT expects 0 to 60000 milliseconds");

    handler->remaining = milliseconds / 1000.0;
    return lua_yield(vm, 0);
}

int Script::joaat(lua_State* vm)
{
    std::size_t length = 0;
    const char* text = luaL_checklstring(vm, 1, &length);
    const uint32_t hash = compute_joaat(std::string_view(text, length));
    lua_pushnumber(vm, static_cast<double>(hash));
    return 1;
}

int Script::native_available(lua_State* vm)
{
    lua_pushboolean(vm, script(vm).host_.has_natives() ? 1 : 0);
    return 1;
}

int Script::native_resolve(lua_State* vm)
{
    std::size_t length = 0;
    const char* name = luaL_checklstring(vm, 1, &length);
    uint64_t hash = 0;
    if (script(vm).host_.resolve_native_name(std::string_view(name, length), &hash) != VISE_OK) {
        lua_pushnil(vm);
        return 1;
    }
    std::array<char, 18> hex{};
    format_hex_u64(hash, hex);
    lua_pushlstring(vm, hex.data(), hex.size());
    return 1;
}

int Script::native_handle_valid(lua_State* vm)
{
    if (lua_type(vm, 1) != LUA_TSTRING) {
        lua_pushboolean(vm, 0);
        return 1;
    }
    std::size_t length = 0;
    const char* bytes = lua_tolstring(vm, 1, &length);
    if (length != 16u || !bytes) {
        lua_pushboolean(vm, 0);
        return 1;
    }
    bool non_zero = false;
    for (std::size_t i = 0; i < 16u; ++i) {
        if (bytes[i] != 0) {
            non_zero = true;
            break;
        }
    }
    lua_pushboolean(vm, non_zero ? 1 : 0);
    return 1;
}

void pack_native_args(lua_State* vm, const ParsedSignature& sig, int first_arg,
                      vise::NativeCall& call)
{
    const int provided = lua_gettop(vm) - (first_arg - 1);
    if (provided != static_cast<int>(sig.arg_lua_count)) {
        luaL_errorL(vm, "native signature expects %d arguments, got %d",
                   static_cast<int>(sig.arg_lua_count), provided);
    }

    int arg_idx = first_arg;
    for (std::size_t i = 0; i < sig.arg_type_count; ++i) {
        switch (sig.args[i]) {
        case NativeSlotType::i32: {
            const double val = luaL_checknumber(vm, arg_idx);
            if (!std::isfinite(val) || val < -2147483648.0 || val > 2147483647.0)
                luaL_argerror(vm, arg_idx, "i32 argument out of range");
            call.push_i32(static_cast<int32_t>(val));
            arg_idx += 1;
            break;
        }
        case NativeSlotType::u32: {
            const double val = luaL_checknumber(vm, arg_idx);
            if (!std::isfinite(val) || val < 0.0 || val > 4294967295.0)
                luaL_argerror(vm, arg_idx, "u32 argument out of range");
            call.push_u32(static_cast<uint32_t>(val));
            arg_idx += 1;
            break;
        }
        case NativeSlotType::boolean: {
            call.push_bool(luaL_checkboolean(vm, arg_idx) != 0);
            arg_idx += 1;
            break;
        }
        case NativeSlotType::f32: {
            const double val = luaL_checknumber(vm, arg_idx);
            call.push_f32(static_cast<float>(val));
            arg_idx += 1;
            break;
        }
        case NativeSlotType::i64: {
            const int arg_type = lua_type(vm, arg_idx);
            if (arg_type == LUA_TSTRING) {
                std::size_t len = 0;
                const char* text = lua_tolstring(vm, arg_idx, &len);
                int64_t parsed = 0;
                if (!parse_i64_string(std::string_view(text, len), parsed))
                    luaL_argerror(vm, arg_idx, "invalid i64 string");
                call.push_i64(parsed);
            } else if (arg_type == LUA_TNUMBER) {
                const double val = lua_tonumber(vm, arg_idx);
                if (!std::isfinite(val) || val < -9223372036854775808.0 ||
                    val >= 9223372036854775808.0) {
                    luaL_argerror(vm, arg_idx, "i64 argument out of range");
                }
                call.push_i64(static_cast<int64_t>(val));
            } else {
                luaL_typeerror(vm, arg_idx, "number or string");
            }
            arg_idx += 1;
            break;
        }
        case NativeSlotType::u64: {
            const int arg_type = lua_type(vm, arg_idx);
            if (arg_type == LUA_TSTRING) {
                std::size_t len = 0;
                const char* text = lua_tolstring(vm, arg_idx, &len);
                uint64_t parsed = 0;
                if (!parse_u64_string(std::string_view(text, len), parsed))
                    luaL_argerror(vm, arg_idx, "invalid u64 string");
                call.push_u64(parsed);
            } else if (arg_type == LUA_TNUMBER) {
                const double val = lua_tonumber(vm, arg_idx);
                if (!std::isfinite(val) || val < 0.0 || val >= 18446744073709551616.0)
                    luaL_argerror(vm, arg_idx, "u64 argument out of range");
                call.push_u64(static_cast<uint64_t>(val));
            } else {
                luaL_typeerror(vm, arg_idx, "number or string");
            }
            arg_idx += 1;
            break;
        }
        case NativeSlotType::handle: {
            std::size_t len = 0;
            const char* bytes = luaL_checklstring(vm, arg_idx, &len);
            if (len != 16u)
                luaL_argerror(vm, arg_idx, "handle must be a 16-byte string");
            uint64_t lo = 0;
            uint64_t hi = 0;
            std::memcpy(&lo, bytes, sizeof(lo));
            std::memcpy(&hi, bytes + sizeof(lo), sizeof(hi));
            call.push_handle({lo, hi});
            arg_idx += 1;
            break;
        }
        case NativeSlotType::vec3: {
            const auto x = static_cast<float>(luaL_checknumber(vm, arg_idx));
            const auto y = static_cast<float>(luaL_checknumber(vm, arg_idx + 1));
            const auto z = static_cast<float>(luaL_checknumber(vm, arg_idx + 2));
            call.push_vec3({x, y, z});
            arg_idx += 3;
            break;
        }
        }
    }
}

int push_native_returns(lua_State* vm, const ParsedSignature& sig, const vise::NativeCall& call)
{
    if (sig.ret_lua_count > 0u)
        luaL_checkstack(vm, static_cast<int>(sig.ret_lua_count), "native return stack");

    uint32_t slot = 0;
    for (std::size_t i = 0; i < sig.ret_type_count; ++i) {
        switch (sig.rets[i]) {
        case NativeSlotType::i32:
            lua_pushnumber(vm, static_cast<double>(call.return_i32(slot)));
            slot += 1u;
            break;
        case NativeSlotType::u32:
            lua_pushnumber(vm, static_cast<double>(static_cast<uint32_t>(call.return_u64(slot))));
            slot += 1u;
            break;
        case NativeSlotType::boolean:
            lua_pushboolean(vm, call.return_bool(slot) ? 1 : 0);
            slot += 1u;
            break;
        case NativeSlotType::f32:
            lua_pushnumber(vm, static_cast<double>(call.return_f32(slot)));
            slot += 1u;
            break;
        case NativeSlotType::i64:
            lua_pushnumber(vm, static_cast<double>(static_cast<int64_t>(call.return_u64(slot))));
            slot += 1u;
            break;
        case NativeSlotType::u64: {
            std::array<char, 18> hex{};
            format_hex_u64(call.return_u64(slot), hex);
            lua_pushlstring(vm, hex.data(), hex.size());
            slot += 1u;
            break;
        }
        case NativeSlotType::handle: {
            const vise::NativeHandle handle = call.return_handle(slot);
            char bytes[16]{};
            std::memcpy(bytes, &handle.lo, sizeof(handle.lo));
            std::memcpy(bytes + sizeof(handle.lo), &handle.hi, sizeof(handle.hi));
            lua_pushlstring(vm, bytes, sizeof(bytes));
            slot += 2u;
            break;
        }
        case NativeSlotType::vec3: {
            const vise::Vec3 v = call.return_vec3(slot);
            lua_pushnumber(vm, static_cast<double>(v.x));
            lua_pushnumber(vm, static_cast<double>(v.y));
            lua_pushnumber(vm, static_cast<double>(v.z));
            slot += 2u;
            break;
        }
        }
    }
    return static_cast<int>(sig.ret_lua_count);
}

int Script::native_call(lua_State* vm)
{
    auto& self = script(vm);

    std::size_t target_len = 0;
    const char* target_str = luaL_checklstring(vm, 1, &target_len);
    const std::string_view target(target_str, target_len);
    if (target.empty())
        luaL_argerror(vm, 1, "native target must not be empty");

    std::size_t sig_len = 0;
    const char* sig_str = luaL_checklstring(vm, 2, &sig_len);

    ParsedSignature sig{};
    const char* parse_err = nullptr;
    if (!parse_signature(std::string_view(sig_str, sig_len), sig, parse_err))
        luaL_argerror(vm, 2, parse_err);

    vise::NativeCall call{};
    pack_native_args(vm, sig, 3, call);

    uint64_t hash = 0;
    if (target.size() >= 2u && target[0] == '0' && (target[1] == 'x' || target[1] == 'X')) {
        if (!parse_hex_u64(target, hash) || hash == 0u)
            luaL_argerror(vm, 1, "invalid 64-bit hex native hash");
    } else {
        const vise_status_t resolve_status = self.host_.resolve_native_name(target, &hash);
        if (resolve_status != VISE_OK) {
            luaL_errorL(vm, "vise.native.call resolve failed: %s",
                       vise_status_name(resolve_status));
        }
    }

    if (self.loading_ || !self.current_)
        luaL_errorL(vm, "vise.native.call failed: %s", vise_status_name(VISE_ERR_UNAVAILABLE));

    const vise_status_t status = self.host_.invoke_native(hash, call);
    if (status != VISE_OK)
        luaL_errorL(vm, "vise.native.call failed: %s", vise_status_name(status));

    return push_native_returns(vm, sig, call);
}

int Script::native_interface_call(lua_State* vm)
{
    auto& self = script(vm);

    const double type_id_num = luaL_checknumber(vm, 1);
    if (!std::isfinite(type_id_num) || type_id_num < 0.0 || type_id_num > 4294967295.0 ||
        std::trunc(type_id_num) != type_id_num) {
        luaL_argerror(vm, 1, "type_id must be a uint32");
    }
    const double slot_num = luaL_checknumber(vm, 2);
    if (!std::isfinite(slot_num) || slot_num < 0.0 || slot_num > 4294967295.0 ||
        std::trunc(slot_num) != slot_num) {
        luaL_argerror(vm, 2, "method_slot must be a uint32");
    }

    std::size_t sig_len = 0;
    const char* sig_str = luaL_checklstring(vm, 3, &sig_len);

    ParsedSignature sig{};
    const char* parse_err = nullptr;
    if (!parse_signature(std::string_view(sig_str, sig_len), sig, parse_err))
        luaL_argerror(vm, 3, parse_err);

    vise::NativeCall call{};
    pack_native_args(vm, sig, 4, call);

    if (self.loading_ || !self.current_) {
        luaL_errorL(vm, "vise.native.interface_call failed: %s",
                   vise_status_name(VISE_ERR_UNAVAILABLE));
    }

    const vise_status_t status = self.host_.invoke_interface(
        static_cast<uint32_t>(type_id_num), static_cast<uint32_t>(slot_num), call);
    if (status != VISE_OK)
        luaL_errorL(vm, "vise.native.interface_call failed: %s", vise_status_name(status));

    return push_native_returns(vm, sig, call);
}

int Script::input_is_key_down(lua_State* vm)
{
    const double vk = luaL_checknumber(vm, 1);
    if (!std::isfinite(vk) || vk < 0.0 || vk > 255.0) {
        lua_pushboolean(vm, 0);
        return 1;
    }
    lua_pushboolean(vm, is_virtual_key_down(static_cast<int>(vk)) ? 1 : 0);
    return 1;
}

const vise_luau_ui_bridge_v1& Script::require_ui_bridge(lua_State* vm, const char* fn_name) const
{
    if (!ui_bridge_active_)
        luaL_errorL(vm, "vise.ui.%s requires an active UI callback", fn_name);
    return *ui_bridge_active_;
}

int Script::ui_available(lua_State* vm)
{
    const auto& self = script(vm);
    const bool available = self.ui_bridge_slot_ != nullptr && self.ui_bridge_slot_->has_value();
    lua_pushboolean(vm, available ? 1 : 0);
    return 1;
}

int Script::ui_on_menu(lua_State* vm)
{
    auto& self = script(vm);
    luaL_checktype(vm, 1, LUA_TFUNCTION);
    if (!self.loading_)
        luaL_errorL(vm, "register UI menu handlers during initialization");
    if (self.menu_handler_count_ == self.menu_handlers_.size())
        luaL_errorL(vm, "Luau UI handler limit exceeded");

    self.menu_handlers_[self.menu_handler_count_++] = lua_ref(vm, 1);
    return 0;
}

int Script::ui_on_hud(lua_State* vm)
{
    auto& self = script(vm);
    luaL_checktype(vm, 1, LUA_TFUNCTION);
    if (!self.loading_)
        luaL_errorL(vm, "register UI HUD handlers during initialization");
    if (self.hud_handler_count_ == self.hud_handlers_.size())
        luaL_errorL(vm, "Luau UI handler limit exceeded");

    self.hud_handlers_[self.hud_handler_count_++] = lua_ref(vm, 1);
    return 0;
}

int Script::ui_window(lua_State* vm)
{
    auto& self = script(vm);
    const auto& bridge = self.require_ui_bridge(vm, "window");
    const char* title = luaL_checkstring(vm, 1);
    luaL_checktype(vm, 2, LUA_TFUNCTION);

    float x = -1.0f;
    float y = -1.0f;
    float w = -1.0f;
    float h = -1.0f;
    uint32_t flags = VISE_LUAU_UI_WINDOW_NONE;
    bool has_bg = false;
    std::array<float, 4> bg{0.0f, 0.0f, 0.0f, 1.0f};

    if (!lua_isnoneornil(vm, 3)) {
        luaL_checktype(vm, 3, LUA_TTABLE);
        x = read_opt_table_float(vm, 3, "x", x);
        y = read_opt_table_float(vm, 3, "y", y);
        w = read_opt_table_float(vm, 3, "w", w);
        h = read_opt_table_float(vm, 3, "h", h);
        if (read_opt_table_bool(vm, 3, "no_title"))
            flags |= VISE_LUAU_UI_WINDOW_NO_TITLE;
        if (read_opt_table_bool(vm, 3, "no_resize"))
            flags |= VISE_LUAU_UI_WINDOW_NO_RESIZE;
        if (read_opt_table_bool(vm, 3, "no_move"))
            flags |= VISE_LUAU_UI_WINDOW_NO_MOVE;
        if (read_opt_table_bool(vm, 3, "no_bg"))
            flags |= VISE_LUAU_UI_WINDOW_NO_BG;
        if (read_opt_table_bool(vm, 3, "auto_resize"))
            flags |= VISE_LUAU_UI_WINDOW_AUTO_RESIZE;
        has_bg = read_opt_bg_color(vm, 3, bg);
    }

    const int depth_before_bg = self.color_stack_depth_;
    bool pushed_bg = false;
    if (has_bg && bridge.push_color) {
        if (self.color_stack_depth_ >= color_stack_limit)
            luaL_errorL(vm, "UI color stack overflow");
        bridge.push_color(bridge.ctx, VISE_LUAU_UI_COLOR_WINDOW_BG, bg[0], bg[1], bg[2], bg[3]);
        ++self.color_stack_depth_;
        pushed_bg = true;
    }

    const int depth_after_bg = self.color_stack_depth_;
    const int open =
        bridge.begin_window ? bridge.begin_window(bridge.ctx, title, x, y, w, h, flags) : 0;

    int status = LUA_OK;
    if (open != 0) {
        lua_pushvalue(vm, 2);
        status = lua_pcall(vm, 0, 0, 0);
    }

    if (self.color_stack_depth_ > depth_after_bg) {
        const int leaked = self.color_stack_depth_ - depth_after_bg;
        if (bridge.pop_color)
            bridge.pop_color(bridge.ctx, leaked);
        self.color_stack_depth_ = depth_after_bg;
    }

    if (bridge.begin_window && bridge.end_window)
        bridge.end_window(bridge.ctx);

    if (pushed_bg && self.color_stack_depth_ > depth_before_bg) {
        if (bridge.pop_color)
            bridge.pop_color(bridge.ctx, 1);
        --self.color_stack_depth_;
    }

    if (status != LUA_OK)
        lua_error(vm);
    return 0;
}

int Script::ui_text(lua_State* vm)
{
    const auto& bridge = script(vm).require_ui_bridge(vm, "text");
    const char* text = luaL_checkstring(vm, 1);
    if (bridge.text)
        bridge.text(bridge.ctx, text);
    return 0;
}

int Script::ui_button(lua_State* vm)
{
    const auto& bridge = script(vm).require_ui_bridge(vm, "button");
    const char* label = luaL_checkstring(vm, 1);
    const int clicked = bridge.button ? bridge.button(bridge.ctx, label) : 0;
    lua_pushboolean(vm, clicked != 0 ? 1 : 0);
    return 1;
}

int Script::ui_checkbox(lua_State* vm)
{
    const auto& bridge = script(vm).require_ui_bridge(vm, "checkbox");
    const char* label = luaL_checkstring(vm, 1);
    int checked = luaL_checkboolean(vm, 2) != 0 ? 1 : 0;
    const int changed = bridge.checkbox ? bridge.checkbox(bridge.ctx, label, &checked) : 0;
    lua_pushboolean(vm, checked != 0 ? 1 : 0);
    lua_pushboolean(vm, changed != 0 ? 1 : 0);
    return 2;
}

int Script::ui_slider_float(lua_State* vm)
{
    const auto& bridge = script(vm).require_ui_bridge(vm, "slider_float");
    const char* label = luaL_checkstring(vm, 1);
    float value = check_finite_float(vm, 2, "slider_float value must be finite");
    const float min_v = check_finite_float(vm, 3, "slider_float min must be finite");
    const float max_v = check_finite_float(vm, 4, "slider_float max must be finite");
    const int changed =
        bridge.slider_float ? bridge.slider_float(bridge.ctx, label, &value, min_v, max_v) : 0;
    lua_pushnumber(vm, static_cast<double>(value));
    lua_pushboolean(vm, changed != 0 ? 1 : 0);
    return 2;
}

int Script::ui_slider_int(lua_State* vm)
{
    const auto& bridge = script(vm).require_ui_bridge(vm, "slider_int");
    const char* label = luaL_checkstring(vm, 1);
    const double val_d = luaL_checknumber(vm, 2);
    const double min_d = luaL_checknumber(vm, 3);
    const double max_d = luaL_checknumber(vm, 4);
    constexpr double kMinInt = static_cast<double>(std::numeric_limits<int>::min());
    constexpr double kMaxInt = static_cast<double>(std::numeric_limits<int>::max());
    if (!std::isfinite(val_d) || val_d < kMinInt || val_d > kMaxInt)
        luaL_argerror(vm, 2, "slider_int value out of range");
    if (!std::isfinite(min_d) || min_d < kMinInt || min_d > kMaxInt)
        luaL_argerror(vm, 3, "slider_int min out of range");
    if (!std::isfinite(max_d) || max_d < kMinInt || max_d > kMaxInt)
        luaL_argerror(vm, 4, "slider_int max out of range");

    int value = static_cast<int>(val_d);
    const int min_v = static_cast<int>(min_d);
    const int max_v = static_cast<int>(max_d);
    const int changed =
        bridge.slider_int ? bridge.slider_int(bridge.ctx, label, &value, min_v, max_v) : 0;
    lua_pushnumber(vm, static_cast<double>(value));
    lua_pushboolean(vm, changed != 0 ? 1 : 0);
    return 2;
}

int Script::ui_separator(lua_State* vm)
{
    const auto& bridge = script(vm).require_ui_bridge(vm, "separator");
    if (bridge.separator)
        bridge.separator(bridge.ctx);
    return 0;
}

int Script::ui_same_line(lua_State* vm)
{
    const auto& bridge = script(vm).require_ui_bridge(vm, "same_line");
    if (bridge.same_line)
        bridge.same_line(bridge.ctx);
    return 0;
}

int Script::ui_push_color(lua_State* vm)
{
    auto& self = script(vm);
    const auto& bridge = self.require_ui_bridge(vm, "push_color");
    const uint32_t target = parse_ui_color_target(vm, 1);
    const float r = check_finite_float(vm, 2, "color r must be finite");
    const float g = check_finite_float(vm, 3, "color g must be finite");
    const float b = check_finite_float(vm, 4, "color b must be finite");
    const float a = check_finite_float(vm, 5, "color a must be finite");
    if (self.color_stack_depth_ >= color_stack_limit)
        luaL_errorL(vm, "UI color stack overflow");
    if (bridge.push_color) {
        bridge.push_color(bridge.ctx, target, r, g, b, a);
        ++self.color_stack_depth_;
    }
    return 0;
}

int Script::ui_pop_color(lua_State* vm)
{
    auto& self = script(vm);
    const auto& bridge = self.require_ui_bridge(vm, "pop_color");
    int count = 1;
    if (!lua_isnoneornil(vm, 1)) {
        const double num = luaL_checknumber(vm, 1);
        if (!std::isfinite(num) || std::trunc(num) != num || num < 0.0 ||
            num > static_cast<double>(color_stack_limit)) {
            luaL_argerror(vm, 1, "pop_color count must be a non-negative integer");
        }
        count = static_cast<int>(num);
    }
    const int to_pop = std::min(count, self.color_stack_depth_);
    if (to_pop > 0 && bridge.pop_color) {
        bridge.pop_color(bridge.ctx, to_pop);
        self.color_stack_depth_ -= to_pop;
    }
    return 0;
}

int Script::ui_draw_rect(lua_State* vm)
{
    const auto& bridge = script(vm).require_ui_bridge(vm, "draw_rect");
    const float x = check_finite_float(vm, 1, "draw_rect x must be finite");
    const float y = check_finite_float(vm, 2, "draw_rect y must be finite");
    const float w = check_finite_float(vm, 3, "draw_rect w must be finite");
    const float h = check_finite_float(vm, 4, "draw_rect h must be finite");
    const float r = check_finite_float(vm, 5, "draw_rect r must be finite");
    const float g = check_finite_float(vm, 6, "draw_rect g must be finite");
    const float b = check_finite_float(vm, 7, "draw_rect b must be finite");
    const float a = check_finite_float(vm, 8, "draw_rect a must be finite");
    const float rounding = opt_finite_float(vm, 9, 0.0f, "draw_rect rounding must be finite");
    if (bridge.draw_rect)
        bridge.draw_rect(bridge.ctx, x, y, w, h, r, g, b, a, rounding);
    return 0;
}

int Script::ui_draw_text(lua_State* vm)
{
    const auto& bridge = script(vm).require_ui_bridge(vm, "draw_text");
    const float x = check_finite_float(vm, 1, "draw_text x must be finite");
    const float y = check_finite_float(vm, 2, "draw_text y must be finite");
    const char* text = luaL_checkstring(vm, 3);
    const float r = check_finite_float(vm, 4, "draw_text r must be finite");
    const float g = check_finite_float(vm, 5, "draw_text g must be finite");
    const float b = check_finite_float(vm, 6, "draw_text b must be finite");
    const float a = check_finite_float(vm, 7, "draw_text a must be finite");
    if (bridge.draw_text)
        bridge.draw_text(bridge.ctx, x, y, text, r, g, b, a);
    return 0;
}

int Script::ui_draw_line(lua_State* vm)
{
    const auto& bridge = script(vm).require_ui_bridge(vm, "draw_line");
    const float x1 = check_finite_float(vm, 1, "draw_line x1 must be finite");
    const float y1 = check_finite_float(vm, 2, "draw_line y1 must be finite");
    const float x2 = check_finite_float(vm, 3, "draw_line x2 must be finite");
    const float y2 = check_finite_float(vm, 4, "draw_line y2 must be finite");
    const float r = check_finite_float(vm, 5, "draw_line r must be finite");
    const float g = check_finite_float(vm, 6, "draw_line g must be finite");
    const float b = check_finite_float(vm, 7, "draw_line b must be finite");
    const float a = check_finite_float(vm, 8, "draw_line a must be finite");
    const float thickness = opt_finite_float(vm, 9, 1.0f, "draw_line thickness must be finite");
    if (bridge.draw_line)
        bridge.draw_line(bridge.ctx, x1, y1, x2, y2, r, g, b, a, thickness);
    return 0;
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

void Script::run_ui_handler(int& handler_ref, const vise_luau_ui_bridge_v1& bridge)
{
    if (handler_ref == LUA_NOREF)
        return;

    reset_execution();
    auto* vm = vm_.get();
    const int saved_top = lua_gettop(vm);
    ui_bridge_active_ = &bridge;
    color_stack_depth_ = 0;

    lua_getref(vm, handler_ref);
    const int status = lua_pcall(vm, 0, 0, 0);

    if (color_stack_depth_ > 0 && bridge.pop_color)
        bridge.pop_color(bridge.ctx, color_stack_depth_);
    color_stack_depth_ = 0;
    ui_bridge_active_ = nullptr;

    if (status != LUA_OK) {
        report(vm, "Luau UI failed");
        lua_unref(vm, handler_ref);
        handler_ref = LUA_NOREF;
    }
    lua_settop(vm, saved_top);
}

void Script::dispatch_ui(bool overlay_open, const vise_luau_ui_bridge_v1& bridge)
{
    ui_log_count_ = 0;
    if (overlay_open) {
        for (std::size_t i = 0; i < menu_handler_count_; ++i)
            run_ui_handler(menu_handlers_[i], bridge);
    }
    for (std::size_t i = 0; i < hud_handler_count_; ++i)
        run_ui_handler(hud_handlers_[i], bridge);
}

struct Runtime {
    explicit Runtime(const vise_host_api_v1* api) : host(api) {}

    static void VISE_CALL tick(void* userdata, double dt) noexcept;

    void tick_locked(double dt) noexcept
    {
        try {
            if (directory) {
                poll_directory(dt);
            } else if (pending) {
                auto source = std::move(*pending);
                pending.reset();
                replace(active, source, "=offline Luau");
            }
        } catch (const std::bad_alloc&) {
            host.log(VISE_LOG_ERROR, "Luau reload rejected: allocation failed");
        } catch (const std::filesystem::filesystem_error&) {
            host.log(VISE_LOG_ERROR, "Luau directory scan failed");
        }
        if (active)
            active->tick(dt);
        for (auto& entry : watched) {
            if (entry.second.active)
                entry.second.active->tick(dt);
        }
    }

    void dispatch_ui_locked(bool overlay_open) noexcept
    {
        if (!ui_bridge)
            return;
        const vise_luau_ui_bridge_v1 bridge = *ui_bridge;
        if (active)
            active->dispatch_ui(overlay_open, bridge);
        for (auto& entry : watched) {
            if (entry.second.active)
                entry.second.active->dispatch_ui(overlay_open, bridge);
        }
    }

    bool replace(std::unique_ptr<Script>& script, const std::string& source, const char* chunk)
    {
        auto candidate = std::make_unique<Script>(host, &ui_bridge);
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
    bool shutting_down = false;
    std::optional<vise_luau_ui_bridge_v1> ui_bridge;
    std::optional<std::string> pending;
    std::unique_ptr<Script> active;
    std::optional<vise::luau::DirectoryWatch> directory;
    std::map<std::u8string, WatchedScript> watched;
};

LightweightMutex runtime_mutex;
std::unique_ptr<Runtime> runtime;

void VISE_CALL Runtime::tick(void* userdata, double dt) noexcept
{
    ScopedLock lock(runtime_mutex);
    if (!runtime || runtime.get() != userdata || runtime->shutting_down)
        return;
    runtime->tick_locked(dt);
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    const vise::Host api(host);
    if (const auto status = api.check(); status != VISE_OK)
        return status;
    {
        ScopedLock lock(runtime_mutex);
        if (runtime)
            return VISE_ERR_ALREADY_REGISTERED;
    }
    if (!host->register_tick || !host->unregister_tick || !api.has_capability("script_tick"))
        return VISE_ERR_NOT_SUPPORTED;
    if (const auto status = vise::fill_info(info, "vise-luau", "0.1.0", "VISE");
        status != VISE_OK)
        return status;

    auto candidate = std::unique_ptr<Runtime>(new (std::nothrow) Runtime(host));
    if (!candidate)
        return VISE_ERR_OUT_OF_MEMORY;

    Runtime* raw_runtime = candidate.get();
    {
        ScopedLock lock(runtime_mutex);
        if (runtime)
            return VISE_ERR_ALREADY_REGISTERED;
        runtime = std::move(candidate);
    }

    vise_handle_t tick_handle{};
    const auto status = api.register_tick(Runtime::tick, raw_runtime, &tick_handle);
    ScopedLock lock(runtime_mutex);
    if (status != VISE_OK) {
        if (runtime.get() == raw_runtime)
            runtime.reset();
        return status;
    }
    if (runtime.get() == raw_runtime)
        runtime->tick_handle = tick_handle;
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    vise_handle_t tick_handle{};
    {
        ScopedLock lock(runtime_mutex);
        if (!runtime || runtime->host.get() != host || runtime->shutting_down)
            return;
        runtime->shutting_down = true;
        runtime->ui_bridge.reset();
        tick_handle = runtime->tick_handle;
    }
    vise::Host(host).unregister_tick(tick_handle);
    {
        ScopedLock lock(runtime_mutex);
        if (runtime && runtime->host.get() == host)
            runtime.reset();
    }
}

VISE_LUAU_QUEUE_SOURCE(vise_str_view_t source)
{
    ScopedLock lock(runtime_mutex);
    if (!runtime || runtime->shutting_down)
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
    ScopedLock lock(runtime_mutex);
    if (!runtime || runtime->shutting_down)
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

VISE_LUAU_SET_UI_BRIDGE(const vise_luau_ui_bridge_v1* bridge)
{
    ScopedLock lock(runtime_mutex);
    if (!runtime || runtime->shutting_down)
        return VISE_ERR_UNAVAILABLE;
    if (!bridge) {
        runtime->ui_bridge.reset();
        return VISE_OK;
    }
    if (bridge->size < sizeof(vise_luau_ui_bridge_v1))
        return VISE_ERR_ABI_MISMATCH;
    runtime->ui_bridge = *bridge;
    return VISE_OK;
}

VISE_LUAU_DISPATCH_UI(int overlay_open)
{
    ScopedLock lock(runtime_mutex);
    if (!runtime || runtime->shutting_down || !runtime->ui_bridge)
        return VISE_ERR_UNAVAILABLE;
    runtime->dispatch_ui_locked(overlay_open != 0);
    return VISE_OK;
}

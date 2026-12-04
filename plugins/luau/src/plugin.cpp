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
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

constexpr std::size_t vm_quota = 1024 * 1024;
constexpr unsigned interrupt_limit = 20000;
constexpr std::size_t handler_limit = 8;
constexpr std::size_t log_limit = 16;
constexpr std::size_t log_length = 256;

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
    static int joaat(lua_State*);
    static int native_available(lua_State*);
    static int native_resolve(lua_State*);
    static int native_handle_valid(lua_State*);
    static int native_call(lua_State*);
    static int native_interface_call(lua_State*);
    static int input_is_key_down(lua_State*);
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
    open_library(vm, "", luaopen_base);
    // Keep host log sink as the sole output channel.
    lua_pushnil(vm);
    lua_setglobal(vm, "print");
    open_library(vm, LUA_MATHLIBNAME, luaopen_math);
    open_library(vm, LUA_STRLIBNAME, luaopen_string);
    open_library(vm, LUA_TABLIBNAME, luaopen_table);
    open_library(vm, LUA_BITLIBNAME, luaopen_bit32);

    lua_createtable(vm, 0, 6);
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
        luaL_error(vm, "native signature expects %d arguments, got %d",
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
            luaL_error(vm, "vise.native.call resolve failed: %s",
                       vise_status_name(resolve_status));
        }
    }

    if (self.loading_ || !self.current_)
        luaL_error(vm, "vise.native.call failed: %s", vise_status_name(VISE_ERR_UNAVAILABLE));

    const vise_status_t status = self.host_.invoke_native(hash, call);
    if (status != VISE_OK)
        luaL_error(vm, "vise.native.call failed: %s", vise_status_name(status));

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
        luaL_error(vm, "vise.native.interface_call failed: %s",
                   vise_status_name(VISE_ERR_UNAVAILABLE));
    }

    const vise_status_t status = self.host_.invoke_interface(
        static_cast<uint32_t>(type_id_num), static_cast<uint32_t>(slot_num), call);
    if (status != VISE_OK)
        luaL_error(vm, "vise.native.interface_call failed: %s", vise_status_name(status));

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

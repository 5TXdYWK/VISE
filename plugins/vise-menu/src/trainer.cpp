#include "trainer.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string_view>

namespace vise_menu {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

constexpr uint32_t kProofBullet    = 0x01u;
constexpr uint32_t kProofFire      = 0x02u;
constexpr uint32_t kProofExplosion = 0x04u;
constexpr uint32_t kProofMelee     = 0x10u;

struct VehicleEntry {
    const char* model;
    const char* display;
    const char* category;
};

// All 25 verified GTA VI 1.0.2.1 vehicle models from spawner_models.json.
constexpr std::array<VehicleEntry, 25> kVehicleCatalog = {{
    // Super (7)
    {"cheetah2",   "Cheetah Classic", "veh_cat_super"},
    {"infernus2",  "Infernus Classic","veh_cat_super"},
    {"tempesta",   "Tempesta",        "veh_cat_super"},
    {"furia",      "Furia",           "veh_cat_super"},
    {"italirsx",   "Itali RSX",       "veh_cat_super"},
    {"zorrusso",   "Zorrusso",        "veh_cat_super"},
    {"thrax",      "Thrax",           "veh_cat_super"},
    // Sports (8)
    {"banshee",    "Banshee",         "veh_cat_sports"},
    {"coquette4",  "Coquette D10",    "veh_cat_sports"},
    {"comet7",     "Comet S2",        "veh_cat_sports"},
    {"cometretro", "Comet Retro",     "veh_cat_sports"},
    {"elegy",      "Elegy Retro",     "veh_cat_sports"},
    {"sultan",     "Sultan",          "veh_cat_sports"},
    {"futo",       "Futo",            "veh_cat_sports"},
    {"growler",    "Growler",         "veh_cat_sports"},
    // Muscle (3)
    {"gauntlet4",  "Gauntlet Hellfire", "veh_cat_muscle"},
    {"dominator7", "Dominator ASP",     "veh_cat_muscle"},
    {"buffalo6",   "Buffalo",           "veh_cat_muscle"},
    // SUV & Off-Road (1)
    {"baller8",    "Baller ST-D",     "veh_cat_suv"},
    // Bikes (1)
    {"sanchez",    "Sanchez",         "veh_cat_bikes"},
    // Emergency & Military (2)
    {"ambulance",  "Ambulance",       "veh_cat_emergency"},
    {"rhino",      "Rhino Tank",      "veh_cat_emergency"},
    // Helicopters & Planes (3)
    {"buzzard",    "Buzzard",         "veh_cat_air"},
    {"maverick",   "Maverick",        "veh_cat_air"},
    {"lazer",      "P-996 Lazer",     "veh_cat_air"},
}};

struct WeaponEntry {
    const char* spec;
    const char* display;
};

// All 15 verified GTA VI 1.0.2.1 weaponspec_* entries from spawner_models.json.
constexpr std::array<WeaponEntry, 15> kWeaponCatalog = {{
    {"weaponspec_pistol_polymer_default",     "Polymer Pistol"},
    {"weaponspec_pistol_service_default",     "Service Pistol"},
    {"weaponspec_pistol_military_default",    "Military Pistol"},
    {"weaponspec_pistol_fiftycal_default",    ".50 Cal Pistol"},
    {"weaponspec_revolver_magnum_default",    "Magnum Revolver"},
    {"weaponspec_smg_micro_default",          "Micro SMG"},
    {"weaponspec_smg_tactical_default",       "Tactical SMG"},
    {"weaponspec_shotgun_pumpaction_default", "Pump-Action Shotgun"},
    {"weaponspec_shotgun_assault_default",    "Assault Shotgun"},
    {"weaponspec_autorifle_carbine_default",  "Carbine Rifle"},
    {"weaponspec_autorifle_assault_default",  "Assault Rifle"},
    {"weaponspec_sniper_heavy_default",       "Heavy Sniper"},
    {"weaponspec_heavy_combatmg_default",     "Combat MG"},
    {"weaponspec_launched_rpg_default",       "RPG Launcher"},
    {"weaponspec_thrown_grenade_default",     "Frag Grenade"},
}};

struct WeatherPreset {
    const char* name;
    const char* display;
};

constexpr std::array<WeatherPreset, 12> kWeatherPresets = {{
    {"EXTRASUNNY", "Extra Sunny"},
    {"CLEAR",      "Clear"},
    {"CLOUDS",     "Clouds"},
    {"SMOG",       "Smog"},
    {"FOGGY",      "Foggy"},
    {"OVERCAST",   "Overcast"},
    {"RAIN",       "Rain"},
    {"THUNDER",    "Thunder"},
    {"CLEARING",   "Clearing"},
    {"NEUTRAL",    "Neutral"},
    {"HALLOWEEN",  "Halloween"},
    {"STORM",      "Storm"},
}};

constexpr std::array<int, 4> kToggleKeyVks = {
    VK_F4,     // 0x73
    VK_INSERT, // 0x2D
    VK_F5,     // 0x74
    VK_HOME,   // 0x24
};

constexpr std::array<float, 24> kWaypointSweepZ = {
    1000.0f, 950.0f, 900.0f, 850.0f, 800.0f, 750.0f,
    700.0f,  650.0f, 600.0f, 550.0f, 500.0f, 450.0f,
    400.0f,  350.0f, 300.0f, 250.0f, 200.0f, 150.0f,
    100.0f,  75.0f,  50.0f,  35.0f,  20.0f,  10.0f,
};

[[nodiscard]] bool handles_equal(vise::NativeHandle a, vise::NativeHandle b) noexcept {
    return a.lo == b.lo && a.hi == b.hi;
}

[[nodiscard]] bool key_down(int vk) noexcept {
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

[[nodiscard]] vise::Vec3 cam_rot_to_forward(vise::Vec3 rot_deg) noexcept {
    const float rx = rot_deg.x * kDegToRad;
    const float rz = rot_deg.z * kDegToRad;
    const float cos_x = std::cos(rx);
    return {
        -std::sin(rz) * cos_x,
         std::cos(rz) * cos_x,
         std::sin(rx),
    };
}

[[nodiscard]] std::string json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (static_cast<unsigned char>(c) >= 0x20u) {
                    out.push_back(c);
                }
                break;
        }
    }
    return out;
}

[[nodiscard]] bool json_find_number(const std::string& json, std::string_view key, double& out) {
    std::string needle;
    needle.reserve(key.size() + 2);
    needle.push_back('"');
    needle.append(key);
    needle.push_back('"');

    size_t pos = json.find(needle);
    if (pos == std::string::npos) {
        return false;
    }
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) {
        return false;
    }
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
        ++pos;
    }
    if (pos >= json.size()) {
        return false;
    }
    char* end_ptr = nullptr;
    const double v = std::strtod(json.c_str() + pos, &end_ptr);
    if (end_ptr == json.c_str() + pos) {
        return false;
    }
    out = v;
    return true;
}

[[nodiscard]] bool json_find_string(const std::string& json, std::string_view key, std::string& out) {
    std::string needle;
    needle.reserve(key.size() + 2);
    needle.push_back('"');
    needle.append(key);
    needle.push_back('"');

    size_t pos = json.find(needle);
    if (pos == std::string::npos) {
        return false;
    }
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) {
        return false;
    }
    pos = json.find('"', pos + 1);
    if (pos == std::string::npos) {
        return false;
    }
    ++pos;
    std::string result;
    while (pos < json.size()) {
        char c = json[pos++];
        if (c == '\\' && pos < json.size()) {
            char next = json[pos++];
            switch (next) {
                case 'n': result.push_back('\n'); break;
                case 'r': result.push_back('\r'); break;
                case 't': result.push_back('\t'); break;
                default:  result.push_back(next); break;
            }
        } else if (c == '"') {
            out = std::move(result);
            return true;
        } else {
            result.push_back(c);
        }
    }
    return false;
}

[[nodiscard]] MenuSettings sanitize_settings(MenuSettings s) noexcept {
    s.theme = std::clamp(s.theme, 0, static_cast<int>(ThemeId::Count) - 1);
    s.width = std::clamp(s.width, 0.18f, 0.30f);
    s.pos_x = std::clamp(s.pos_x, 0.01f, 0.75f);
    s.pos_y = std::clamp(s.pos_y, 0.01f, 0.40f);
    const bool valid_vk = std::find(kToggleKeyVks.begin(), kToggleKeyVks.end(), s.toggle_vk) != kToggleKeyVks.end();
    if (!valid_vk) {
        s.toggle_vk = VK_F4;
    }
    return s;
}

[[nodiscard]] int toggle_vk_to_index(int vk) noexcept {
    for (size_t i = 0; i < kToggleKeyVks.size(); ++i) {
        if (kToggleKeyVks[i] == vk) {
            return static_cast<int>(i);
        }
    }
    return 0;
}

MenuRow make_action(std::string label, std::string desc, std::function<void()> fn, std::string right_text = {}) {
    MenuRow r{};
    r.kind = RowKind::Action;
    r.label = std::move(label);
    r.description = std::move(desc);
    r.right_text = std::move(right_text);
    r.on_activate = std::move(fn);
    return r;
}

MenuRow make_submenu(std::string label, std::string desc, std::string target) {
    MenuRow r{};
    r.kind = RowKind::Submenu;
    r.label = std::move(label);
    r.description = std::move(desc);
    r.target_menu = std::move(target);
    return r;
}

MenuRow make_toggle(std::string label, std::string desc, bool val, std::function<void(bool)> fn) {
    MenuRow r{};
    r.kind = RowKind::Toggle;
    r.label = std::move(label);
    r.description = std::move(desc);
    r.bool_val = val;
    r.on_toggle = std::move(fn);
    return r;
}

MenuRow make_int_slider(std::string label, std::string desc, int val, int lo, int hi, int step,
                        std::function<void(int)> fn, std::function<void()> on_act = {}) {
    MenuRow r{};
    r.kind = RowKind::IntSlider;
    r.label = std::move(label);
    r.description = std::move(desc);
    r.int_val = val;
    r.int_min = lo;
    r.int_max = hi;
    r.int_step = step;
    r.on_int = std::move(fn);
    r.on_activate = std::move(on_act);
    return r;
}

MenuRow make_float_slider(std::string label, std::string desc, float val, float lo, float hi, float step,
                          std::string fmt, std::function<void(float)> fn) {
    MenuRow r{};
    r.kind = RowKind::FloatSlider;
    r.label = std::move(label);
    r.description = std::move(desc);
    r.float_val = val;
    r.float_min = lo;
    r.float_max = hi;
    r.float_step = step;
    r.float_fmt = std::move(fmt);
    r.on_float = std::move(fn);
    return r;
}

MenuRow make_choice(std::string label, std::string desc, std::vector<std::string> choices, int idx,
                    std::function<void(int)> fn) {
    MenuRow r{};
    r.kind = RowKind::Choice;
    r.label = std::move(label);
    r.description = std::move(desc);
    r.choices = std::move(choices);
    r.choice_index = idx;
    r.on_choice = std::move(fn);
    return r;
}

MenuRow make_section(std::string label) {
    MenuRow r{};
    r.kind = RowKind::SectionHeader;
    r.label = std::move(label);
    return r;
}

} // namespace

Trainer::Trainer() = default;

Trainer::~Trainer() {
    clear_crash_guard();
}

void Trainer::attach_host(const vise_host_api_v1* host) {
    host_ = host;
    inv_.bind(host);
    shutting_down_.store(false, std::memory_order_release);
    uptime_seconds_ = 0.0;
    load_saved_locations();
}

void Trainer::detach_host() {
    shutting_down_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(queue_mutex_);
        action_queue_.clear();
    }
    inv_.bind(nullptr);
    host_ = nullptr;
    clear_crash_guard();
}

void Trainer::set_toast_sink(std::function<void(std::string)> sink) {
    std::lock_guard<std::mutex> lk(sink_mutex_);
    toast_sink_ = std::move(sink);
}

void Trainer::set_settings_sink(std::function<void(const MenuSettings&)> sink) {
    std::lock_guard<std::mutex> lk(sink_mutex_);
    settings_sink_ = std::move(sink);
}

void Trainer::enqueue(std::function<void()> fn) {
    if (shutting_down_.load(std::memory_order_acquire)) {
        return;
    }
    std::lock_guard<std::mutex> lk(queue_mutex_);
    action_queue_.push_back(std::move(fn));
}

void Trainer::log(vise_log_level_t level, const std::string& msg) const {
    if (host_ != nullptr) {
        vise::Host(host_).log(level, msg);
    }
}

void Trainer::notify(std::string msg) {
    std::function<void(std::string)> sink;
    {
        std::lock_guard<std::mutex> lk(sink_mutex_);
        sink = toast_sink_;
    }
    if (sink) {
        sink(std::move(msg));
    }
}

bool Trainer::is_game_foreground() const noexcept {
    HWND fg = GetForegroundWindow();
    if (fg == nullptr) {
        return false;
    }
    DWORD fg_pid = 0;
    GetWindowThreadProcessId(fg, &fg_pid);
    return fg_pid == GetCurrentProcessId();
}

vise::NativeHandle Trainer::get_player_ped() const noexcept {
    if (!inv_.ready()) {
        return {};
    }
    const auto ped = inv_.call<vise::NativeHandle>(natives::hash::PLAYER_PED_ID);
    if (!ped.valid() || !inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ped)) {
        return {};
    }
    return ped;
}

vise::NativeHandle Trainer::get_player_vehicle(vise::NativeHandle ped) const noexcept {
    if (!inv_.ready() || !ped.valid()) {
        return {};
    }
    const auto veh = inv_.call<vise::NativeHandle>(natives::hash::GET_VEHICLE_PED_IS_USING, ped, false);
    if (!veh.valid() || !inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, veh)) {
        return {};
    }
    return veh;
}

vise::NativeHandle Trainer::get_move_target(vise::NativeHandle ped) const noexcept {
    const auto veh = get_player_vehicle(ped);
    return veh.valid() ? veh : ped;
}

void Trainer::on_script_tick(double dt_seconds) {
    if (shutting_down_.load(std::memory_order_acquire)) {
        return;
    }
    const double dt = std::clamp(dt_seconds, 0.0, 0.25);
    uptime_seconds_ += dt;
    if (crash_guard_active_ && uptime_seconds_ >= 60.0) {
        clear_crash_guard();
    }

    // Drain queued UI actions first on the script thread.
    std::deque<std::function<void()>> pending;
    {
        std::lock_guard<std::mutex> lk(queue_mutex_);
        pending.swap(action_queue_);
    }

    const bool natives_ready = inv_.ready();
    if (!natives_ready) {
        std::lock_guard<std::mutex> hlk(hud_mutex_);
        hud_.natives_ready = false;
        hud_.in_vehicle = false;
        hud_.noclip_active = false;
        return;
    }

    for (auto& fn : pending) {
        if (fn) {
            fn();
        }
    }

    const auto ped = get_player_ped();
    if (!ped.valid()) {
        std::lock_guard<std::mutex> hlk(hud_mutex_);
        hud_.natives_ready = true;
        hud_.in_vehicle = false;
        return;
    }

    advance_waypoint_teleport(ped);
    advance_vehicle_spawn(ped, dt);
    apply_self_tick(ped, dt);
    apply_wanted_tick(ped);
    apply_vehicle_tick(ped, dt);
    apply_weapon_tick(ped, dt);
    update_hud_snapshot(ped);
}

void Trainer::stop_noclip_unconditionally(vise::NativeHandle target, vise::NativeHandle ped) {
    if (!inv_.ready()) {
        return;
    }
    auto restore_entity = [&](vise::NativeHandle ent) {
        if (!ent.valid() || !inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ent)) {
            return;
        }
        inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, ent, false);
        inv_.call<void>(natives::hash::SET_ENTITY_COMPLETELY_DISABLE_COL, ent, true, true);
        inv_.call<void>(natives::hash::SET_ENTITY_COLLISION, ent, true, true, true);
        inv_.call<void>(natives::hash::SET_ENTITY_VELOCITY, ent, vise::Vec3{0.0f, 0.0f, 0.0f});
    };
    restore_entity(target);
    if (!handles_equal(target, ped)) {
        restore_entity(ped);
    }
    noclip_target_ = {};
    noclip_has_pos_ = false;
}

void Trainer::apply_noclip_tick(vise::NativeHandle ped, double dt) {
    bool noclip_enabled = false;
    float noclip_speed = 35.0f;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        noclip_enabled = self_.noclip;
        noclip_speed = self_.noclip_speed;
    }

    const auto target = get_move_target(ped);

    if (!noclip_enabled) {
        if (prev_noclip_) {
            stop_noclip_unconditionally(noclip_target_.valid() ? noclip_target_ : target, ped);
            prev_noclip_ = false;
        }
        return;
    }

    // If the player entered/exited a vehicle mid-noclip, restore the previous entity cleanly.
    if (prev_noclip_ && noclip_target_.valid() && !handles_equal(noclip_target_, target)) {
        stop_noclip_unconditionally(noclip_target_, ped);
    }

    if (!prev_noclip_ || !noclip_has_pos_) {
        noclip_pos_ = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
        noclip_has_pos_ = true;
    }

    noclip_target_ = target;
    prev_noclip_ = true;

    inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, target, true);
    inv_.call<void>(natives::hash::SET_ENTITY_COMPLETELY_DISABLE_COL, target, false, true);
    inv_.call<void>(natives::hash::SET_ENTITY_VELOCITY, target, vise::Vec3{0.0f, 0.0f, 0.0f});

    const auto cam_rot = inv_.call<vise::Vec3>(natives::hash::GET_GAMEPLAY_CAM_ROT, static_cast<int32_t>(2));
    const auto fwd = cam_rot_to_forward(cam_rot);
    const float yaw_rad = cam_rot.z * kDegToRad;
    const vise::Vec3 right{std::cos(yaw_rad), std::sin(yaw_rad), 0.0f};

    vise::Vec3 move{0.0f, 0.0f, 0.0f};
    float speed_mult = 1.0f;
    if (is_game_foreground()) {
        if (key_down('W')) {
            move.x += fwd.x; move.y += fwd.y; move.z += fwd.z;
        }
        if (key_down('S')) {
            move.x -= fwd.x; move.y -= fwd.y; move.z -= fwd.z;
        }
        if (key_down('D')) {
            move.x += right.x; move.y += right.y;
        }
        if (key_down('A')) {
            move.x -= right.x; move.y -= right.y;
        }
        if (key_down(VK_SPACE)) {
            move.z += 1.0f;
        }
        if (key_down(VK_CONTROL)) {
            move.z -= 1.0f;
        }
        if (key_down(VK_SHIFT)) {
            speed_mult = 2.5f;
        } else if (key_down(VK_MENU)) {
            speed_mult = 0.35f;
        }
    }

    const float len = std::sqrt(move.x * move.x + move.y * move.y + move.z * move.z);
    if (len > 0.001f) {
        const float step = (noclip_speed * speed_mult * static_cast<float>(dt)) / len;
        noclip_pos_.x += move.x * step;
        noclip_pos_.y += move.y * step;
        noclip_pos_.z += move.z * step;
    }

    inv_.call<void>(natives::hash::SET_ENTITY_COORDS_HEADING_NO_OFF,
                    target, noclip_pos_, cam_rot.z, false, false, 0.0f);
}

void Trainer::apply_self_tick(vise::NativeHandle ped, double dt) {
    SelfState st{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        st = self_;
    }

    // God mode
    if (st.god_mode) {
        inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, ped, true);
        prev_god_mode_ = true;
    } else if (prev_god_mode_) {
        inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, ped, false);
        prev_god_mode_ = false;
    }

    // Infinite health
    if (st.infinite_health) {
        int32_t max_hp = inv_.call<int32_t>(natives::hash::GET_PED_MAX_HEALTH, ped);
        if (max_hp < 200) {
            max_hp = 200;
        }
        const int32_t cur_hp = inv_.call<int32_t>(natives::hash::GET_ENTITY_HEALTH, ped);
        if (cur_hp < max_hp) {
            inv_.call<void>(natives::hash::SET_ENTITY_HEALTH, ped, max_hp, vise::NativeHandle{}, false, false);
        }
    }

    // Entity damage proofs bitmask
    const uint32_t proofs_mask =
        (st.bulletproof    ? kProofBullet    : 0u) |
        (st.fireproof      ? kProofFire      : 0u) |
        (st.explosionproof ? kProofExplosion : 0u) |
        (st.meleeproof     ? kProofMelee     : 0u);
    if (proofs_mask != 0u || proofs_mask != last_proofs_mask_) {
        inv_.call<void>(natives::hash::SET_ENTITY_PROOFS, ped, proofs_mask, false);
        last_proofs_mask_ = proofs_mask;
    }

    // No ragdoll
    if (st.no_ragdoll) {
        inv_.call<void>(natives::hash::SET_PED_CAN_RAGDOLL, ped, false);
        prev_no_ragdoll_ = true;
    } else if (prev_no_ragdoll_) {
        inv_.call<void>(natives::hash::SET_PED_CAN_RAGDOLL, ped, true);
        prev_no_ragdoll_ = false;
    }

    // Invisible (SET_ENTITY_VISIBLE + SET_ENTITY_ALPHA; cleanly restored on OFF)
    if (st.invisible) {
        inv_.call<void>(natives::hash::SET_ENTITY_VISIBLE, ped, false);
        inv_.call<void>(natives::hash::SET_ENTITY_ALPHA, ped, static_cast<int32_t>(0), false);
        prev_invisible_ = true;
    } else if (prev_invisible_) {
        inv_.call<void>(natives::hash::SET_ENTITY_VISIBLE, ped, true);
        inv_.call<void>(natives::hash::RESET_ENTITY_ALPHA, ped);
        prev_invisible_ = false;
    }

    // Fast run multiplier
    if (st.fast_run_mult > 1.01f) {
        inv_.call<void>(natives::hash::SET_PED_MOVE_RATE_OVERRIDE, ped, st.fast_run_mult);
        last_fast_run_mult_ = st.fast_run_mult;
    } else if (last_fast_run_mult_ > 1.01f) {
        inv_.call<void>(natives::hash::SET_PED_MOVE_RATE_OVERRIDE, ped, 1.0f);
        last_fast_run_mult_ = 1.0f;
    }

    // Infinite stamina
    if (st.infinite_stamina) {
        inv_.call<void>(natives::hash::RESTORE_PED_STAMINA, ped, 100.0f);
        inv_.call<void>(natives::hash::SET_STAMINA_DEPLETION_MULT, ped, 0.0f);
        prev_inf_stamina_ = true;
    } else if (prev_inf_stamina_) {
        inv_.call<void>(natives::hash::SET_STAMINA_DEPLETION_MULT, ped, 1.0f);
        prev_inf_stamina_ = false;
    }

    // Noclip (handles its own freeze/collision/unfreeze lifecycle)
    apply_noclip_tick(ped, dt);

    // Low / Zero Gravity & Super Jump (only when on foot and not in noclip)
    const bool in_veh = get_player_vehicle(ped).valid();
    const bool fg = is_game_foreground();
    const bool space_now = fg && key_down(VK_SPACE);
    const bool space_edge = space_now && !prev_space_down_;
    prev_space_down_ = space_now;

    if (super_jump_cooldown_ > 0.0) {
        super_jump_cooldown_ = std::max(0.0, super_jump_cooldown_ - dt);
    }

    if (st.low_gravity) {
        inv_.call<void>(natives::hash::SET_PED_GRAVITY, ped, false);
        inv_.call<void>(natives::hash::SET_ENTITY_HAS_GRAVITY, ped, false);
        prev_low_gravity_ = true;

        if (!in_veh && !st.noclip && space_now) {
            auto vel = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_VELOCITY, ped, static_cast<int32_t>(-1));
            vel.z = std::clamp(vel.z + 14.0f * static_cast<float>(dt), 2.8f, 9.5f);
            inv_.call<void>(natives::hash::SET_ENTITY_VELOCITY, ped, vel);
        }
    } else if (prev_low_gravity_) {
        inv_.call<void>(natives::hash::SET_PED_GRAVITY, ped, true);
        inv_.call<void>(natives::hash::SET_ENTITY_HAS_GRAVITY, ped, true);
        prev_low_gravity_ = false;
    }

    if (st.super_jump && !in_veh && !st.noclip && space_edge && super_jump_cooldown_ <= 0.0) {
        auto vel = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_VELOCITY, ped, static_cast<int32_t>(-1));
        const auto fwd = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_FORWARD_VECTOR, ped);
        vel.x += fwd.x * 3.5f;
        vel.y += fwd.y * 3.5f;
        vel.z = std::max(vel.z + 12.0f, 14.0f);
        inv_.call<void>(natives::hash::SET_ENTITY_VELOCITY, ped, vel);
        super_jump_cooldown_ = 0.35;
    }
}

void Trainer::apply_wanted_tick(vise::NativeHandle ped) {
    WantedState wst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        wst = wanted_;
    }

    if (wst.never_wanted) {
        inv_.call<void>(natives::hash::SET_MAX_WANTED_LEVEL, static_cast<int32_t>(0));
        inv_.call<void>(natives::hash::CLEAR_PLAYER_WANTED_LEVEL, ped);
        prev_never_wanted_ = true;
    } else if (prev_never_wanted_) {
        inv_.call<void>(natives::hash::SET_MAX_WANTED_LEVEL, static_cast<int32_t>(wst.max_wanted_level));
        prev_never_wanted_ = false;
    }

    if (wst.police_ignore) {
        inv_.call<void>(natives::hash::SET_POLICE_IGNORE_PLAYER, ped, true);
    }
    if (wst.crimes_no_stars) {
        inv_.call<void>(natives::hash::SET_WANTED_ACTION_IGNORED_FOR_PED, ped, true);
    }
}

void Trainer::apply_vehicle_tick(vise::NativeHandle ped, double dt) {
    VehicleState vst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        vst = vehicle_;
    }

    const auto veh = get_player_vehicle(ped);
    if (!veh.valid()) {
        last_veh_handle_ = {};
        return;
    }

    const bool switched_veh = !handles_equal(veh, last_veh_handle_);
    last_veh_handle_ = veh;

    // Vehicle God Mode
    if (vst.god_mode) {
        inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, veh, true);
        prev_veh_god_ = true;
        veh_repair_timer_ += dt;
        if (veh_repair_timer_ >= 0.5) {
            veh_repair_timer_ = 0.0;
            inv_.call<void>(natives::hash::SET_VEHICLE_FIXED, veh);
            inv_.call<void>(natives::hash::SET_VEHICLE_ENGINE_HEALTH, veh, 1000.0f);
        }
    } else if (prev_veh_god_) {
        inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, veh, false);
        prev_veh_god_ = false;
    }

    // Bulletproof tyres
    if (vst.bulletproof_tyres) {
        inv_.call<void>(natives::hash::SET_VEHICLE_TYRES_CAN_BURST, veh, false);
    }

    // Auto-clean
    if (vst.auto_clean) {
        inv_.call<void>(natives::hash::SET_VEHICLE_DIRT_LEVEL, veh, 0.0f);
    }

    // Auto-flip upright (only when not on all wheels and nearly stopped)
    if (vst.auto_flip) {
        veh_flip_timer_ += dt;
        if (veh_flip_timer_ >= 0.35) {
            veh_flip_timer_ = 0.0;
            const bool on_wheels = inv_.call<bool>(natives::hash::IS_VEHICLE_ON_ALL_WHEELS, veh);
            const float speed = inv_.call<float>(natives::hash::GET_ENTITY_SPEED, veh);
            if (!on_wheels && speed < 3.0f) {
                inv_.call<bool>(natives::hash::SET_VEHICLE_ON_GROUND_PROPERLY,
                                veh, true, static_cast<int32_t>(0), false);
            }
        }
    }

    // Vehicle No Gravity
    if (vst.no_gravity) {
        inv_.call<void>(natives::hash::SET_VEHICLE_GRAVITY, veh, false);
        inv_.call<void>(natives::hash::SET_ENTITY_HAS_GRAVITY, veh, false);
        prev_veh_no_grav_ = true;
    } else if (prev_veh_no_grav_) {
        inv_.call<void>(natives::hash::SET_VEHICLE_GRAVITY, veh, true);
        inv_.call<void>(natives::hash::SET_ENTITY_HAS_GRAVITY, veh, true);
        prev_veh_no_grav_ = false;
    }

    // Top speed multiplier
    if (vst.top_speed_mult > 1.01f || switched_veh) {
        inv_.call<void>(natives::hash::MODIFY_VEHICLE_TOP_SPEED, veh, vst.top_speed_mult);
    }

    // Horn Boost ('E' key smooth forward acceleration while driving)
    if (vst.horn_boost && is_game_foreground() && key_down('E')) {
        const float cur_speed = inv_.call<float>(natives::hash::GET_ENTITY_SPEED, veh);
        const float next_speed = std::min(cur_speed + 55.0f * static_cast<float>(dt), vst.boost_speed);
        inv_.call<void>(natives::hash::SET_VEHICLE_FORWARD_SPEED, veh, std::max(next_speed, 18.0f), false);
    }
}

bool Trainer::raycast_from_camera(vise::NativeHandle ignore_ent, float max_dist, vise::Vec3& out_hit) const {
    if (!inv_.ready()) {
        return false;
    }
    const auto cam_pos = inv_.call<vise::Vec3>(natives::hash::GET_GAMEPLAY_CAM_COORD);
    const auto cam_rot = inv_.call<vise::Vec3>(natives::hash::GET_GAMEPLAY_CAM_ROT, static_cast<int32_t>(2));
    const auto fwd = cam_rot_to_forward(cam_rot);

    const vise::Vec3 start_pos{
        cam_pos.x + fwd.x * 1.25f,
        cam_pos.y + fwd.y * 1.25f,
        cam_pos.z + fwd.z * 1.25f,
    };
    const vise::Vec3 end_pos{
        cam_pos.x + fwd.x * max_dist,
        cam_pos.y + fwd.y * max_dist,
        cam_pos.z + fwd.z * max_dist,
    };

    const int32_t handle = inv_.call<int32_t>(
        natives::hash::START_EXPENSIVE_SYNC_LOS_PROBE,
        start_pos, end_pos, static_cast<int32_t>(-1), ignore_ent, static_cast<int32_t>(4));
    if (handle == 0) {
        return false;
    }

    int32_t did_hit = 0;
    natives::AlignedVec3 hit_coords{};
    natives::AlignedVec3 hit_normal{};
    vise::NativeHandle hit_entity{};

    const int32_t status = inv_.call<int32_t>(
        natives::hash::GET_SHAPE_TEST_RESULT,
        handle, &did_hit, &hit_coords, &hit_normal, &hit_entity, false);
    if (status == 2 && did_hit != 0) {
        out_hit = hit_coords.to_vec3();
        return true;
    }
    return false;
}

void Trainer::apply_weapon_tick(vise::NativeHandle ped, double dt) {
    WeaponState wst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        wst = weapon_;
    }

    if (wst.infinite_ammo) {
        inv_.call<void>(natives::hash::SET_PED_INFINITE_AMMO_ALL, ped, true);
    }
    if (wst.no_reload) {
        inv_.call<void>(natives::hash::SET_PED_INFINITE_AMMO_CLIP, ped, true);
    }
    if (wst.explosive_ammo) {
        const int32_t pid = inv_.call<int32_t>(natives::hash::PLAYER_ID);
        inv_.call<void>(natives::hash::SET_EXPLOSIVE_AMMO_CHEAT, pid, true);
    }

    if (special_ammo_cooldown_ > 0.0) {
        special_ammo_cooldown_ = std::max(0.0, special_ammo_cooldown_ - dt);
    }

    const bool any_special = wst.teleport_gun || wst.explosion_gun || wst.airstrike_gun;
    if (!any_special || special_ammo_cooldown_ > 0.0) {
        return;
    }

    if (!inv_.call<bool>(natives::hash::IS_PED_SHOOTING, ped)) {
        return;
    }

    vise::Vec3 impact{};
    if (!raycast_from_camera(ped, 250.0f, impact)) {
        return;
    }

    special_ammo_cooldown_ = 0.20;

    if (wst.explosion_gun) {
        inv_.call<void>(natives::hash::ADD_EXPLOSION,
                        impact, static_cast<int32_t>(2), 1.0f, true, false, 0.35f);
    }

    if (wst.airstrike_gun) {
        constexpr std::array<vise::Vec3, 5> kOffsets = {{
            { 0.0f,  0.0f, 0.2f},
            { 4.5f,  0.0f, 0.5f},
            {-4.5f,  0.0f, 0.5f},
            { 0.0f,  4.5f, 0.5f},
            { 0.0f, -4.5f, 0.5f},
        }};
        for (const auto& off : kOffsets) {
            const vise::Vec3 pt{impact.x + off.x, impact.y + off.y, impact.z + off.z};
            inv_.call<void>(natives::hash::ADD_EXPLOSION,
                            pt, static_cast<int32_t>(2), 1.25f, true, false, 0.5f);
        }
    }

    if (wst.teleport_gun) {
        const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, ped);
        teleport_entity_safe(ped, {impact.x, impact.y, impact.z + 1.0f}, hdg, true);
    }
}

void Trainer::begin_vehicle_spawn(const std::string& model_name, const std::string& display_name) {
    if (!inv_.ready()) {
        notify("Natives unavailable");
        return;
    }

    // Release any previously pending model hash cleanly.
    if (pending_spawn_.phase != SpawnPhase::Idle && pending_spawn_.model_hash != 0u) {
        inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_spawn_.model_hash);
        pending_spawn_ = {};
    }

    const uint64_t mhash = natives::model_hash64(model_name);
    if (!inv_.call<bool>(natives::hash::IS_MODEL_VALID, mhash)) {
        notify("Invalid model: " + model_name);
        return;
    }

    inv_.call<void>(natives::hash::REQUEST_MODEL, mhash);

    pending_spawn_.phase = SpawnPhase::WaitingModel;
    pending_spawn_.model_name = model_name;
    pending_spawn_.display_name = display_name;
    pending_spawn_.model_hash = mhash;
    pending_spawn_.elapsed_sec = 0.0;
    notify("Loading " + display_name + "...");
}

void Trainer::advance_vehicle_spawn(vise::NativeHandle ped, double dt) {
    if (pending_spawn_.phase == SpawnPhase::Idle) {
        return;
    }
    pending_spawn_.elapsed_sec += dt;

    if (pending_spawn_.phase == SpawnPhase::WaitingModel) {
        if (!inv_.call<bool>(natives::hash::HAS_MODEL_LOADED, pending_spawn_.model_hash)) {
            if (pending_spawn_.elapsed_sec > 5.0) {
                inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_spawn_.model_hash);
                notify("Timed out loading " + pending_spawn_.display_name);
                pending_spawn_ = {};
            }
            return;
        }

        const auto ped_pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, ped, false);
        const auto fwd = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_FORWARD_VECTOR, ped);
        const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, ped);

        pending_spawn_.spawn_pos = {
            ped_pos.x + fwd.x * 5.0f,
            ped_pos.y + fwd.y * 5.0f,
            ped_pos.z + 0.5f,
        };
        pending_spawn_.spawn_heading = hdg;
        pending_spawn_.prev_ped_veh = get_player_vehicle(ped);

        // Verified 14-cell CREATE_VEHICLE_ASYNC (0xE964952958DEF7B3) call frame:
        //   +0x00 (cell 0):    u64 MurmurHash3-64 modelHash
        //   +0x08 (cell 1):    u32 setupHash (0)
        //   +0x10 (cell 2):    ptr (0)
        //   +0x18 (cell 3):    0
        //   +0x20 (cells 4-5): Vec3 spawn_pos
        //   +0x30 (cell 6):    f32 heading
        //   +0x38..+0x58 (cells 7-11): flags / reserved (0)
        //   +0x60 (cell 12):   u64 async param (0)
        //   +0x68 (cell 13):   i32 async flags (0)
        vise::NativeCall nc{};
        nc.push_u64(pending_spawn_.model_hash);
        nc.push_u64(0u);
        nc.push_u64(0u);
        nc.push_u64(0u);
        nc.push_vec3(pending_spawn_.spawn_pos);
        nc.push_f32(pending_spawn_.spawn_heading);
        nc.push_u64(0u);
        nc.push_u64(0u);
        nc.push_u64(0u);
        nc.push_u64(0u);
        nc.push_u64(0u);
        nc.push_u64(0u);
        nc.push_i32(0);
        inv_.call_raw(natives::hash::CREATE_VEHICLE_ASYNC, nc);

        pending_spawn_.phase = SpawnPhase::FindingVehicle;
        pending_spawn_.elapsed_sec = 0.0;
        return;
    }

    if (pending_spawn_.phase == SpawnPhase::FindingVehicle) {
        auto found = inv_.call<vise::NativeHandle>(
            natives::hash::GET_CLOSEST_VEHICLE,
            pending_spawn_.spawn_pos, 14.0f, pending_spawn_.model_hash, static_cast<int32_t>(70));
        if (!found.valid() || handles_equal(found, pending_spawn_.prev_ped_veh) ||
            handles_equal(found, last_spawned_veh_)) {
            found = inv_.call<vise::NativeHandle>(
                natives::hash::GET_CLOSEST_VEHICLE,
                pending_spawn_.spawn_pos, 18.0f, pending_spawn_.model_hash, static_cast<int32_t>(71));
        }

        const bool is_new = found.valid() &&
                            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, found) &&
                            !handles_equal(found, pending_spawn_.prev_ped_veh) &&
                            !handles_equal(found, last_spawned_veh_);

        if (is_new) {
            bool spawn_inside = true;
            bool delete_prev = true;
            bool spawn_god = false;
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                spawn_inside = vehicle_.spawn_inside;
                delete_prev = vehicle_.delete_previous_spawn;
                spawn_god = vehicle_.spawn_godmode;
            }

            inv_.call<void>(natives::hash::SET_ENTITY_AS_MISSION_ENTITY, found, true, true);
            inv_.call<bool>(natives::hash::SET_VEHICLE_ON_GROUND_PROPERLY,
                            found, true, static_cast<int32_t>(0), false);
            if (spawn_god) {
                inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, found, true);
                inv_.call<void>(natives::hash::SET_VEHICLE_TYRES_CAN_BURST, found, false);
            }
            if (spawn_inside) {
                inv_.call<void>(natives::hash::SET_PED_INTO_VEHICLE, ped, found, static_cast<int32_t>(-1));
                inv_.call<void>(natives::hash::SET_VEHICLE_ENGINE_ON, found, true, true, false);
            }

            if (delete_prev && last_spawned_veh_.valid() &&
                !handles_equal(last_spawned_veh_, found) &&
                inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, last_spawned_veh_)) {
                inv_.call<void>(natives::hash::SET_ENTITY_AS_MISSION_ENTITY, last_spawned_veh_, true, true);
                inv_.call<void>(natives::hash::DELETE_ENTITY_DEFERRED, last_spawned_veh_);
            }

            last_spawned_veh_ = found;
            inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_spawn_.model_hash);
            notify("Spawned " + pending_spawn_.display_name);
            pending_spawn_ = {};
            return;
        }

        if (pending_spawn_.elapsed_sec > 3.0) {
            inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_spawn_.model_hash);
            notify("Spawn requested: " + pending_spawn_.display_name);
            pending_spawn_ = {};
        }
    }
}

void Trainer::give_weapon_spec(vise::NativeHandle ped, const char* weapon_spec) {
    if (!inv_.ready() || !ped.valid() || weapon_spec == nullptr) {
        return;
    }

    // Verified 10-cell GIVE_WEAPON_TO_PED (0xF6B90B9A3B4F8493) layout:
    //   cells 0-1 (+0x00..+0x0F): 16-byte Ped handle
    //   cells 2-7 (+0x10..+0x3F): 0x30-byte GiveWeaponParams struct:
    //     struct+0x00..+0x0F (cells 2-3): 0
    //     struct+0x10 (cell 4 low32):     weaponHash (0 -> resolve via weaponspec)
    //     struct+0x14 (cell 4 high32):    joaat32(weaponspec_*)
    //     struct+0x18 (cell 5 low32):     ammoMode (2 = max ammo)
    //     struct+0x1C (cell 5 high32):    ammoCount (999)
    //     struct+0x20 (cell 6 low32):     equip (1)
    //     struct+0x24 (cell 6 high32):    reason (0)
    //     struct+0x28 (cell 7 low32):     flags (0)
    //     struct+0x2C (cell 7 high32):    0
    //   cell 8 (+0x40): u64 async arg (0)
    //   cell 9 (+0x48): i32 async flags (0)
    const uint32_t spec_hash = natives::joaat32(weapon_spec);
    const uint64_t cell4 = static_cast<uint64_t>(spec_hash) << 32u;
    const uint64_t cell5 = static_cast<uint64_t>(2u) | (static_cast<uint64_t>(999u) << 32u);
    const uint64_t cell6 = static_cast<uint64_t>(1u);

    vise::NativeCall nc{};
    nc.push_handle(ped);
    nc.push_u64(0u);
    nc.push_u64(0u);
    nc.push_u64(cell4);
    nc.push_u64(cell5);
    nc.push_u64(cell6);
    nc.push_u64(0u);
    nc.push_u64(0u);
    nc.push_i32(0);
    inv_.call_raw(natives::hash::GIVE_WEAPON_TO_PED, nc);
}

void Trainer::teleport_entity_safe(vise::NativeHandle ped, vise::Vec3 pos, float heading, bool save_undo) {
    if (!inv_.ready() || !ped.valid()) {
        return;
    }
    const auto target = get_move_target(ped);
    if (save_undo) {
        const auto cur = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
        const float cur_h = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, target);
        std::lock_guard<std::mutex> lk(state_mutex_);
        teleport_.undo_pos = cur;
        teleport_.undo_heading = cur_h;
        teleport_.has_undo = true;
    }

    inv_.call<void>(natives::hash::REQUEST_COLLISION_AT_COORD, pos);
    inv_.call<void>(natives::hash::SET_ENTITY_COORDS_HEADING_NO_OFF, target, pos, heading, false, false, 0.0f);
    if (prev_noclip_) {
        noclip_pos_ = pos;
        noclip_has_pos_ = true;
    }
}

void Trainer::begin_waypoint_teleport(vise::NativeHandle ped) {
    if (!inv_.ready() || !ped.valid()) {
        return;
    }
    if (!inv_.call<bool>(natives::hash::IS_WAYPOINT_ACTIVE)) {
        notify("No waypoint set on map");
        return;
    }

    const auto wp = inv_.call<vise::Vec3>(natives::hash::GET_WAYPOINT_COORDS);
    const auto target = get_move_target(ped);

    // Save undo origin before starting sweep.
    {
        const auto cur = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
        const float cur_h = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, target);
        std::lock_guard<std::mutex> lk(state_mutex_);
        teleport_.undo_pos = cur;
        teleport_.undo_heading = cur_h;
        teleport_.has_undo = true;
    }

    pending_wp_.active = true;
    pending_wp_.target_x = wp.x;
    pending_wp_.target_y = wp.y;
    pending_wp_.sweep_index = 0;
    pending_wp_.settle_ticks = 0;
    pending_wp_.target_entity = target;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        pending_wp_.was_noclip = self_.noclip;
    }

    inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, target, true);
    const vise::Vec3 initial{wp.x, wp.y, kWaypointSweepZ[0]};
    inv_.call<void>(natives::hash::SET_FOCUS_POS_AND_VEL, initial, vise::Vec3{0.0f, 0.0f, 0.0f});
    inv_.call<void>(natives::hash::REQUEST_COLLISION_AT_COORD, initial);
    inv_.call<void>(natives::hash::SET_ENTITY_COORDS_NO_OFFSET, target, initial, false, false, false, 0.0f);
    notify("Teleporting to waypoint...");
}

void Trainer::advance_waypoint_teleport(vise::NativeHandle ped) {
    if (!pending_wp_.active) {
        return;
    }

    auto target = pending_wp_.target_entity;
    if (!target.valid() || !inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, target)) {
        target = get_move_target(ped);
        pending_wp_.target_entity = target;
    }

    const float probe_z = (pending_wp_.sweep_index < static_cast<int>(kWaypointSweepZ.size()))
                              ? kWaypointSweepZ[static_cast<size_t>(pending_wp_.sweep_index)]
                              : 50.0f;
    const vise::Vec3 probe_pos{pending_wp_.target_x, pending_wp_.target_y, probe_z};

    inv_.call<void>(natives::hash::REQUEST_COLLISION_AT_COORD, probe_pos);
    inv_.call<void>(natives::hash::SET_FOCUS_POS_AND_VEL, probe_pos, vise::Vec3{0.0f, 0.0f, 0.0f});

    float ground_z = 0.0f;
    natives::AlignedVec3 normal{};
    const bool found_ground = inv_.call<bool>(
        natives::hash::GET_GROUND_Z_AND_NORMAL, probe_pos, &ground_z, &normal);

    if (found_ground && ground_z > -150.0f) {
        const vise::Vec3 land{pending_wp_.target_x, pending_wp_.target_y, ground_z + 1.2f};
        inv_.call<void>(natives::hash::SET_ENTITY_COORDS_NO_OFFSET, target, land, false, false, false, 0.0f);
        inv_.call<void>(natives::hash::CLEAR_FOCUS);
        if (!pending_wp_.was_noclip) {
            inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, target, false);
        } else {
            noclip_pos_ = land;
            noclip_has_pos_ = true;
        }
        pending_wp_.active = false;
        notify("Teleported to waypoint");
        return;
    }

    // Wait 2 ticks at each probe height so collision streaming has time to load.
    if (++pending_wp_.settle_ticks < 2) {
        return;
    }
    pending_wp_.settle_ticks = 0;
    ++pending_wp_.sweep_index;

    if (pending_wp_.sweep_index >= static_cast<int>(kWaypointSweepZ.size())) {
        const vise::Vec3 fallback{pending_wp_.target_x, pending_wp_.target_y, 200.0f};
        inv_.call<void>(natives::hash::SET_ENTITY_COORDS_NO_OFFSET, target, fallback, false, false, false, 0.0f);
        inv_.call<void>(natives::hash::CLEAR_FOCUS);
        if (!pending_wp_.was_noclip) {
            inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, target, false);
        } else {
            noclip_pos_ = fallback;
            noclip_has_pos_ = true;
        }
        pending_wp_.active = false;
        notify("Teleported to waypoint (high altitude)");
        return;
    }

    const vise::Vec3 next_pos{
        pending_wp_.target_x,
        pending_wp_.target_y,
        kWaypointSweepZ[static_cast<size_t>(pending_wp_.sweep_index)],
    };
    inv_.call<void>(natives::hash::SET_ENTITY_COORDS_NO_OFFSET, target, next_pos, false, false, false, 0.0f);
}

void Trainer::update_hud_snapshot(vise::NativeHandle ped) {
    int speedo_mode = 0;
    bool noclip_active = false;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        speedo_mode = vehicle_.speedometer_mode;
        noclip_active = self_.noclip;
    }

    const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, ped, false);
    const auto veh = get_player_vehicle(ped);
    const bool in_veh = veh.valid();
    float speed_kmh = 0.0f;
    if (in_veh) {
        speed_kmh = inv_.call<float>(natives::hash::GET_ENTITY_SPEED, veh) * 3.6f;
    }

    int clock_h = 12;
    int clock_m = 0;
    int wanted_lvl = 0;
    {
        std::lock_guard<std::mutex> hlk(hud_mutex_);
        clock_h = hud_.clock_hour;
        clock_m = hud_.clock_min;
        wanted_lvl = hud_.wanted_level;
    }

    // Clock & wanted level refresh at ~4 Hz to avoid unnecessary native traffic.
    hud_clock_timer_ += 1.0;
    if (hud_clock_timer_ >= 15.0) {
        hud_clock_timer_ = 0.0;
        clock_h = inv_.call<int32_t>(natives::hash::GET_CLOCK_HOURS);
        clock_m = inv_.call<int32_t>(natives::hash::GET_CLOCK_MINUTES);
        wanted_lvl = inv_.call<int32_t>(natives::hash::GET_PLAYER_WANTED_LEVEL, ped);
    }

    std::lock_guard<std::mutex> hlk(hud_mutex_);
    hud_.show_speedometer = (speedo_mode != 0);
    hud_.use_mph = (speedo_mode == 2);
    hud_.in_vehicle = in_veh;
    hud_.speed_kmh = speed_kmh;
    hud_.player_x = pos.x;
    hud_.player_y = pos.y;
    hud_.player_z = pos.z;
    hud_.clock_hour = clock_h;
    hud_.clock_min = clock_m;
    hud_.wanted_level = wanted_lvl;
    hud_.noclip_active = noclip_active;
    hud_.natives_ready = true;
}

HudState Trainer::hud_snapshot() const {
    std::lock_guard<std::mutex> lk(hud_mutex_);
    return hud_;
}

void Trainer::trigger_quick_waypoint() {
    enqueue([this]() {
        const auto ped = get_player_ped();
        if (ped.valid()) {
            begin_waypoint_teleport(ped);
        }
    });
}

void Trainer::shutdown_restore() {
    shutting_down_.store(true, std::memory_order_release);
    clear_crash_guard();

    if (!inv_.ready()) {
        return;
    }

    if (pending_spawn_.phase != SpawnPhase::Idle && pending_spawn_.model_hash != 0u) {
        inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_spawn_.model_hash);
        pending_spawn_ = {};
    }
    if (pending_wp_.active) {
        inv_.call<void>(natives::hash::CLEAR_FOCUS);
        pending_wp_.active = false;
    }

    const auto ped = get_player_ped();
    if (ped.valid()) {
        const auto target = get_move_target(ped);

        // Always unconditionally unfreeze & restore collision.
        stop_noclip_unconditionally(noclip_target_.valid() ? noclip_target_ : target, ped);

        // Restore visibility / alpha.
        inv_.call<void>(natives::hash::SET_ENTITY_VISIBLE, ped, true);
        inv_.call<void>(natives::hash::RESET_ENTITY_ALPHA, ped);

        // Restore gravity.
        inv_.call<void>(natives::hash::SET_PED_GRAVITY, ped, true);
        inv_.call<void>(natives::hash::SET_ENTITY_HAS_GRAVITY, ped, true);

        // Restore invincibility, proofs, ragdoll, stamina, move rate.
        inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, ped, false);
        inv_.call<void>(natives::hash::SET_ENTITY_PROOFS, ped, static_cast<uint32_t>(0u), false);
        inv_.call<void>(natives::hash::SET_PED_CAN_RAGDOLL, ped, true);
        inv_.call<void>(natives::hash::SET_STAMINA_DEPLETION_MULT, ped, 1.0f);
        inv_.call<void>(natives::hash::SET_PED_MOVE_RATE_OVERRIDE, ped, 1.0f);

        const auto veh = get_player_vehicle(ped);
        if (veh.valid()) {
            inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, veh, false);
            inv_.call<void>(natives::hash::SET_VEHICLE_GRAVITY, veh, true);
            inv_.call<void>(natives::hash::SET_ENTITY_HAS_GRAVITY, veh, true);
            inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, veh, false);
        }
    }

    // Restore world & UI overrides cleanly.
    inv_.call<void>(natives::hash::SET_TIME_SCALE, 1.0f);
    inv_.call<void>(natives::hash::PAUSE_CLOCK, false, false);
    inv_.call<void>(natives::hash::SET_GAME_PAUSED, false);
    inv_.call<void>(natives::hash::SET_HUD_ENABLED, true);
    inv_.call<void>(natives::hash::SET_SHOW_MINIMAP_OVERRIDE, true);
    inv_.call<void>(natives::hash::DISABLE_FAR_ARTIFICIAL_LIGHTS, false);
}

// ---------------------------------------------------------------------------
// Settings & Locations Persistence (%LOCALAPPDATA%\VISE\)
// ---------------------------------------------------------------------------

std::filesystem::path Trainer::config_dir() {
    wchar_t* local_app_data = nullptr;
    size_t len = 0;
    std::filesystem::path base;
    if (_wdupenv_s(&local_app_data, &len, L"LOCALAPPDATA") == 0 && local_app_data != nullptr) {
        base = std::filesystem::path(local_app_data) / L"VISE";
        std::free(local_app_data);
    } else {
        base = std::filesystem::temp_directory_path() / L"VISE";
    }
    return base;
}

std::filesystem::path Trainer::settings_path() {
    return config_dir() / L"vise-menu.json";
}

std::filesystem::path Trainer::locations_path() {
    return config_dir() / L"locations.json";
}

std::filesystem::path Trainer::crash_guard_path() {
    return config_dir() / L"config.applying";
}

void Trainer::clear_crash_guard() {
    if (!crash_guard_active_) {
        return;
    }
    crash_guard_active_ = false;
    std::error_code ec;
    std::filesystem::remove(crash_guard_path(), ec);
}

MenuSettings Trainer::load_settings() {
    const auto dir = config_dir();
    const auto guard = crash_guard_path();
    const auto path = settings_path();

    std::error_code ec;
    if (std::filesystem::exists(guard, ec)) {
        // Prior launch did not survive 60s after applying config; fall back to defaults.
        std::filesystem::remove(guard, ec);
        log(VISE_LOG_WARN, "vise-menu: detected config.applying crash-guard marker, using default settings");
        const MenuSettings defaults{};
        set_menu_settings(defaults);
        return defaults;
    }

    MenuSettings loaded{};
    if (!std::filesystem::exists(path, ec)) {
        set_menu_settings(loaded);
        return loaded;
    }

    // Arm crash-guard marker before applying persisted settings; cleared after 60s uptime or clean unload.
    std::filesystem::create_directories(dir, ec);
    {
        std::ofstream gf(guard, std::ios::trunc);
        if (gf) {
            gf << "applying\n";
            crash_guard_active_ = true;
            uptime_seconds_ = 0.0;
        }
    }

    std::ifstream ifs(path);
    if (ifs) {
        std::ostringstream ss;
        ss << ifs.rdbuf();
        const std::string text = ss.str();

        double val = 0.0;
        if (json_find_number(text, "theme", val))     loaded.theme = static_cast<int>(val);
        if (json_find_number(text, "pos_x", val))     loaded.pos_x = static_cast<float>(val);
        if (json_find_number(text, "pos_y", val))     loaded.pos_y = static_cast<float>(val);
        if (json_find_number(text, "width", val))     loaded.width = static_cast<float>(val);
        if (json_find_number(text, "toggle_vk", val)) loaded.toggle_vk = static_cast<int>(val);
    }

    loaded = sanitize_settings(loaded);
    set_menu_settings(loaded);
    return loaded;
}

bool Trainer::save_settings(const MenuSettings& settings) {
    const MenuSettings clean = sanitize_settings(settings);
    set_menu_settings(clean);

    std::error_code ec;
    const auto dir = config_dir();
    std::filesystem::create_directories(dir, ec);

    std::ofstream ofs(settings_path(), std::ios::trunc);
    if (!ofs) {
        return false;
    }

    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "{\n"
                  "  \"theme\": %d,\n"
                  "  \"pos_x\": %.4f,\n"
                  "  \"pos_y\": %.4f,\n"
                  "  \"width\": %.4f,\n"
                  "  \"toggle_vk\": %d\n"
                  "}\n",
                  clean.theme, clean.pos_x, clean.pos_y, clean.width, clean.toggle_vk);
    ofs << buf;
    return ofs.good();
}

void Trainer::set_menu_settings(const MenuSettings& settings) {
    const MenuSettings clean = sanitize_settings(settings);
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        settings_ = clean;
    }
    std::function<void(const MenuSettings&)> sink;
    {
        std::lock_guard<std::mutex> lk(sink_mutex_);
        sink = settings_sink_;
    }
    if (sink) {
        sink(clean);
    }
}

MenuSettings Trainer::menu_settings() const {
    std::lock_guard<std::mutex> lk(state_mutex_);
    return settings_;
}

bool Trainer::load_saved_locations() {
    std::error_code ec;
    const auto path = locations_path();
    if (!std::filesystem::exists(path, ec)) {
        return false;
    }

    std::ifstream ifs(path);
    if (!ifs) {
        return false;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    const std::string text = ss.str();

    std::vector<SavedLocation> parsed;
    size_t pos = 0;
    while ((pos = text.find('{', pos)) != std::string::npos) {
        const size_t end = text.find('}', pos);
        if (end == std::string::npos) {
            break;
        }
        const std::string obj = text.substr(pos, end - pos + 1);
        pos = end + 1;

        SavedLocation loc{};
        double x = 0.0, y = 0.0, z = 0.0, h = 0.0;
        if (json_find_string(obj, "name", loc.name) &&
            json_find_number(obj, "x", x) &&
            json_find_number(obj, "y", y) &&
            json_find_number(obj, "z", z)) {
            loc.x = static_cast<float>(x);
            loc.y = static_cast<float>(y);
            loc.z = static_cast<float>(z);
            if (json_find_number(obj, "heading", h)) {
                loc.heading = static_cast<float>(h);
            }
            parsed.push_back(std::move(loc));
        }
    }

    std::lock_guard<std::mutex> lk(state_mutex_);
    saved_locations_ = std::move(parsed);
    return true;
}

bool Trainer::save_saved_locations() const {
    std::vector<SavedLocation> copy;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        copy = saved_locations_;
    }

    std::error_code ec;
    std::filesystem::create_directories(config_dir(), ec);

    std::ofstream ofs(locations_path(), std::ios::trunc);
    if (!ofs) {
        return false;
    }

    ofs << "[\n";
    for (size_t i = 0; i < copy.size(); ++i) {
        const auto& loc = copy[i];
        char numbuf[160];
        std::snprintf(numbuf, sizeof(numbuf),
                      "%.3f, \"y\": %.3f, \"z\": %.3f, \"heading\": %.2f",
                      loc.x, loc.y, loc.z, loc.heading);
        ofs << "  {\"name\": \"" << json_escape(loc.name) << "\", \"x\": " << numbuf << "}";
        if (i + 1 < copy.size()) {
            ofs << ",";
        }
        ofs << "\n";
    }
    ofs << "]\n";
    return ofs.good();
}

// ---------------------------------------------------------------------------
// Hierarchical Menu Page Builders
// ---------------------------------------------------------------------------

MenuPage Trainer::build_page(const std::string& menu_id) {
    if (menu_id == "main")            return build_main_page();
    if (menu_id == "self")            return build_self_page();
    if (menu_id == "wanted")          return build_wanted_page();
    if (menu_id == "vehicle")         return build_vehicle_page();
    if (menu_id == "veh_spawner")     return build_vehicle_spawner_page();
    if (menu_id == "veh_spawn_opts")  return build_vehicle_spawn_opts_page();
    if (menu_id.rfind("veh_cat_", 0) == 0) return build_vehicle_category_page(menu_id);
    if (menu_id == "weapon")          return build_weapon_page();
    if (menu_id == "weap_give")       return build_weapon_give_page();
    if (menu_id == "teleport")        return build_teleport_page();
    if (menu_id == "tp_saved")        return build_saved_positions_page();
    if (menu_id == "world")           return build_world_page();
    if (menu_id == "world_weather")   return build_weather_page();
    if (menu_id == "world_time")      return build_time_page();
    if (menu_id == "misc")            return build_misc_page();
    if (menu_id == "settings")        return build_settings_page();
    return build_main_page();
}

MenuPage Trainer::build_main_page() {
    MenuPage p{};
    p.id = "main";
    p.subtitle = "MAIN MENU";
    p.rows.push_back(make_submenu("Self Menu",       "Invincibility, movement, noclip, cash, and ped recovery.", "self"));
    p.rows.push_back(make_submenu("Wanted Level",    "Adjust or freeze wanted stars and police awareness.",      "wanted"));
    p.rows.push_back(make_submenu("Vehicle Menu",    "Spawn verified vehicles, repair, boost, and tune.",        "vehicle"));
    p.rows.push_back(make_submenu("Weapon Menu",     "Grant verified weapons, infinite ammo, and special rounds.","weapon"));
    p.rows.push_back(make_submenu("Teleport Menu",   "Waypoint warp (F6), directional hops, and saved spots.",   "teleport"));
    p.rows.push_back(make_submenu("World & Time",    "Control weather, clock, slow-mo, and world cleanup.",      "world"));
    p.rows.push_back(make_submenu("Misc & Radio",    "Radio skip, HUD/minimap visibility, and pause controls.",  "misc"));
    p.rows.push_back(make_submenu("Settings",        "Menu theme, layout position, toggle key, and persistence.","settings"));
    return p;
}

MenuPage Trainer::build_self_page() {
    SelfState st{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        st = self_;
    }

    MenuPage p{};
    p.id = "self";
    p.subtitle = "SELF MENU";

    p.rows.push_back(make_toggle("God Mode", "Makes your character completely invincible.", st.god_mode,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); self_.god_mode = v; }
            notify(v ? "God Mode ON" : "God Mode OFF");
        }));

    p.rows.push_back(make_toggle("Infinite Health", "Automatically restores health to maximum every tick.", st.infinite_health,
        [this](bool v) {
            std::lock_guard<std::mutex> lk(state_mutex_);
            self_.infinite_health = v;
        }));

    p.rows.push_back(make_toggle("Bulletproof", "Immunity to bullet damage via SET_ENTITY_PROOFS.", st.bulletproof,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.bulletproof = v; }));

    p.rows.push_back(make_toggle("Fireproof", "Immunity to fire damage via SET_ENTITY_PROOFS.", st.fireproof,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.fireproof = v; }));

    p.rows.push_back(make_toggle("Explosionproof", "Immunity to explosions via SET_ENTITY_PROOFS.", st.explosionproof,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.explosionproof = v; }));

    p.rows.push_back(make_toggle("Meleeproof", "Immunity to melee attacks via SET_ENTITY_PROOFS.", st.meleeproof,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.meleeproof = v; }));

    p.rows.push_back(make_toggle("No Ragdoll", "Prevents your character from stumbling or ragdolling.", st.no_ragdoll,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.no_ragdoll = v; }));

    p.rows.push_back(make_toggle("Invisible", "Hides ped visibility and alpha; restores cleanly when disabled.", st.invisible,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); self_.invisible = v; }
            notify(v ? "Invisibility ON" : "Invisibility OFF");
        }));

    p.rows.push_back(make_toggle("Low / Zero Gravity", "Disables ped gravity; hold Space on foot to float upward.", st.low_gravity,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); self_.low_gravity = v; }
            notify(v ? "Low Gravity ON" : "Gravity restored");
        }));

    p.rows.push_back(make_toggle("Super Jump", "Press Space on foot for a high upward jump impulse.", st.super_jump,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.super_jump = v; }));

    p.rows.push_back(make_float_slider("Fast Run Speed", "Overrides ped movement rate (1.0x to 3.0x).",
        st.fast_run_mult, 1.0f, 3.0f, 0.25f, "%.2fx",
        [this](float v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.fast_run_mult = v; }));

    p.rows.push_back(make_toggle("Infinite Stamina", "Keeps sprint and swim stamina permanently full.", st.infinite_stamina,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.infinite_stamina = v; }));

    p.rows.push_back(make_toggle("Noclip", "Fly freely with WASD, Space/Ctrl, Shift turbo, Alt slow.", st.noclip,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); self_.noclip = v; }
            notify(v ? "Noclip ON (WASD / Space / Ctrl)" : "Noclip OFF");
        }));

    p.rows.push_back(make_float_slider("Noclip Speed", "Base flight speed in meters per second.",
        st.noclip_speed, 5.0f, 150.0f, 5.0f, "%.0f m/s",
        [this](float v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.noclip_speed = v; }));

    p.rows.push_back(make_section("RECOVERY & CASH"));

    p.rows.push_back(make_action("Heal & Full Armor", "Restores max health and all 6 body armor zones.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                int32_t max_hp = inv_.call<int32_t>(natives::hash::GET_PED_MAX_HEALTH, ped);
                if (max_hp < 200) max_hp = 200;
                inv_.call<void>(natives::hash::SET_ENTITY_HEALTH, ped, max_hp, vise::NativeHandle{}, false, false);
                for (int32_t zone = 0; zone < 6; ++zone) {
                    float max_a = inv_.call<float>(natives::hash::GET_PED_MAX_ARMOUR_BODY_PART, ped, zone);
                    if (max_a <= 0.0f) max_a = 100.0f;
                    inv_.call<void>(natives::hash::SET_PED_ARMOUR_ZONE_HEALTH, ped, max_a, zone);
                }
                notify("Health & Armor refilled");
            });
        }));

    p.rows.push_back(make_action("Clean Ped / Clear Blood", "Removes visible blood and damage decals.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                inv_.call<void>(natives::hash::CLEAR_PED_BLOOD_DAMAGE, ped);
                notify("Ped cleaned");
            });
        }));

    auto add_cash_row = [&](const char* label, uint32_t delta) {
        p.rows.push_back(make_action(label, "Adds cash directly to the active player ped.",
            [this, delta, label]() {
                enqueue([this, delta, label]() {
                    const auto ped = get_player_ped();
                    if (!ped.valid()) return;
                    const uint32_t cur = inv_.call<uint32_t>(natives::hash::GET_PED_MONEY, ped);
                    const uint64_t next = std::min<uint64_t>(static_cast<uint64_t>(cur) + delta, 2000000000ULL);
                    inv_.call<void>(natives::hash::SET_PED_MONEY, ped, static_cast<int32_t>(next));
                    notify(std::string("Cash: ") + label);
                });
            }));
    };
    add_cash_row("Add Cash +$1,000",     1000u);
    add_cash_row("Add Cash +$10,000",    10000u);
    add_cash_row("Add Cash +$100,000",   100000u);
    add_cash_row("Add Cash +$1,000,000", 1000000u);

    p.rows.push_back(make_action("Unstick / Rescue Self", "Unfreezes ped/vehicle, restores collision and clears tasks.",
        [this]() {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                self_.noclip = false;
                self_.low_gravity = false;
            }
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                const auto target = get_move_target(ped);
                stop_noclip_unconditionally(target, ped);
                prev_noclip_ = false;
                inv_.call<void>(natives::hash::SET_PED_GRAVITY, ped, true);
                inv_.call<void>(natives::hash::SET_ENTITY_HAS_GRAVITY, ped, true);
                inv_.call<void>(natives::hash::CLEAR_PED_TASKS_IMMEDIATELY, ped, false, false);
                notify("Player unstuck & restored");
            });
        }));

    return p;
}

MenuPage Trainer::build_wanted_page() {
    WantedState wst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        wst = wanted_;
    }

    MenuPage p{};
    p.id = "wanted";
    p.subtitle = "WANTED LEVEL";

    p.rows.push_back(make_toggle("Never Wanted", "Locks max wanted level to 0 and clears stars every tick.", wst.never_wanted,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); wanted_.never_wanted = v; }
            if (v) {
                enqueue([this]() {
                    const auto ped = get_player_ped();
                    inv_.call<void>(natives::hash::SET_MAX_WANTED_LEVEL, static_cast<int32_t>(0));
                    if (ped.valid()) inv_.call<void>(natives::hash::CLEAR_PLAYER_WANTED_LEVEL, ped);
                });
            }
            notify(v ? "Never Wanted ON" : "Never Wanted OFF");
        }));

    p.rows.push_back(make_toggle("Police Ignore Me", "Makes law enforcement ignore the player.", wst.police_ignore,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); wanted_.police_ignore = v; }
            enqueue([this, v]() {
                const auto ped = get_player_ped();
                if (ped.valid()) inv_.call<void>(natives::hash::SET_POLICE_IGNORE_PLAYER, ped, v);
            });
        }));

    p.rows.push_back(make_toggle("Crimes Add No Stars", "Prevents witnessed crimes from triggering wanted level.", wst.crimes_no_stars,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); wanted_.crimes_no_stars = v; }
            enqueue([this, v]() {
                const auto ped = get_player_ped();
                if (ped.valid()) inv_.call<void>(natives::hash::SET_WANTED_ACTION_IGNORED_FOR_PED, ped, v);
            });
        }));

    p.rows.push_back(make_int_slider("Set Wanted Level", "Immediately sets player wanted stars (0 to 5).",
        wst.wanted_level, 0, 5, 1,
        [this](int lvl) {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                wanted_.wanted_level = lvl;
                if (lvl > 0) {
                    wanted_.never_wanted = false;
                    if (wanted_.max_wanted_level < lvl) wanted_.max_wanted_level = lvl;
                }
            }
            enqueue([this, lvl]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                if (lvl > 0) {
                    inv_.call<void>(natives::hash::SET_MAX_WANTED_LEVEL, static_cast<int32_t>(std::max(lvl, wanted_.max_wanted_level)));
                }
                inv_.call<void>(natives::hash::SET_WANTED_LEVEL_FOR_PED, ped, static_cast<int32_t>(lvl));
            });
        }));

    p.rows.push_back(make_int_slider("Max Wanted Level", "Caps the maximum wanted level attainable (0 to 5).",
        wst.max_wanted_level, 0, 5, 1,
        [this](int lvl) {
            { std::lock_guard<std::mutex> lk(state_mutex_); wanted_.max_wanted_level = lvl; }
            enqueue([this, lvl]() {
                inv_.call<void>(natives::hash::SET_MAX_WANTED_LEVEL, static_cast<int32_t>(lvl));
            });
        }));

    p.rows.push_back(make_action("Clear Wanted Level Now", "Immediately clears all active wanted stars.",
        [this]() {
            { std::lock_guard<std::mutex> lk(state_mutex_); wanted_.wanted_level = 0; }
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (ped.valid()) {
                    inv_.call<void>(natives::hash::CLEAR_PLAYER_WANTED_LEVEL, ped);
                    notify("Wanted level cleared");
                }
            });
        }));

    return p;
}

MenuPage Trainer::build_vehicle_page() {
    VehicleState vst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        vst = vehicle_;
    }

    MenuPage p{};
    p.id = "vehicle";
    p.subtitle = "VEHICLE MENU";

    p.rows.push_back(make_submenu("Vehicle Spawner", "Spawn any of 25 verified GTA VI 1.0.2.1 vehicles.", "veh_spawner"));
    p.rows.push_back(make_submenu("Spawn Options",   "Configure spawn-inside, cleanup, and spawn godmode.", "veh_spawn_opts"));

    p.rows.push_back(make_toggle("Vehicle God Mode", "Makes your current vehicle invincible and auto-repaired.", vst.god_mode,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.god_mode = v; }));

    p.rows.push_back(make_toggle("Bulletproof Tyres", "Prevents your current vehicle's tyres from bursting.", vst.bulletproof_tyres,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.bulletproof_tyres = v; }
            enqueue([this, v]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (veh.valid()) inv_.call<void>(natives::hash::SET_VEHICLE_TYRES_CAN_BURST, veh, !v);
            });
        }));

    p.rows.push_back(make_toggle("Auto-Clean", "Continuously keeps your current vehicle spotless.", vst.auto_clean,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.auto_clean = v; }));

    p.rows.push_back(make_toggle("Auto-Flip Upright", "Automatically rights your vehicle when overturned.", vst.auto_flip,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.auto_flip = v; }));

    p.rows.push_back(make_toggle("Vehicle No Gravity", "Disables gravity on your current vehicle.", vst.no_gravity,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.no_gravity = v; }));

    p.rows.push_back(make_action("Repair & Wash Now", "Fully repairs chassis, engine, and washes dirt.",
        [this]() {
            enqueue([this]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (!veh.valid()) { notify("Not in a vehicle"); return; }
                inv_.call<void>(natives::hash::SET_VEHICLE_FIXED, veh);
                inv_.call<void>(natives::hash::SET_VEHICLE_DIRT_LEVEL, veh, 0.0f);
                inv_.call<void>(natives::hash::SET_VEHICLE_ENGINE_HEALTH, veh, 1000.0f);
                notify("Vehicle repaired & washed");
            });
        }));

    p.rows.push_back(make_action("Speed Boost Now", "Instantly launches current vehicle to Boost Speed.",
        [this]() {
            enqueue([this]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (!veh.valid()) { notify("Not in a vehicle"); return; }
                float spd = 70.0f;
                { std::lock_guard<std::mutex> lk(state_mutex_); spd = vehicle_.boost_speed; }
                inv_.call<void>(natives::hash::SET_VEHICLE_FORWARD_SPEED, veh, spd, false);
                notify("Speed boost!");
            });
        }));

    p.rows.push_back(make_float_slider("Boost Speed", "Target speed for Speed Boost and Horn Boost (30-150 m/s).",
        vst.boost_speed, 30.0f, 150.0f, 10.0f, "%.0f m/s",
        [this](float v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.boost_speed = v; }));

    p.rows.push_back(make_toggle("Horn Boost (Hold E)", "Hold E while driving for smooth forward acceleration.", vst.horn_boost,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.horn_boost = v; }));

    p.rows.push_back(make_float_slider("Top Speed Multiplier", "Modifies current vehicle top speed (1.0x to 5.0x).",
        vst.top_speed_mult, 1.0f, 5.0f, 0.25f, "%.2fx",
        [this](float v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.top_speed_mult = v; }
            enqueue([this, v]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (veh.valid()) inv_.call<void>(natives::hash::MODIFY_VEHICLE_TOP_SPEED, veh, v);
            });
        }));

    p.rows.push_back(make_action("Flip Upright Now", "Sets current vehicle upright on the ground.",
        [this]() {
            enqueue([this]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (!veh.valid()) { notify("Not in a vehicle"); return; }
                inv_.call<bool>(natives::hash::SET_VEHICLE_ON_GROUND_PROPERLY, veh, true, static_cast<int32_t>(0), false);
                notify("Vehicle flipped upright");
            });
        }));

    p.rows.push_back(make_toggle("Engine On / Off", "Starts or kills the current vehicle's engine.", vst.engine_on,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.engine_on = v; }
            enqueue([this, v]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (veh.valid()) {
                    inv_.call<void>(natives::hash::SET_VEHICLE_ENGINE_ON, veh, v, true, false);
                    notify(v ? "Engine ON" : "Engine OFF");
                }
            });
        }));

    p.rows.push_back(make_toggle("Lock Doors", "Locks or unlocks doors on your current vehicle.", vst.doors_locked,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.doors_locked = v; }
            enqueue([this, v]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (veh.valid()) {
                    inv_.call<void>(natives::hash::SET_VEHICLE_DOORS_LOCKED, veh, static_cast<int32_t>(v ? 2 : 1));
                    notify(v ? "Doors locked" : "Doors unlocked");
                }
            });
        }));

    p.rows.push_back(make_choice("Speedometer HUD", "Shows compact digital speedometer when inside a vehicle.",
        {"Off", "KM/H", "MPH"}, vst.speedometer_mode,
        [this](int idx) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.speedometer_mode = idx; }));

    p.rows.push_back(make_action("Delete Current Vehicle", "Removes your current vehicle from the world.",
        [this]() {
            enqueue([this]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (!veh.valid()) { notify("Not in a vehicle"); return; }
                inv_.call<void>(natives::hash::SET_ENTITY_AS_MISSION_ENTITY, veh, true, true);
                inv_.call<void>(natives::hash::DELETE_ENTITY_DEFERRED, veh);
                if (handles_equal(veh, last_spawned_veh_)) last_spawned_veh_ = {};
                notify("Vehicle deleted");
            });
        }));

    return p;
}

MenuPage Trainer::build_vehicle_spawner_page() {
    MenuPage p{};
    p.id = "veh_spawner";
    p.subtitle = "VEHICLE SPAWNER";
    p.rows.push_back(make_submenu("Super",                "7 verified supercars.",                     "veh_cat_super"));
    p.rows.push_back(make_submenu("Sports",               "8 verified sports cars.",                   "veh_cat_sports"));
    p.rows.push_back(make_submenu("Muscle",               "3 verified muscle cars.",                   "veh_cat_muscle"));
    p.rows.push_back(make_submenu("SUV & Off-Road",       "Verified SUV models.",                      "veh_cat_suv"));
    p.rows.push_back(make_submenu("Bikes",                "Verified motorcycle models.",               "veh_cat_bikes"));
    p.rows.push_back(make_submenu("Emergency & Military", "Ambulance and Rhino Tank.",                 "veh_cat_emergency"));
    p.rows.push_back(make_submenu("Helicopters & Planes", "Buzzard, Maverick, and P-996 Lazer.",       "veh_cat_air"));
    return p;
}

MenuPage Trainer::build_vehicle_category_page(const std::string& category_id) {
    MenuPage p{};
    p.id = category_id;
    if      (category_id == "veh_cat_super")     p.subtitle = "SUPER";
    else if (category_id == "veh_cat_sports")    p.subtitle = "SPORTS";
    else if (category_id == "veh_cat_muscle")    p.subtitle = "MUSCLE";
    else if (category_id == "veh_cat_suv")       p.subtitle = "SUV & OFF-ROAD";
    else if (category_id == "veh_cat_bikes")     p.subtitle = "BIKES";
    else if (category_id == "veh_cat_emergency") p.subtitle = "EMERGENCY & MILITARY";
    else                                         p.subtitle = "HELICOPTERS & PLANES";

    for (const auto& entry : kVehicleCatalog) {
        if (category_id == entry.category) {
            std::string model = entry.model;
            std::string display = entry.display;
            p.rows.push_back(make_action(
                display,
                "Spawn verified GTA VI model '" + model + "'.",
                [this, model, display]() {
                    enqueue([this, model, display]() {
                        begin_vehicle_spawn(model, display);
                    });
                },
                model));
        }
    }
    return p;
}

MenuPage Trainer::build_vehicle_spawn_opts_page() {
    VehicleState vst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        vst = vehicle_;
    }

    MenuPage p{};
    p.id = "veh_spawn_opts";
    p.subtitle = "SPAWN OPTIONS";

    p.rows.push_back(make_toggle("Spawn Inside", "Automatically warp into the driver seat of spawned vehicles.",
        vst.spawn_inside, [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.spawn_inside = v; }));

    p.rows.push_back(make_toggle("Delete Previous Spawn", "Removes the previously spawned vehicle when spawning a new one.",
        vst.delete_previous_spawn, [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.delete_previous_spawn = v; }));

    p.rows.push_back(make_toggle("Spawn Godmode", "Makes newly spawned vehicles invincible with bulletproof tyres.",
        vst.spawn_godmode, [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.spawn_godmode = v; }));

    return p;
}

MenuPage Trainer::build_weapon_page() {
    WeaponState wst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        wst = weapon_;
    }

    MenuPage p{};
    p.id = "weapon";
    p.subtitle = "WEAPON MENU";

    p.rows.push_back(make_submenu("Give Weapons", "Grant individual or all 15 verified GTA VI weapons.", "weap_give"));

    p.rows.push_back(make_toggle("Infinite Ammo", "Never run out of reserve ammunition.", wst.infinite_ammo,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); weapon_.infinite_ammo = v; }
            enqueue([this, v]() {
                const auto ped = get_player_ped();
                if (ped.valid()) inv_.call<void>(natives::hash::SET_PED_INFINITE_AMMO_ALL, ped, v);
            });
        }));

    p.rows.push_back(make_toggle("No Reload / Infinite Clip", "Fire continuously without reloading.", wst.no_reload,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); weapon_.no_reload = v; }
            enqueue([this, v]() {
                const auto ped = get_player_ped();
                if (ped.valid()) inv_.call<void>(natives::hash::SET_PED_INFINITE_AMMO_CLIP, ped, v);
            });
        }));

    p.rows.push_back(make_toggle("Explosive Ammo", "Enables built-in explosive ammo cheat flag.", wst.explosive_ammo,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); weapon_.explosive_ammo = v; }
            enqueue([this, v]() {
                const int32_t pid = inv_.call<int32_t>(natives::hash::PLAYER_ID);
                inv_.call<void>(natives::hash::SET_EXPLOSIVE_AMMO_CHEAT, pid, v);
            });
        }));

    p.rows.push_back(make_toggle("Teleport Gun", "Teleports you to where your weapon shots land.", wst.teleport_gun,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); weapon_.teleport_gun = v; }));

    p.rows.push_back(make_toggle("Explosion Gun", "Detonates an explosion at your weapon impact point.", wst.explosion_gun,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); weapon_.explosion_gun = v; }));

    p.rows.push_back(make_toggle("Airstrike Gun", "Drops a 5-blast cluster around your weapon impact point.", wst.airstrike_gun,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); weapon_.airstrike_gun = v; }));

    p.rows.push_back(make_action("Refill Current Ammo", "Refills ammunition in your equipped weapon.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (ped.valid()) {
                    inv_.call<bool>(natives::hash::REFILL_CURRENT_WEAPON_AMMO, ped);
                    notify("Current weapon ammo refilled");
                }
            });
        }));

    p.rows.push_back(make_action("Remove All Weapons", "Clears all weapons from your inventory.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (ped.valid()) {
                    inv_.call<void>(natives::hash::REMOVE_PED_ALL_WEAPONS, ped, false, false);
                    notify("All weapons removed");
                }
            });
        }));

    return p;
}

MenuPage Trainer::build_weapon_give_page() {
    MenuPage p{};
    p.id = "weap_give";
    p.subtitle = "GIVE WEAPONS";

    p.rows.push_back(make_action("Give All 15 Verified Weapons", "Grants the complete verified 1.0.2.1 arsenal with max ammo.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                for (const auto& w : kWeaponCatalog) {
                    give_weapon_spec(ped, w.spec);
                }
                notify("Granted all 15 weapons");
            });
        }));

    p.rows.push_back(make_section("INDIVIDUAL WEAPONS"));

    for (const auto& entry : kWeaponCatalog) {
        const char* spec = entry.spec;
        std::string display = entry.display;
        p.rows.push_back(make_action(display, std::string("Grant ") + spec,
            [this, spec, display]() {
                enqueue([this, spec, display]() {
                    const auto ped = get_player_ped();
                    if (!ped.valid()) return;
                    give_weapon_spec(ped, spec);
                    notify("Given " + display);
                });
            }));
    }

    return p;
}

MenuPage Trainer::build_teleport_page() {
    TeleportState tst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        tst = teleport_;
    }

    MenuPage p{};
    p.id = "teleport";
    p.subtitle = "TELEPORT MENU";

    p.rows.push_back(make_action("Teleport to Waypoint", "Safe ground-Z sweep to your active map waypoint (Hotkey: F6).",
        [this]() { trigger_quick_waypoint(); }, "F6"));

    p.rows.push_back(make_action("Undo Last Teleport", "Returns to your position before the most recent teleport.",
        [this]() {
            enqueue([this]() {
                bool has = false;
                vise::Vec3 prev{};
                float prev_h = 0.0f;
                {
                    std::lock_guard<std::mutex> lk(state_mutex_);
                    has = teleport_.has_undo;
                    prev = teleport_.undo_pos;
                    prev_h = teleport_.undo_heading;
                }
                if (!has) { notify("No previous teleport to undo"); return; }
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                teleport_entity_safe(ped, prev, prev_h, true);
                notify("Returned to previous position");
            });
        }));

    auto do_tp_forward = [this]() {
        enqueue([this]() {
            const auto ped = get_player_ped();
            if (!ped.valid()) return;
            int dist = 15;
            { std::lock_guard<std::mutex> lk(state_mutex_); dist = teleport_.forward_distance; }
            const auto target = get_move_target(ped);
            const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
            const auto fwd = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_FORWARD_VECTOR, target);
            const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, target);
            teleport_entity_safe(ped, {pos.x + fwd.x * static_cast<float>(dist),
                                       pos.y + fwd.y * static_cast<float>(dist),
                                       pos.z + 0.5f}, hdg, true);
            notify("Teleported forward " + std::to_string(dist) + "m");
        });
    };

    p.rows.push_back(make_int_slider("Teleport Forward (m)", "Left/Right adjusts distance (5-100m); Enter teleports.",
        tst.forward_distance, 5, 100, 5,
        [this](int v) { std::lock_guard<std::mutex> lk(state_mutex_); teleport_.forward_distance = v; },
        do_tp_forward));

    p.rows.push_back(make_action("Go Forward Now", "Executes forward teleport using the distance above.", do_tp_forward));

    auto do_tp_up = [this]() {
        enqueue([this]() {
            const auto ped = get_player_ped();
            if (!ped.valid()) return;
            int dist = 50;
            { std::lock_guard<std::mutex> lk(state_mutex_); dist = teleport_.up_distance; }
            const auto target = get_move_target(ped);
            const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
            const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, target);
            teleport_entity_safe(ped, {pos.x, pos.y, pos.z + static_cast<float>(dist)}, hdg, true);
            notify("Teleported up " + std::to_string(dist) + "m");
        });
    };

    p.rows.push_back(make_int_slider("Teleport Up (m)", "Left/Right adjusts height (10-500m); Enter teleports.",
        tst.up_distance, 10, 500, 10,
        [this](int v) { std::lock_guard<std::mutex> lk(state_mutex_); teleport_.up_distance = v; },
        do_tp_up));

    p.rows.push_back(make_action("Go Up Now", "Executes upward teleport using the height above.", do_tp_up));

    p.rows.push_back(make_action("Teleport to Space (4000m)", "Launches you straight to Z = 4000m above current X/Y.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                const auto target = get_move_target(ped);
                const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
                const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, target);
                teleport_entity_safe(ped, {pos.x, pos.y, 4000.0f}, hdg, true);
                notify("Welcome to 4000m!");
            });
        }));

    p.rows.push_back(make_submenu("Saved Positions", "Save and teleport to custom locations (locations.json).", "tp_saved"));

    return p;
}

MenuPage Trainer::build_saved_positions_page() {
    std::vector<SavedLocation> locs;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        locs = saved_locations_;
    }

    MenuPage p{};
    p.id = "tp_saved";
    p.subtitle = "SAVED POSITIONS";

    p.rows.push_back(make_action("Save Current Position", "Stores your current coordinates into locations.json.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                const auto target = get_move_target(ped);
                const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
                const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, target);

                SavedLocation loc{};
                size_t idx = 0;
                {
                    std::lock_guard<std::mutex> lk(state_mutex_);
                    idx = saved_locations_.size() + 1;
                    char namebuf[96];
                    std::snprintf(namebuf, sizeof(namebuf), "Spot #%zu (%.0f, %.0f)", idx, pos.x, pos.y);
                    loc.name = namebuf;
                    loc.x = pos.x;
                    loc.y = pos.y;
                    loc.z = pos.z;
                    loc.heading = hdg;
                    saved_locations_.push_back(loc);
                }
                save_saved_locations();
                notify("Saved " + loc.name);
            });
        }));

    if (!locs.empty()) {
        p.rows.push_back(make_section("LOCATIONS"));
        for (const auto& loc : locs) {
            p.rows.push_back(make_action(loc.name, "Teleport to this saved position.",
                [this, loc]() {
                    enqueue([this, loc]() {
                        const auto ped = get_player_ped();
                        if (!ped.valid()) return;
                        teleport_entity_safe(ped, {loc.x, loc.y, loc.z}, loc.heading, true);
                        notify("Warped to " + loc.name);
                    });
                }));
        }

        p.rows.push_back(make_action("Delete Last Saved", "Removes the most recently saved position.",
            [this]() {
                std::string removed;
                {
                    std::lock_guard<std::mutex> lk(state_mutex_);
                    if (!saved_locations_.empty()) {
                        removed = saved_locations_.back().name;
                        saved_locations_.pop_back();
                    }
                }
                if (!removed.empty()) {
                    save_saved_locations();
                    notify("Deleted " + removed);
                }
            }));
    }

    return p;
}

MenuPage Trainer::build_world_page() {
    WorldState wst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        wst = world_;
    }

    MenuPage p{};
    p.id = "world";
    p.subtitle = "WORLD & TIME";

    p.rows.push_back(make_submenu("Weather", "Change weather presets, rain, wind, lightning, and freeze.", "world_weather"));
    p.rows.push_back(make_submenu("Time",    "Jump to time presets, step hours, or freeze the clock.",     "world_time"));

    p.rows.push_back(make_float_slider("Time Scale / Slow-Mo", "Adjusts simulation speed from 0.1x to 2.0x.",
        wst.time_scale, 0.1f, 2.0f, 0.1f, "%.1fx",
        [this](float v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); world_.time_scale = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_TIME_SCALE, v);
            });
        }));

    p.rows.push_back(make_toggle("Blackout / Disable Far Lights", "Disables distant artificial world lights.", wst.blackout,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); world_.blackout = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::DISABLE_FAR_ARTIFICIAL_LIGHTS, v);
            });
        }));

    auto make_clear_area = [&](const char* label, float radius) {
        p.rows.push_back(make_action(label, "Clears peds, vehicles, and debris around your position.",
            [this, radius, label]() {
                enqueue([this, radius, label]() {
                    const auto ped = get_player_ped();
                    if (!ped.valid()) return;
                    const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, ped, false);
                    inv_.call<void>(natives::hash::CLEAR_AREA, pos, radius, static_cast<uint32_t>(0xFFFFFFFFu));
                    inv_.call<void>(natives::hash::CLEAR_AREA_OF_PEDS, pos, radius, false, false, false);
                    notify(std::string("Done: ") + label);
                });
            }));
    };
    make_clear_area("Clear Area (50m)",  50.0f);
    make_clear_area("Clear Area (150m)", 150.0f);

    p.rows.push_back(make_action("Gravity Well / Black Hole Pulse", "Creates a gravity well 12m ahead of your character.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, ped, false);
                const auto fwd = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_FORWARD_VECTOR, ped);
                const vise::Vec3 well{pos.x + fwd.x * 12.0f, pos.y + fwd.y * 12.0f, pos.z + 1.5f};
                inv_.call<int32_t>(natives::hash::CREATE_GRAVITY_WELL,
                                   static_cast<int32_t>(0), ped,
                                   well.x, well.y, well.z,
                                   30.0f, 65.0f, 5.0f, true);
                notify("Gravity well triggered!");
            });
        }));

    return p;
}

MenuPage Trainer::build_weather_page() {
    WorldState wst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        wst = world_;
    }

    MenuPage p{};
    p.id = "world_weather";
    p.subtitle = "WEATHER";

    for (const auto& w : kWeatherPresets) {
        const char* name = w.name;
        std::string display = w.display;
        p.rows.push_back(make_action(display, "Sets weather to " + display + ".",
            [this, name, display]() {
                enqueue([this, name, display]() {
                    const uint32_t h = natives::joaat32(name);
                    inv_.call<void>(natives::hash::SET_WEATHER_TYPE, h, true, true, true, 0.0f, false, false);
                    notify("Weather: " + display);
                });
            }));
    }

    p.rows.push_back(make_section("WEATHER CONTROLS"));

    p.rows.push_back(make_toggle("Freeze Weather", "Locks the active weather state.", wst.freeze_weather,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); world_.freeze_weather = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_WEATHER_TYPE_FROZEN, v);
            });
        }));

    p.rows.push_back(make_action("Force Lightning Flash", "Triggers an immediate lightning flash in the sky.",
        [this]() {
            enqueue([this]() {
                inv_.call<void>(natives::hash::FORCE_LIGHTNING_FLASH);
                notify("Lightning flash!");
            });
        }));

    p.rows.push_back(make_float_slider("Rain Intensity", "Overrides precipitation intensity (0.0 to 1.0).",
        wst.rain_intensity, 0.0f, 1.0f, 0.1f, "%.1f",
        [this](float v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); world_.rain_intensity = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_RAIN, v);
            });
        }));

    p.rows.push_back(make_float_slider("Wind Speed", "Overrides global wind speed (0.0 to 50.0).",
        wst.wind_speed, 0.0f, 50.0f, 5.0f, "%.0f",
        [this](float v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); world_.wind_speed = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_WIND_SPEED, v);
            });
        }));

    p.rows.push_back(make_action("Clear Weather Override", "Resets weather overrides, rain, wind, and unfreezes.",
        [this]() {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                world_.freeze_weather = false;
                world_.rain_intensity = 0.0f;
                world_.wind_speed = 0.0f;
            }
            enqueue([this]() {
                inv_.call<void>(natives::hash::SET_WEATHER_TYPE_FROZEN, false);
                inv_.call<void>(natives::hash::CLEAR_OVERRIDE_WEATHER);
                inv_.call<void>(natives::hash::CLEAR_WEATHER_TYPE_PERSIST);
                inv_.call<void>(natives::hash::SET_RAIN, -1.0f);
                inv_.call<void>(natives::hash::SET_WIND_SPEED, -1.0f);
                notify("Weather overrides cleared");
            });
        }));

    return p;
}

MenuPage Trainer::build_time_page() {
    WorldState wst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        wst = world_;
    }

    MenuPage p{};
    p.id = "world_time";
    p.subtitle = "TIME OF DAY";

    auto add_time_preset = [&](const char* label, int32_t hour, int32_t minute) {
        p.rows.push_back(make_action(label, "Sets the in-game clock to this time.",
            [this, label, hour, minute]() {
                enqueue([this, label, hour, minute]() {
                    inv_.call<void>(natives::hash::SET_CLOCK_TIME, hour, minute, static_cast<int32_t>(0), true);
                    notify(std::string("Time: ") + label);
                });
            }));
    };

    add_time_preset("Morning (08:00)",    8,  0);
    add_time_preset("Noon (12:00)",      12,  0);
    add_time_preset("Afternoon (16:00)", 16,  0);
    add_time_preset("Sunset (19:30)",    19, 30);
    add_time_preset("Night (23:00)",     23,  0);
    add_time_preset("Midnight (00:00)",   0,  0);

    p.rows.push_back(make_section("CLOCK CONTROLS"));

    p.rows.push_back(make_action("+1 Hour", "Advances the in-game clock by one hour.",
        [this]() {
            enqueue([this]() {
                const int32_t h = (inv_.call<int32_t>(natives::hash::GET_CLOCK_HOURS) + 1) % 24;
                const int32_t m = inv_.call<int32_t>(natives::hash::GET_CLOCK_MINUTES);
                inv_.call<void>(natives::hash::SET_CLOCK_TIME, h, m, static_cast<int32_t>(0), true);
            });
        }));

    p.rows.push_back(make_action("-1 Hour", "Rewinds the in-game clock by one hour.",
        [this]() {
            enqueue([this]() {
                const int32_t h = (inv_.call<int32_t>(natives::hash::GET_CLOCK_HOURS) + 23) % 24;
                const int32_t m = inv_.call<int32_t>(natives::hash::GET_CLOCK_MINUTES);
                inv_.call<void>(natives::hash::SET_CLOCK_TIME, h, m, static_cast<int32_t>(0), true);
            });
        }));

    p.rows.push_back(make_toggle("Freeze Time", "Pauses progression of the in-game clock.", wst.freeze_time,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); world_.freeze_time = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::PAUSE_CLOCK, v, false);
            });
        }));

    return p;
}

MenuPage Trainer::build_misc_page() {
    MiscState mst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        mst = misc_;
    }

    MenuPage p{};
    p.id = "misc";
    p.subtitle = "MISC & RADIO";

    p.rows.push_back(make_action("Next Radio Track", "Skips forward to the next track on the active radio station.",
        [this]() {
            enqueue([this]() {
                inv_.call<void>(natives::hash::SKIP_RADIO_FORWARD);
                notify("Skipped radio track");
            });
        }));

    p.rows.push_back(make_toggle("Hide HUD", "Toggles the game's global HUD visibility.", mst.hide_hud,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); misc_.hide_hud = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_HUD_ENABLED, !v);
            });
        }));

    p.rows.push_back(make_toggle("Hide Minimap", "Toggles minimap visibility override.", mst.hide_minimap,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); misc_.hide_minimap = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_SHOW_MINIMAP_OVERRIDE, !v);
            });
        }));

    p.rows.push_back(make_action("Clear Timecycle Modifier", "Removes any active screen/post-FX timecycle modifier.",
        [this]() {
            enqueue([this]() {
                inv_.call<void>(natives::hash::CLEAR_TIMECYCLE_MODIFIER);
                notify("Timecycle modifier cleared");
            });
        }));

    p.rows.push_back(make_toggle("Pause Game", "Pauses or resumes the game world simulation.", mst.game_paused,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); misc_.game_paused = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_GAME_PAUSED, v);
            });
        }));

    return p;
}

MenuPage Trainer::build_settings_page() {
    const MenuSettings cfg = menu_settings();

    MenuPage p{};
    p.id = "settings";
    p.subtitle = "SETTINGS";

    p.rows.push_back(make_choice("Theme", "Switches header banner and accent color palette.",
        {"Classic Blue", "Vice Dusk", "Crimson", "Emerald", "Midnight"}, cfg.theme,
        [this](int idx) {
            auto s = menu_settings();
            s.theme = idx;
            set_menu_settings(s);
        }));

    p.rows.push_back(make_float_slider("Menu Width", "Normalized menu width (0.18 to 0.30 of screen width).",
        cfg.width, 0.18f, 0.30f, 0.005f, "%.3f",
        [this](float v) {
            auto s = menu_settings();
            s.width = v;
            set_menu_settings(s);
        }));

    p.rows.push_back(make_float_slider("Position X", "Horizontal menu anchor (0.01 to 0.75).",
        cfg.pos_x, 0.01f, 0.75f, 0.01f, "%.2f",
        [this](float v) {
            auto s = menu_settings();
            s.pos_x = v;
            set_menu_settings(s);
        }));

    p.rows.push_back(make_float_slider("Position Y", "Vertical menu anchor (0.01 to 0.40).",
        cfg.pos_y, 0.01f, 0.40f, 0.01f, "%.2f",
        [this](float v) {
            auto s = menu_settings();
            s.pos_y = v;
            set_menu_settings(s);
        }));

    p.rows.push_back(make_choice("Toggle Key", "Primary hotkey to open or hide the menu.",
        {"F4", "Insert", "F5", "Home"}, toggle_vk_to_index(cfg.toggle_vk),
        [this](int idx) {
            auto s = menu_settings();
            const size_t clamped = static_cast<size_t>(std::clamp(idx, 0, static_cast<int>(kToggleKeyVks.size()) - 1));
            s.toggle_vk = kToggleKeyVks[clamped];
            set_menu_settings(s);
        }));

    p.rows.push_back(make_section("PERSISTENCE"));

    p.rows.push_back(make_action("Save Settings Now", "Writes settings to %LOCALAPPDATA%\\VISE\\vise-menu.json.",
        [this]() {
            if (save_settings(menu_settings())) {
                notify("Settings saved");
            } else {
                notify("Failed to save settings");
            }
        }));

    p.rows.push_back(make_action("Load Saved Settings", "Reloads persisted settings from vise-menu.json.",
        [this]() {
            load_settings();
            notify("Settings reloaded");
        }));

    p.rows.push_back(make_action("Reset Defaults", "Restores default theme, position, width, and F4 hotkey.",
        [this]() {
            set_menu_settings(MenuSettings{});
            notify("Settings reset to defaults");
        }));

    return p;
}

} // namespace vise_menu

#include "carry_spawner_logic.hpp"
#include "explosion_catalog.hpp"
#include "input_nav.hpp"
#include "leonida_landmarks.hpp"
#include "luau_script_manager.hpp"
#include "menu_settings.hpp"
#include "vehicle_catalog.hpp"
#include "vehicle_favorites.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_set>

namespace {

int g_failures = 0;

void check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] portable_logic_tests.cpp:%d: %s\n", line, expr);
        ++g_failures;
    }
}

#define CHECK(expr) check(static_cast<bool>(expr), #expr, __LINE__)

struct ScopedTempDir {
    std::filesystem::path path;
    explicit ScopedTempDir(std::string_view suffix) {
        std::error_code ec;
        path = std::filesystem::temp_directory_path(ec) / ("vise_menu_portable_" + std::string(suffix));
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }
    ~ScopedTempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

void test_input_nav() {
    using namespace vise_menu;

    CHECK(std::string_view(gamepad_combo_label(static_cast<int>(GamepadCombo::RbDpadLeft))) == "RB + D-Pad Left");
    CHECK(std::string_view(gamepad_combo_short_hint(static_cast<int>(GamepadCombo::RbA))) == "RB+A");

    GamepadNavPoller poller;
    const auto chord = static_cast<std::uint16_t>(kXInputRightShoulder | kXInputDpadLeft);
    const auto a1 = poller.poll(chord, /*menu_open=*/false, /*gamepad_enabled=*/true,
                                static_cast<int>(GamepadCombo::RbDpadLeft), 100);
    CHECK(a1.toggle && !a1.left);

    // Holding chord does not re-trigger or leak D-Pad Left until released.
    const auto a2 = poller.poll(chord, /*menu_open=*/true, /*gamepad_enabled=*/true,
                                static_cast<int>(GamepadCombo::RbDpadLeft), 600);
    CHECK(!a2.any());

    // Release, then test initial press + key repeat on D-Pad Down.
    CHECK(!poller.poll(0u, true, true, 0, 650).any());
    CHECK(poller.poll(kXInputDpadDown, true, true, 0, 700).down);
    CHECK(!poller.poll(kXInputDpadDown, true, true, 0, 900).down);
    CHECK(poller.poll(kXInputDpadDown, true, true, 0, 1050).down);

    // Menu closed suppresses navigation inputs.
    CHECK(!poller.poll(kXInputDpadUp, false, true, 0, 1200).any());
    CHECK(should_suppress_game_vk(0x26u, /*menu_open=*/true, /*filter_active=*/false));
    CHECK(!should_suppress_game_vk(0x26u, /*menu_open=*/false, /*filter_active=*/false));
}

void test_menu_settings() {
    using namespace vise_menu;

    CHECK(is_valid_quick_hotkey_vk(0));
    CHECK(sanitize_quick_hotkey_vk(0xDEAD) == 0);
    CHECK(std::string_view(quick_hotkey_vk_label(0)) == "Off");

    MenuSettings raw_ui{};
    raw_ui.theme = 99;
    raw_ui.ui_scale = 5.0f;
    raw_ui.menu_opacity = -1.0f;
    raw_ui.toggle_vk = 0x1234;
    const MenuSettings clean_ui = sanitize_menu_settings(raw_ui);
    CHECK(clean_ui.theme == static_cast<int>(ThemeId::Count) - 1);
    CHECK(clean_ui.ui_scale <= 1.50f && clean_ui.menu_opacity >= 0.80f);
    CHECK(clean_ui.toggle_vk == 0x73);

    ScopedTempDir tmp("settings");
    MenuSettingsStore store(tmp.path / "vise-menu-settings.json");
    MenuProfileData prof{};
    prof.ui.theme = static_cast<int>(ThemeId::ViceDusk);
    prof.prefs.speedometer_enabled = true;
    prof.prefs.speed_use_mph = true;
    prof.prefs.godmode = true;
    prof.bookmarks.push_back(CustomBookmark{"Vice Beach", 120.5f, -400.25f, 12.0f, 1.5f});
    store.set_data(prof);
    CHECK(store.save());

    MenuProfileData parsed{};
    CHECK(MenuSettingsStore::parse_json(store.serialize_json(), parsed));
    CHECK(parsed.ui.theme == static_cast<int>(ThemeId::ViceDusk));
    CHECK(parsed.prefs.speedometer_enabled && parsed.prefs.speed_use_mph && parsed.prefs.godmode);
    CHECK(parsed.bookmarks.size() == 1u && parsed.bookmarks[0].name == "Vice Beach");

    MenuSettingsStore reloaded(tmp.path / "vise-menu-settings.json");
    CHECK(reloaded.load());
    CHECK(reloaded.data().ui.theme == static_cast<int>(ThemeId::ViceDusk));
    CHECK(reloaded.data().bookmarks.size() == 1u);
}

void test_vehicle_favorites() {
    using namespace vise_menu;

    VehicleFavoritesStore store;
    CHECK(store.toggle_favorite("  Banshee  "));
    CHECK(store.is_favorite("banshee"));
    CHECK(store.top_favorite().has_value() && *store.top_favorite() == "banshee");

    store.record_recent_spawn("Banshee", "Bravado Banshee");
    store.record_recent_spawn("Sultan", "Karin Sultan");
    CHECK(store.recent_spawns().size() == 2u);
    CHECK(store.recent_spawns()[0].model == "sultan");

    VehiclePreset p{};
    p.name = "Drift Spec";
    p.model = "Banshee";
    p.top_speed_mult = 99.0f; // clamped by sanitize_vehicle_preset
    store.add_preset(p);
    CHECK(store.presets().size() == 1u);
    CHECK(store.presets()[0].top_speed_mult <= 5.0f);

    const std::string json = store.serialize_json();
    VehicleFavoritesStore loaded;
    CHECK(loaded.parse_json(json));
    CHECK(loaded.is_favorite("banshee"));
    CHECK(loaded.presets().size() == 1u && loaded.presets()[0].name == "Drift Spec");
    CHECK(loaded.recent_spawns().size() == 2u);
}

void test_luau_script_manager() {
    using namespace vise_menu;

    CHECK(is_valid_luau_filename("demo_script.luau"));
    CHECK(!is_valid_luau_filename("../escape.luau"));
    CHECK(!is_valid_luau_filename("CON.luau"));
    CHECK(!is_valid_luau_filename("notes.txt"));
    CHECK(format_luau_display_name("my_cool_mod.luau") == "My Cool Mod");
    CHECK(!format_script_size(1536u).empty());

    ScopedTempDir tmp("luau");
    LuauScriptManager mgr(tmp.path);
    const auto created = mgr.create_starter_script();
    CHECK(created.ok);

    auto snap = mgr.scan();
    CHECK(snap.scripts_dir_exists && !snap.scripts_dir_rejected);
    CHECK(snap.active_count == 1u && snap.scripts.size() == 1u);

    const std::string fname = snap.scripts[0].filename;
    CHECK(mgr.disable_script(fname).ok);
    snap = mgr.scan();
    CHECK(snap.active_count == 0u && snap.disabled_count == 1u);

    CHECK(mgr.enable_script(fname).ok);
    snap = mgr.scan();
    CHECK(snap.active_count == 1u && snap.disabled_count == 0u);
}

void test_leonida_landmarks() {
    using namespace vise_menu;

    CHECK(kTeleportPresets.size() == 27u);
    CHECK(!is_within_leonida_bounds(kLeonidaMaxX + 10.0f, 0.0f));
    CHECK(std::string_view(classify_leonida_region(kLeonidaMaxX + 10.0f, 0.0f)) == "Out of Bounds");

    for (const auto& preset : kTeleportPresets) {
        CHECK(preset.name != nullptr && std::string_view(preset.name).size() > 0u);
        CHECK(std::isfinite(preset.x) && std::isfinite(preset.y) && std::isfinite(preset.fallback_z));
        CHECK(is_within_leonida_bounds(preset.x, preset.y));
        CHECK(std::string_view(classify_leonida_region(preset.x, preset.y)) != "Out of Bounds");
    }
}

void test_vehicle_catalog() {
    using namespace vise_menu;

    CHECK(kVehicleCategories.size() == 25u);
    CHECK(kVehicleCatalog.size() == 329u);
    CHECK(find_vehicle_category(kVehicleCategories[0].id) != nullptr);
    CHECK(find_vehicle_category("nonexistent_category") == nullptr);

    std::unordered_set<std::string_view> models;
    for (const auto& v : kVehicleCatalog) {
        CHECK(v.model != nullptr && v.display != nullptr);
        CHECK(find_vehicle_category(v.category) != nullptr);
        CHECK(models.insert(v.model).second);
    }
    const auto* first = find_catalog_vehicle_by_model(kVehicleCatalog[0].model);
    CHECK(first != nullptr && std::string_view(first->model) == kVehicleCatalog[0].model);
    CHECK(find_catalog_vehicle_by_hash(natives::model_hash64(kVehicleCatalog[0].model)) == first);
}

void test_explosion_catalog() {
    using namespace vise_menu;

    CHECK(kVerifiedExplosionTags.size() == 59u);
    const auto* rocket = find_explosion_tag(kExplosionTagDefault);
    CHECK(rocket != nullptr && std::string_view(rocket->enum_name) == "EXP_TAG_ROCKET");
    CHECK(find_explosion_tag_by_name("EXP_TAG_ROCKET") == rocket);
    CHECK(find_explosion_tag(999) == nullptr);
    CHECK(format_explosion_tag_label(kExplosionTagDefault) == "38: Rocket");
    CHECK(format_explosion_tag_label(999) == "999: Uncracked Tag");

    std::unordered_set<int32_t> ids;
    for (const auto& e : kVerifiedExplosionTags) {
        CHECK(e.id >= kExplosionTagMin && e.id <= kExplosionTagMax);
        CHECK(ids.insert(e.id).second);
    }
}

void test_carry_smoothing_and_sanitization() {
    using namespace vise_menu;

    const double qnan = std::numeric_limits<double>::quiet_NaN();
    const double pinf = std::numeric_limits<double>::infinity();
    const double ninf = -std::numeric_limits<double>::infinity();
    const float  fnan = std::numeric_limits<float>::quiet_NaN();
    const float  finf = std::numeric_limits<float>::infinity();

    CHECK(sanitize_carry_dt(qnan) == 0.0);
    CHECK(sanitize_carry_dt(pinf) == 0.0);
    CHECK(sanitize_carry_dt(ninf) == 0.0);
    CHECK(sanitize_carry_dt(-0.5) == 0.0);
    CHECK(sanitize_carry_dt(0.0) == 0.0);
    CHECK(std::fabs(sanitize_carry_dt(0.016) - 0.016) < 1e-12);
    CHECK(std::fabs(sanitize_carry_dt(5.0) - kMaxCarrySmoothDt) < 1e-12);

    // Initial snap when has_pos is false.
    vise::Vec3 hold{0.0f, 0.0f, 0.0f};
    bool has_pos = false;
    const vise::Vec3 target1{10.0f, 20.0f, 30.0f};
    CHECK(step_carry_hold_position(hold, has_pos, target1, 0.016));
    CHECK(has_pos && is_finite_vec3(hold));
    CHECK(hold.x == 10.0f && hold.y == 20.0f && hold.z == 30.0f);

    // Smooth step with normal dt moves strictly toward target2.
    const vise::Vec3 target2{20.0f, 20.0f, 30.0f};
    CHECK(step_carry_hold_position(hold, has_pos, target2, 0.016));
    CHECK(is_finite_vec3(hold));
    CHECK(hold.x > 10.0f && hold.x < 20.0f);

    // NaN dt must not propagate NaN into hold_pos.
    const vise::Vec3 target3{42.0f, -15.0f, 7.5f};
    CHECK(step_carry_hold_position(hold, has_pos, target3, qnan));
    CHECK(is_finite_vec3(hold));
    CHECK(hold.x == 42.0f && hold.y == -15.0f && hold.z == 7.5f);

    // +Inf, -Inf, and negative dt snap cleanly without producing non-finite coords.
    const vise::Vec3 target4{1.0f, 2.0f, 3.0f};
    CHECK(step_carry_hold_position(hold, has_pos, target4, pinf));
    CHECK(is_finite_vec3(hold) && hold.x == 1.0f);
    const vise::Vec3 target5{4.0f, 5.0f, 6.0f};
    CHECK(step_carry_hold_position(hold, has_pos, target5, ninf));
    CHECK(is_finite_vec3(hold) && hold.x == 4.0f);
    const vise::Vec3 target6{7.0f, 8.0f, 9.0f};
    CHECK(step_carry_hold_position(hold, has_pos, target6, -1.0));
    CHECK(is_finite_vec3(hold) && hold.x == 7.0f);

    // Large finite dt clamps to 0.1s.
    hold = {0.0f, 0.0f, 0.0f};
    has_pos = true;
    CHECK(step_carry_hold_position(hold, has_pos, vise::Vec3{10.0f, 0.0f, 0.0f}, 5.0));
    const float expected_x = 10.0f * (1.0f - std::exp(-kCarrySmoothRate * static_cast<float>(kMaxCarrySmoothDt)));
    CHECK(is_finite_vec3(hold) && std::fabs(hold.x - expected_x) < 1e-4f);

    // Corrupted hold_pos recovers cleanly to finite target.
    hold = {fnan, finf, -finf};
    has_pos = true;
    CHECK(step_carry_hold_position(hold, has_pos, target1, 0.016));
    CHECK(is_finite_vec3(hold) && hold.x == 10.0f && hold.y == 20.0f && hold.z == 30.0f);

    // Non-finite target_pos is rejected without corrupting existing hold_pos.
    CHECK(!step_carry_hold_position(hold, has_pos, vise::Vec3{fnan, 0.0f, 0.0f}, 0.016));
    CHECK(is_finite_vec3(hold) && hold.x == 10.0f);
    CHECK(!step_carry_hold_position(hold, has_pos, vise::Vec3{0.0f, finf, 0.0f}, 0.016));
    CHECK(is_finite_vec3(hold) && hold.y == 20.0f);

    // Extreme coordinate delta that overflows float subtraction falls back cleanly.
    const float fmax = std::numeric_limits<float>::max();
    hold = {-fmax, 0.0f, 0.0f};
    has_pos = true;
    CHECK(step_carry_hold_position(hold, has_pos, vise::Vec3{fmax, 1.0f, 2.0f}, 0.016));
    CHECK(is_finite_vec3(hold) && hold.x == fmax);
}

void test_script_task_token_cache() {
    using namespace vise_menu;

    ScriptTaskTokenCache<4u> cache;
    constexpr std::uintptr_t kProgA = 0x100000u;
    constexpr std::uintptr_t kProgB = 0x200000u;
    constexpr std::uintptr_t kTab1  = 0x500000u;
    constexpr std::uintptr_t kTab2  = 0x600000u;
    constexpr std::uint64_t  kHash1 = 0x1111222233334444ull;
    constexpr std::uint64_t  kHash2 = 0x5555666677778888ull;

    CHECK(cache.lookup(kProgA, kTab1, 4u, kHash1) == 0u);

    // Zero / invalid keys or token are ignored.
    cache.insert(0u, kTab1, 4u, kHash1, 10u);
    cache.insert(kProgA, 0u, 4u, kHash1, 10u);
    cache.insert(kProgA, kTab1, 0u, kHash1, 10u);
    cache.insert(kProgA, kTab1, 4u, 0u, 10u);
    cache.insert(kProgA, kTab1, 4u, kHash1, 0u);
    CHECK(cache.lookup(kProgA, kTab1, 4u, kHash1) == 0u);

    // Exact match hits.
    cache.insert(kProgA, kTab1, 4u, kHash1, 42u);
    CHECK(cache.lookup(kProgA, kTab1, 4u, kHash1) == 42u);

    // Mismatch on prog, tab, range_count, or hash must miss.
    CHECK(cache.lookup(kProgB, kTab1, 4u, kHash1) == 0u);
    CHECK(cache.lookup(kProgA, kTab2, 4u, kHash1) == 0u);
    CHECK(cache.lookup(kProgA, kTab1, 5u, kHash1) == 0u);
    CHECK(cache.lookup(kProgA, kTab1, 4u, kHash2) == 0u);

    // Reused scrProgram* address with new tab or range_count updates in place.
    cache.insert(kProgA, kTab2, 6u, kHash1, 99u);
    CHECK(cache.lookup(kProgA, kTab1, 4u, kHash1) == 0u);
    CHECK(cache.lookup(kProgA, kTab2, 6u, kHash1) == 99u);

    // Ring buffer wrap-around evicts oldest slot cleanly.
    cache.insert(kProgB, kTab1, 2u, kHash1, 101u);
    cache.insert(kProgB, kTab1, 2u, kHash2, 102u);
    cache.insert(0x300000u, kTab1, 3u, kHash1, 103u);
    cache.insert(0x400000u, kTab1, 3u, kHash1, 104u); // evicts slot 0 (kProgA, kHash1)
    CHECK(cache.lookup(kProgA, kTab2, 6u, kHash1) == 0u);
    CHECK(cache.lookup(kProgB, kTab1, 2u, kHash1) == 101u);
    CHECK(cache.lookup(0x400000u, kTab1, 3u, kHash1) == 104u);

    cache.clear();
    CHECK(cache.lookup(0x400000u, kTab1, 3u, kHash1) == 0u);
}

} // namespace

int main() {
    test_input_nav();
    test_menu_settings();
    test_vehicle_favorites();
    test_luau_script_manager();
    test_leonida_landmarks();
    test_vehicle_catalog();
    test_explosion_catalog();
    test_carry_smoothing_and_sanitization();
    test_script_task_token_cache();

    if (g_failures != 0) {
        std::fprintf(stderr, "vise_menu_portable_tests: %d failure(s)\n", g_failures);
        return EXIT_FAILURE;
    }
    std::printf("vise_menu_portable_tests: PASS (9/9 suites)\n");
    return EXIT_SUCCESS;
}

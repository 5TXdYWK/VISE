#include "explosion_catalog.hpp"
#include "input_nav.hpp"
#include "leonida_landmarks.hpp"
#include "luau_script_manager.hpp"
#include "menu_settings.hpp"
#include "scarlett_runtime.hpp"
#include "vehicle_catalog.hpp"
#include "vehicle_favorites.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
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

void test_clock_pause_route() {
    using namespace vise_menu::scarlett;

    // Offline / mock / non-1.0.2.1 host always invokes CLOCK::PAUSE_CLOCK native.
    CHECK(select_clock_pause_route(false, false, false) == ClockPauseRoute::Native);
    CHECK(select_clock_pause_route(false, true, false) == ClockPauseRoute::Native);

    // Mapped 1.0.2.1 image with verified script handler probe & non-null handler uses native safely.
    CHECK(select_clock_pause_route(true, true, true) == ClockPauseRoute::Native);

    // Mapped 1.0.2.1 image with null script handler (non-script thread or containerless script)
    // MUST bypass CLOCK::PAUSE_CLOCK (which dereferences [handler + 0x123] at +0x29974E8 without
    // a null check while holding mutex 0x14AAD44E0) and write g_clockPaused directly.
    CHECK(select_clock_pause_route(true, true, false) == ClockPauseRoute::DirectGlobalFlag);

    // Mapped 1.0.2.1 image where handler probe prologue check failed must also take the safe fallback.
    CHECK(select_clock_pause_route(true, false, false) == ClockPauseRoute::DirectGlobalFlag);
    CHECK(select_clock_pause_route(true, false, true) == ClockPauseRoute::DirectGlobalFlag);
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
    test_clock_pause_route();

    if (g_failures != 0) {
        std::fprintf(stderr, "vise_menu_portable_tests: %d failure(s)\n", g_failures);
        return EXIT_FAILURE;
    }
    std::printf("vise_menu_portable_tests: PASS (8/8 suites)\n");
    return EXIT_SUCCESS;
}

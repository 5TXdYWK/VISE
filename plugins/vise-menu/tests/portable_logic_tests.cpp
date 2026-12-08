#include "explosion_catalog.hpp"
#include "input_nav.hpp"
#include "leonida_landmarks.hpp"
#include "luau_script_manager.hpp"
#include "menu_settings.hpp"
#include "vehicle_catalog.hpp"
#include "object_ped_catalog.hpp"
#include "vehicle_favorites.hpp"
#include "wardrobe_logic.hpp"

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

void test_wardrobe_logic() {
    using namespace vise_menu;
    using namespace vise_menu::wardrobe_logic;

    // 1. Container selection: Lucia requested when only Jason exists must fail cleanly.
    struct MockContainer {
        bool is_male = true;
    };
    const std::vector<MockContainer> empty_containers{};
    CHECK(!select_wardrobe_container_index(empty_containers, 0, false).has_value());
    CHECK(!select_wardrobe_container_index(empty_containers, 1, true).has_value());
    CHECK(!select_wardrobe_container_index(empty_containers, -1, true).has_value());

    const std::vector<MockContainer> jason_only{{true}};
    CHECK(!select_wardrobe_container_index(jason_only, /*want_male=*/0, /*resolved_is_male=*/false).has_value());
    const auto jason_exact = select_wardrobe_container_index(jason_only, /*want_male=*/1, /*resolved_is_male=*/false);
    CHECK(jason_exact.has_value() && *jason_exact == 0u);
    const auto auto_fallback = select_wardrobe_container_index(jason_only, /*want_male=*/-1, /*resolved_is_male=*/false);
    CHECK(auto_fallback.has_value() && *auto_fallback == 0u);

    const std::vector<MockContainer> lucia_only{{false}};
    CHECK(!select_wardrobe_container_index(lucia_only, /*want_male=*/1, /*resolved_is_male=*/true).has_value());
    const auto lucia_exact = select_wardrobe_container_index(lucia_only, /*want_male=*/0, /*resolved_is_male=*/true);
    CHECK(lucia_exact.has_value() && *lucia_exact == 0u);

    const std::vector<MockContainer> both_protags{{true}, {false}};
    const auto pick_lucia = select_wardrobe_container_index(both_protags, /*want_male=*/0, /*resolved_is_male=*/true);
    CHECK(pick_lucia.has_value() && *pick_lucia == 1u);
    const auto pick_jason = select_wardrobe_container_index(both_protags, /*want_male=*/1, /*resolved_is_male=*/false);
    CHECK(pick_jason.has_value() && *pick_jason == 0u);
    const auto auto_lucia = select_wardrobe_container_index(both_protags, /*want_male=*/-1, /*resolved_is_male=*/false);
    CHECK(auto_lucia.has_value() && *auto_lucia == 1u);

    // 2. Layered shirt + full-body jumpsuit stripping (no unequipped==0 gate, no duplicates, body protected).
    struct MockItem {
        uint32_t item_hash = 0u;
        bool worn = false;
    };
    constexpr uint32_t kShirtHash    = 0x11110001u;
    constexpr uint32_t kJumpsuitHash = 0x11110002u;
    constexpr uint32_t kPantsHash    = 0x11110003u;
    constexpr uint32_t kHatHash      = 0x11110004u;
    constexpr uint32_t kUnwornShirt  = 0x11110005u;

    const auto lookup_cat = [](uint32_t h) noexcept -> std::optional<uint16_t> {
        switch (h) {
            case kShirtHash:    return static_cast<uint16_t>(0u);  // T-Shirts & Tops
            case kJumpsuitHash: return static_cast<uint16_t>(8u);  // Dresses & Jumpsuits (full-body)
            case kPantsHash:    return static_cast<uint16_t>(10u); // Pants
            case kHatHash:      return static_cast<uint16_t>(17u); // Hats & Caps
            case kUnwornShirt:  return static_cast<uint16_t>(1u);  // Shirts
            default:            return std::nullopt;
        }
    };

    const std::vector<MockItem> layered_items{
        {kWardrobeBodyFemaleItem, true}, // idx 0: body (must never be stripped)
        {kShirtHash,              true}, // idx 1: layered shirt
        {kJumpsuitHash,           true}, // idx 2: full-body jumpsuit
        {kPantsHash,              true}, // idx 3: pants
        {kHatHash,                true}, // idx 4: hat
        {kUnwornShirt,           false}, // idx 5: unworn shirt
    };

    const auto strip_shirt = plan_wardrobe_strip(layered_items, natives::joaat32("shirts_full"), true, lookup_cat);
    CHECK(strip_shirt.affects_full_body);
    CHECK(strip_shirt.should_clear_story_overrides);
    CHECK(strip_shirt.item_indices.size() == 2u);
    CHECK(strip_shirt.item_indices[0] == 1u && strip_shirt.item_indices[1] == 2u);

    const auto strip_pants = plan_wardrobe_strip(layered_items, natives::joaat32("pants"), true, lookup_cat);
    CHECK(strip_pants.affects_full_body);
    CHECK(strip_pants.item_indices.size() == 2u);
    CHECK(strip_pants.item_indices[0] == 2u && strip_pants.item_indices[1] == 3u);

    const auto strip_outfits = plan_wardrobe_strip(layered_items, natives::joaat32("outfits"), true, lookup_cat);
    CHECK(strip_outfits.affects_full_body);
    CHECK(strip_outfits.item_indices.size() == 1u && strip_outfits.item_indices[0] == 2u);

    const auto strip_hats = plan_wardrobe_strip(layered_items, natives::joaat32("hats"), true, lookup_cat);
    CHECK(!strip_hats.affects_full_body);
    CHECK(strip_hats.should_clear_story_overrides);
    CHECK(strip_hats.item_indices.size() == 1u && strip_hats.item_indices[0] == 4u);

    const std::vector<MockItem> body_only{{kWardrobeBodyMaleItem, true}};
    const auto strip_hat_empty = plan_wardrobe_strip(body_only, natives::joaat32("hats"), true, lookup_cat);
    CHECK(strip_hat_empty.item_indices.empty() && !strip_hat_empty.should_clear_story_overrides);
    const auto strip_outfit_empty = plan_wardrobe_strip(body_only, natives::joaat32("outfits"), true, lookup_cat);
    CHECK(strip_outfit_empty.item_indices.empty() && strip_outfit_empty.should_clear_story_overrides);
    const auto strip_outfit_noclear = plan_wardrobe_strip(body_only, natives::joaat32("outfits"), false, lookup_cat);
    CHECK(strip_outfit_noclear.item_indices.empty() && !strip_outfit_noclear.should_clear_story_overrides);

    // 3. kWardrobeStripTags category mapping coverage and invariants.
    CHECK(kWardrobeStripTags.size() == 10u);
    std::unordered_set<uint32_t> seen_tags;
    for (const auto& entry : kWardrobeStripTags) {
        CHECK(entry.tag_name != nullptr && entry.display_name != nullptr);
        CHECK(entry.tag_hash == natives::joaat32(entry.tag_name));
        CHECK(seen_tags.insert(entry.tag_hash).second);

        int matched_clothing = 0;
        for (uint16_t cat = 0u; cat <= 29u; ++cat) {
            if (wardrobe_category_matches_strip_tag(entry.tag_hash, cat)) {
                ++matched_clothing;
            }
        }
        CHECK(matched_clothing > 0);

        // Hair & body categories (31..42) must never be matched by clothing strip tags.
        for (uint16_t cat = 31u; cat <= 42u; ++cat) {
            CHECK(!wardrobe_category_matches_strip_tag(entry.tag_hash, cat));
            CHECK(!wardrobe_category_should_strip(entry.tag_hash, cat));
        }
    }

    // Every clothing category 0..29 maps to exactly one kWardrobeStripTags entry.
    for (uint16_t cat = 0u; cat <= 29u; ++cat) {
        int owners = 0;
        for (const auto& entry : kWardrobeStripTags) {
            if (wardrobe_category_matches_strip_tag(entry.tag_hash, cat)) {
                ++owners;
            }
        }
        CHECK(owners == 1);
    }

    CHECK(strip_tag_affects_full_body(natives::joaat32("outfits")));
    CHECK(strip_tag_affects_full_body(natives::joaat32("shirts_full")));
    CHECK(strip_tag_affects_full_body(natives::joaat32("pants")));
    CHECK(!strip_tag_affects_full_body(natives::joaat32("hats")));
    CHECK(!strip_tag_affects_full_body(natives::joaat32("coats")));
    CHECK(!wardrobe_category_matches_strip_tag(0u, 0u));
    CHECK(!wardrobe_category_matches_strip_tag(natives::joaat32("unknown_slot"), 8u));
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
    test_wardrobe_logic();

    if (g_failures != 0) {
        std::fprintf(stderr, "vise_menu_portable_tests: %d failure(s)\n", g_failures);
        return EXIT_FAILURE;
    }
    std::printf("vise_menu_portable_tests: PASS (8/8 suites)\n");
    return EXIT_SUCCESS;
}

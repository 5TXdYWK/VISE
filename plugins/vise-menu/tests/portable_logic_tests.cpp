#include "explosion_catalog.hpp"
#include "first_person_controller.hpp"
#include "input_nav.hpp"
#include "leonida_landmarks.hpp"
#include "luau_script_manager.hpp"
#include "menu_settings.hpp"
#include "scarlett_runtime.hpp"
#include "vehicle_catalog.hpp"
#include "vehicle_favorites.hpp"

#include <cmath>
#include <cstddef>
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

struct FakeCameraComponent {
    std::uint64_t vtable = 0u;
    std::uint8_t pad0[0x90]{};
    std::int32_t mode = 0;      // +0x98
    std::uint8_t pad1[0x0C]{};
    std::int32_t req = -1;      // +0xA8
};
static_assert(offsetof(FakeCameraComponent, mode) == vise_menu::scarlett::kFpModeOff);
static_assert(offsetof(FakeCameraComponent, req) == vise_menu::scarlett::kFpRequestOff);

struct FakeFpHarness {
    static constexpr std::uintptr_t kFakeBase = 0x140000000ull;

    bool verify_ok = true;
    bool arm_ok = true;
    bool fail_reads = false;
    bool fail_writes = false;
    std::uintptr_t captured_slot = 0u;

    int verify_calls = 0;
    int arm_calls = 0;
    int disarm_calls = 0;
    int read_i32_calls = 0;
    int write_i32_calls = 0;

    vise_menu::scarlett::FirstPersonControllerOps ops() noexcept {
        vise_menu::scarlett::FirstPersonControllerOps o{};
        o.ctx = this;
        o.verify_binary = [](void* ctx, std::uintptr_t* out_base, const char** out_why) noexcept -> bool {
            auto& h = *static_cast<FakeFpHarness*>(ctx);
            ++h.verify_calls;
            if (!h.verify_ok) {
                *out_why = "mock signature mismatch";
                return false;
            }
            *out_base = kFakeBase;
            *out_why = "";
            return true;
        };
        o.arm_hook = [](void* ctx, const char** out_why) noexcept -> bool {
            auto& h = *static_cast<FakeFpHarness*>(ctx);
            ++h.arm_calls;
            if (!h.arm_ok) {
                *out_why = "mock arm failed";
                return false;
            }
            return true;
        };
        o.disarm_hook = [](void* ctx) noexcept -> bool {
            auto& h = *static_cast<FakeFpHarness*>(ctx);
            ++h.disarm_calls;
            return true;
        };
        o.read_captured_component = [](void* ctx) noexcept -> std::uintptr_t {
            return static_cast<const FakeFpHarness*>(ctx)->captured_slot;
        };
        o.read_u64 = [](void* ctx, std::uintptr_t addr, std::uint64_t& out) noexcept -> bool {
            const auto& h = *static_cast<const FakeFpHarness*>(ctx);
            if (h.fail_reads || addr == 0u) {
                return false;
            }
            out = *reinterpret_cast<const std::uint64_t*>(addr);
            return true;
        };
        o.read_i32 = [](void* ctx, std::uintptr_t addr, std::int32_t& out) noexcept -> bool {
            auto& h = *static_cast<FakeFpHarness*>(ctx);
            ++h.read_i32_calls;
            if (h.fail_reads || addr == 0u) {
                return false;
            }
            out = *reinterpret_cast<const std::int32_t*>(addr);
            return true;
        };
        o.write_i32 = [](void* ctx, std::uintptr_t addr, std::int32_t val) noexcept -> bool {
            auto& h = *static_cast<FakeFpHarness*>(ctx);
            ++h.write_i32_calls;
            if (h.fail_writes || addr == 0u) {
                return false;
            }
            *reinterpret_cast<std::int32_t*>(addr) = val;
            return true;
        };
        return o;
    }
};

void test_first_person_controller() {
    using namespace vise_menu::scarlett;

    // 1. Normal acquire -> apply -> toggle off -> two-step restore (-1 via 0).
    {
        FakeFpHarness h{};
        const auto ops = h.ops();
        FakeCameraComponent comp{};
        comp.vtable = static_cast<std::uint64_t>(FakeFpHarness::kFakeBase + kFpVtableRva);
        comp.mode = kFpModeThird;
        comp.req = kFpReqNone;

        FirstPersonController ctrl{};
        CHECK(ctrl.supported(ops));
        CHECK(h.verify_calls == 1);
        CHECK(std::string_view(ctrl.status(true, false, false, ops)) == "Binding Camera...");

        // First active tick arms the hook.
        ctrl.tick(true, false, 1.0, ops);
        CHECK(ctrl.patched && h.arm_calls == 1 && ctrl.component == 0u);

        // Game thread captures the component; next tick disarms, adopts, and writes +0xA8 = 2.
        h.captured_slot = reinterpret_cast<std::uintptr_t>(&comp);
        ctrl.tick(true, false, 1.1, ops);
        CHECK(!ctrl.patched && h.disarm_calls == 1);
        CHECK(ctrl.component == reinterpret_cast<std::uintptr_t>(&comp));
        CHECK(ctrl.applied && ctrl.saved_req == kFpReqNone);
        CHECK(comp.req == kFpModeFirst);
        CHECK(std::string_view(ctrl.status(true, false, false, ops)) == "Switching...");

        comp.mode = kFpModeFirst;
        CHECK(std::string_view(ctrl.status(true, false, false, ops)) == "Active (1.0.2.1)");

        // Toggle off: put_back writes 0 (third person) and enters restoring state.
        ctrl.tick(false, false, 2.0, ops);
        CHECK(!ctrl.applied && ctrl.restoring);
        CHECK(comp.req == kFpModeThird);

        // Before engine leaves mode 2 and before 2.0s timeout, stay restoring at 0.
        ctrl.tick(false, false, 3.0, ops);
        CHECK(ctrl.restoring && comp.req == kFpModeThird);

        // Once engine transitions to third person, finish_restore restores saved_req (-1).
        comp.mode = kFpModeThird;
        ctrl.tick(false, false, 3.1, ops);
        CHECK(!ctrl.restoring && comp.req == kFpReqNone);
    }

    // 2. put_back() and finish_restore() reject recycled/mismatched vtables without writing +0xA8.
    {
        FakeFpHarness h{};
        const auto ops = h.ops();
        FakeCameraComponent comp{};
        comp.vtable = static_cast<std::uint64_t>(FakeFpHarness::kFakeBase + kFpVtableRva);
        comp.mode = kFpModeFirst;
        comp.req = kFpReqNone;

        FirstPersonController ctrl{};
        ctrl.tick(true, false, 1.0, ops);
        h.captured_slot = reinterpret_cast<std::uintptr_t>(&comp);
        ctrl.tick(true, false, 1.1, ops);
        CHECK(ctrl.applied && comp.req == kFpModeFirst);

        // Simulate UAF/object recycling: vtable no longer matches camera component.
        comp.vtable = 0xDEADBEEFCAFEBABEull;
        comp.req = kFpModeFirst;
        const int writes_before = h.write_i32_calls;
        const int reads_before = h.read_i32_calls;

        // mode() must refuse to read +0x98 from recycled object.
        CHECK(ctrl.mode(ops) == -1);
        CHECK(h.read_i32_calls == reads_before);

        // put_back() must not read or write +0xA8 and must reset stale state safely.
        ctrl.put_back(2.0, ops);
        CHECK(h.write_i32_calls == writes_before);
        CHECK(h.read_i32_calls == reads_before);
        CHECK(comp.req == kFpModeFirst);
        CHECK(ctrl.component == 0u && !ctrl.applied && !ctrl.restoring && !ctrl.faulted);
    }

    // 3. shutdown() disarms, restores saved_req == -1 (never stuck at 0), and resets state cleanly.
    {
        FakeFpHarness h{};
        const auto ops = h.ops();
        FakeCameraComponent comp{};
        comp.vtable = static_cast<std::uint64_t>(FakeFpHarness::kFakeBase + kFpVtableRva);
        comp.mode = kFpModeFirst;
        comp.req = kFpReqNone;

        FirstPersonController ctrl{};
        ctrl.tick(true, false, 1.0, ops);
        h.captured_slot = reinterpret_cast<std::uintptr_t>(&comp);
        ctrl.tick(true, false, 1.1, ops);
        CHECK(ctrl.applied && comp.req == kFpModeFirst && ctrl.saved_req == kFpReqNone);

        // Trigger periodic verify window so hook is also armed when shutdown() runs.
        h.captured_slot = 0u;
        ctrl.tick(true, false, 5.0, ops);
        CHECK(ctrl.patched);

        const int disarms_before = h.disarm_calls;
        ctrl.shutdown(ops);
        CHECK(!ctrl.patched && h.disarm_calls == disarms_before + 1);
        CHECK(comp.req == kFpReqNone); // restored directly to -1, not stuck at 0
        CHECK(ctrl.component == 0u && !ctrl.applied && !ctrl.restoring);
        CHECK(ctrl.next_verify == 0.0 && ctrl.restore_by == 0.0 && ctrl.saved_req == kFpReqNone);

        // Clean hot-reload: next active tick re-arms and re-acquires component.
        const int arms_before_reload = h.arm_calls;
        ctrl.tick(true, false, 0.5, ops);
        CHECK(ctrl.patched && h.arm_calls == arms_before_reload + 1);
        h.captured_slot = reinterpret_cast<std::uintptr_t>(&comp);
        ctrl.tick(true, false, 0.6, ops);
        CHECK(!ctrl.patched && ctrl.applied && comp.req == kFpModeFirst);

        // Case B: shutdown() while mid-restore (restoring == true, +0xA8 == 0, saved_req == -1).
        ctrl.tick(false, false, 1.0, ops);
        CHECK(!ctrl.applied && ctrl.restoring && comp.req == kFpModeThird);
        ctrl.shutdown(ops);
        CHECK(comp.req == kFpReqNone);
        CHECK(ctrl.component == 0u && !ctrl.applied && !ctrl.restoring && ctrl.next_verify == 0.0);

        // Case C: shutdown() with recycled component still disarms without touching +0xA8.
        ctrl.tick(true, false, 2.0, ops);
        h.captured_slot = reinterpret_cast<std::uintptr_t>(&comp);
        ctrl.tick(true, false, 2.1, ops);
        h.captured_slot = 0u;
        ctrl.tick(true, false, 6.0, ops); // re-arm for periodic verify
        CHECK(ctrl.patched && ctrl.applied);
        comp.vtable = 0xBAD0000012345678ull;
        const int writes_before_recycled_sd = h.write_i32_calls;
        ctrl.shutdown(ops);
        CHECK(!ctrl.patched);
        CHECK(h.write_i32_calls == writes_before_recycled_sd);
        CHECK(ctrl.component == 0u && !ctrl.applied && !ctrl.restoring);
    }

    // 4. paused == true never triggers arm() even past next_verify, and finishes restore cleanly.
    {
        FakeFpHarness h{};
        const auto ops = h.ops();
        FakeCameraComponent comp{};
        comp.vtable = static_cast<std::uint64_t>(FakeFpHarness::kFakeBase + kFpVtableRva);
        comp.mode = kFpModeFirst;
        comp.req = kFpReqNone;

        FirstPersonController ctrl{};
        ctrl.tick(true, false, 1.0, ops);
        h.captured_slot = reinterpret_cast<std::uintptr_t>(&comp);
        ctrl.tick(true, false, 1.1, ops);
        CHECK(ctrl.applied && !ctrl.patched && h.arm_calls == 1);
        CHECK(ctrl.next_verify > 4.0);

        // Pause well past next_verify (t = 10.0, 20.0, 100.0): must NEVER call arm().
        ctrl.tick(true, true, 10.0, ops);
        CHECK(h.arm_calls == 1 && !ctrl.patched && !ctrl.applied && ctrl.restoring);
        CHECK(comp.req == kFpModeThird);

        ctrl.tick(true, true, 12.5, ops); // past 2.0s restore timeout
        CHECK(h.arm_calls == 1 && !ctrl.patched && !ctrl.restoring);
        CHECK(comp.req == kFpReqNone);

        ctrl.tick(true, true, 100.0, ops);
        CHECK(h.arm_calls == 1 && !ctrl.patched);

        // Also verify paused when component == 0u never calls arm().
        ctrl.shutdown(ops);
        ctrl.tick(true, true, 200.0, ops);
        CHECK(h.arm_calls == 1 && !ctrl.patched && ctrl.component == 0u);
    }

    // 5. Write fault disables controller for session and disarms cleanly.
    {
        FakeFpHarness h{};
        const auto ops = h.ops();
        FakeCameraComponent comp{};
        comp.vtable = static_cast<std::uint64_t>(FakeFpHarness::kFakeBase + kFpVtableRva);
        comp.mode = kFpModeThird;
        comp.req = kFpReqNone;

        FirstPersonController ctrl{};
        ctrl.tick(true, false, 1.0, ops);
        h.captured_slot = reinterpret_cast<std::uintptr_t>(&comp);
        h.fail_writes = true;
        ctrl.tick(true, false, 1.1, ops);
        CHECK(ctrl.faulted && !ctrl.applied && !ctrl.patched && ctrl.component == 0u);
        CHECK(!ctrl.supported(ops));
    }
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
    test_first_person_controller();

    if (g_failures != 0) {
        std::fprintf(stderr, "vise_menu_portable_tests: %d failure(s)\n", g_failures);
        return EXIT_FAILURE;
    }
    std::printf("vise_menu_portable_tests: PASS (9/9 suites)\n");
    return EXIT_SUCCESS;
}

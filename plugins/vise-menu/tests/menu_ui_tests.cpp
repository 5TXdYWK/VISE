#include "../src/menu_ui.hpp"

#include <imgui.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void check_impl(bool cond, const char* expr, const char* file, int line) {
    if (!cond) {
        std::fprintf(stderr, "FAIL [%s:%d]: %s\n", file, line, expr);
        ++g_failures;
    }
}

#define CHECK(expr) check_impl(static_cast<bool>(expr), #expr, __FILE__, __LINE__)

bool approx_eq(float a, float b, float eps = 1e-4f) noexcept {
    return std::fabs(a - b) <= eps;
}

vise_menu::MenuRow make_header(std::string label) {
    vise_menu::MenuRow r{};
    r.kind = vise_menu::RowKind::SectionHeader;
    r.label = std::move(label);
    return r;
}

vise_menu::MenuRow make_action(std::string label, std::function<void()> cb = {}) {
    vise_menu::MenuRow r{};
    r.kind = vise_menu::RowKind::Action;
    r.label = std::move(label);
    r.description = "Action description";
    r.on_activate = std::move(cb);
    return r;
}

vise_menu::MenuRow make_submenu(std::string label, std::string target, std::function<void()> cb = {}) {
    vise_menu::MenuRow r{};
    r.kind = vise_menu::RowKind::Submenu;
    r.label = std::move(label);
    r.target_menu = std::move(target);
    r.description = "Submenu description";
    r.on_activate = std::move(cb);
    return r;
}

void test_open_close_and_settings() {
    vise_menu::MenuUi ui{};
    CHECK(!ui.is_open());
    CHECK(ui.current_menu_id() == "main");
    CHECK(ui.selected_index() == 0);

    ui.set_open(true);
    CHECK(ui.is_open());
    ui.set_open(true);
    CHECK(ui.is_open());

    ui.toggle_open();
    CHECK(!ui.is_open());
    ui.toggle_open();
    CHECK(ui.is_open());

    // At root with empty nav stack, nav_back() closes the menu.
    ui.nav_back();
    CHECK(!ui.is_open());

    vise_menu::MenuSettings s = ui.settings();
    s.theme = static_cast<int>(vise_menu::ThemeId::ViceDusk);
    s.pos_x = 0.05f;
    s.pos_y = 0.08f;
    s.width = 0.25f;
    s.toggle_vk = 0x2D;
    ui.set_settings(s);

    const vise_menu::MenuSettings got = ui.settings();
    CHECK(got.theme == static_cast<int>(vise_menu::ThemeId::ViceDusk));
    CHECK(approx_eq(got.pos_x, 0.05f));
    CHECK(approx_eq(got.pos_y, 0.08f));
    CHECK(approx_eq(got.width, 0.25f));
    CHECK(got.toggle_vk == 0x2D);
}

void test_navigation_wraparound_and_section_headers() {
    vise_menu::MenuUi ui{};
    ui.set_page_builder([](const std::string& id) {
        vise_menu::MenuPage page{};
        page.id = id;
        page.subtitle = "Navigation Test";
        page.rows.push_back(make_header("Leading Header"));  // 0
        page.rows.push_back(make_action("First"));           // 1
        page.rows.push_back(make_header("Middle Header A")); // 2
        page.rows.push_back(make_header("Middle Header B")); // 3
        page.rows.push_back(make_action("Second"));          // 4
        page.rows.push_back(make_action("Third"));           // 5
        page.rows.push_back(make_header("Trailing Header")); // 6
        return page;
    });

    // Initial clamp skips the leading SectionHeader.
    CHECK(ui.selected_index() == 1);

    // Down skips consecutive middle SectionHeaders.
    ui.nav_down();
    CHECK(ui.selected_index() == 4);
    ui.nav_down();
    CHECK(ui.selected_index() == 5);

    // Down wraps past trailing + leading SectionHeaders back to index 1.
    ui.nav_down();
    CHECK(ui.selected_index() == 1);

    // Up wraps backwards past leading + trailing SectionHeaders to index 5.
    ui.nav_up();
    CHECK(ui.selected_index() == 5);
    ui.nav_up();
    CHECK(ui.selected_index() == 4);

    // Up skips consecutive middle SectionHeaders backwards.
    ui.nav_up();
    CHECK(ui.selected_index() == 1);

    // Empty page safety.
    ui.set_page_builder([](const std::string& id) {
        vise_menu::MenuPage empty{};
        empty.id = id;
        return empty;
    });
    CHECK(ui.selected_index() == 0);
    ui.nav_up();
    ui.nav_down();
    ui.nav_left();
    ui.nav_right();
    ui.nav_select();
    CHECK(ui.selected_index() == 0);

    // Headers-only page safety (no selectable rows).
    ui.set_page_builder([](const std::string& id) {
        vise_menu::MenuPage hdrs{};
        hdrs.id = id;
        hdrs.rows.push_back(make_header("Only A"));
        hdrs.rows.push_back(make_header("Only B"));
        return hdrs;
    });
    CHECK(ui.selected_index() == 0);
    ui.nav_down();
    ui.nav_up();
    ui.nav_left();
    ui.nav_right();
    ui.nav_select();
    CHECK(ui.selected_index() == 0);
}

void test_submenu_push_pop_and_memory() {
    int vehicle_activate_count = 0;

    vise_menu::MenuUi ui{};
    ui.set_open(true);
    ui.set_page_builder([&](const std::string& id) {
        vise_menu::MenuPage page{};
        page.id = id;
        if (id == "main") {
            page.subtitle = "Main Menu";
            page.rows.push_back(make_action("Self Action"));
            page.rows.push_back(make_submenu("Empty Target", ""));
            page.rows.push_back(make_submenu("Vehicle Menu", "vehicle", [&] { ++vehicle_activate_count; }));
            page.rows.push_back(make_action("Misc"));
        } else if (id == "vehicle") {
            page.subtitle = "Vehicle Menu";
            page.rows.push_back(make_header("Vehicle Header")); // 0
            page.rows.push_back(make_action("Repair"));          // 1
            page.rows.push_back(make_action("Boost"));           // 2
            page.rows.push_back(make_submenu("Spawner", "spawner")); // 3
        } else if (id == "spawner") {
            page.subtitle = "Vehicle Spawner";
            page.rows.push_back(make_action("Banshee"));         // 0
            page.rows.push_back(make_action("Cheetah2"));        // 1
            page.rows.push_back(make_action("Hydra"));           // 2
        }
        return page;
    });

    CHECK(ui.current_menu_id() == "main");
    CHECK(ui.selected_index() == 0);

    // Empty target submenu should not push onto stack or change menu id.
    ui.nav_down();
    CHECK(ui.selected_index() == 1);
    ui.nav_select();
    CHECK(ui.current_menu_id() == "main");
    CHECK(ui.is_open());

    // Enter "vehicle" from index 2.
    ui.nav_down();
    CHECK(ui.selected_index() == 2);
    ui.nav_select();
    CHECK(vehicle_activate_count == 1);
    CHECK(ui.current_menu_id() == "vehicle");
    CHECK(ui.selected_index() == 1); // Skips leading header at 0.

    // Move to "Spawner" (index 3) and enter "spawner".
    ui.nav_down();
    ui.nav_down();
    CHECK(ui.selected_index() == 3);
    ui.nav_select();
    CHECK(ui.current_menu_id() == "spawner");
    CHECK(ui.selected_index() == 0);

    // Move to "Hydra" (index 2) inside "spawner".
    ui.nav_down();
    ui.nav_down();
    CHECK(ui.selected_index() == 2);

    // Pop back to "vehicle" -> restores index 3.
    ui.nav_back();
    CHECK(ui.is_open());
    CHECK(ui.current_menu_id() == "vehicle");
    CHECK(ui.selected_index() == 3);

    // Pop back to "main" -> restores index 2.
    ui.nav_back();
    CHECK(ui.is_open());
    CHECK(ui.current_menu_id() == "main");
    CHECK(ui.selected_index() == 2);

    // Re-entering "vehicle" restores last_selected_["vehicle"] == 3.
    ui.nav_select();
    CHECK(vehicle_activate_count == 2);
    CHECK(ui.current_menu_id() == "vehicle");
    CHECK(ui.selected_index() == 3);

    // Re-entering "spawner" restores last_selected_["spawner"] == 2.
    ui.nav_select();
    CHECK(ui.current_menu_id() == "spawner");
    CHECK(ui.selected_index() == 2);

    // Pop twice back to root, then one more nav_back() closes the menu.
    ui.nav_back();
    CHECK(ui.current_menu_id() == "vehicle");
    ui.nav_back();
    CHECK(ui.current_menu_id() == "main");
    CHECK(ui.is_open());
    ui.nav_back();
    CHECK(!ui.is_open());
}

void test_horizontal_controls_and_callbacks() {
    bool toggle_val = false;
    int toggle_calls = 0;

    int int_val = 10;
    int int_calls = 0;

    int int2_val = 5;
    int int2_calls = 0;
    int int2_activate_calls = 0;

    float float_val = -0.1f;
    int float_calls = 0;

    int choice_idx = 0;
    int choice_calls = 0;

    int choice2_idx = 0;
    int choice2_calls = 0;
    int choice2_activate_calls = 0;

    int empty_choice_calls = 0;
    int action_calls = 0;

    vise_menu::MenuUi ui{};
    ui.set_open(true);
    ui.set_page_builder([&](const std::string& id) {
        vise_menu::MenuPage page{};
        page.id = id;
        page.subtitle = "Controls";

        // 0: Toggle
        {
            vise_menu::MenuRow r{};
            r.kind = vise_menu::RowKind::Toggle;
            r.label = "God Mode";
            r.bool_val = toggle_val;
            r.on_toggle = [&](bool v) {
                toggle_val = v;
                ++toggle_calls;
            };
            page.rows.push_back(std::move(r));
        }
        // 1: IntSlider (standard)
        {
            vise_menu::MenuRow r{};
            r.kind = vise_menu::RowKind::IntSlider;
            r.label = "Boost";
            r.int_val = int_val;
            r.int_min = 0;
            r.int_max = 20;
            r.int_step = 5;
            r.on_int = [&](int v) {
                int_val = v;
                ++int_calls;
            };
            page.rows.push_back(std::move(r));
        }
        // 2: IntSlider (reversed bounds, step <= 0 defaults to 1, custom on_activate)
        {
            vise_menu::MenuRow r{};
            r.kind = vise_menu::RowKind::IntSlider;
            r.label = "Reversed Int";
            r.int_val = int2_val;
            r.int_min = 10;
            r.int_max = 0;
            r.int_step = 0;
            r.on_int = [&](int v) {
                int2_val = v;
                ++int2_calls;
            };
            r.on_activate = [&] { ++int2_activate_calls; };
            page.rows.push_back(std::move(r));
        }
        // 3: FloatSlider (with near-zero snap)
        {
            vise_menu::MenuRow r{};
            r.kind = vise_menu::RowKind::FloatSlider;
            r.label = "Gravity Offset";
            r.float_val = float_val;
            r.float_min = -0.2f;
            r.float_max = 0.2f;
            r.float_step = 0.1f;
            r.on_float = [&](float v) {
                float_val = v;
                ++float_calls;
            };
            page.rows.push_back(std::move(r));
        }
        // 4: Choice (wraparound, no on_activate -> nav_select steps right)
        {
            vise_menu::MenuRow r{};
            r.kind = vise_menu::RowKind::Choice;
            r.label = "Theme";
            r.choices = {"Alpha", "Beta", "Gamma"};
            r.choice_index = choice_idx;
            r.on_choice = [&](int v) {
                choice_idx = v;
                ++choice_calls;
            };
            page.rows.push_back(std::move(r));
        }
        // 5: Choice (with on_activate -> nav_select invokes on_activate without stepping)
        {
            vise_menu::MenuRow r{};
            r.kind = vise_menu::RowKind::Choice;
            r.label = "Weather";
            r.choices = {"Clear", "Rain"};
            r.choice_index = choice2_idx;
            r.on_choice = [&](int v) {
                choice2_idx = v;
                ++choice2_calls;
            };
            r.on_activate = [&] { ++choice2_activate_calls; };
            page.rows.push_back(std::move(r));
        }
        // 6: Choice (empty choices list)
        {
            vise_menu::MenuRow r{};
            r.kind = vise_menu::RowKind::Choice;
            r.label = "Empty Choice";
            r.on_choice = [&](int) { ++empty_choice_calls; };
            page.rows.push_back(std::move(r));
        }
        // 7: Action
        page.rows.push_back(make_action("Run Action", [&] { ++action_calls; }));
        return page;
    });

    // Row 0: Toggle
    CHECK(ui.selected_index() == 0);
    ui.nav_right();
    CHECK(toggle_val == true);
    CHECK(toggle_calls == 1);
    ui.nav_left();
    CHECK(toggle_val == false);
    CHECK(toggle_calls == 2);
    ui.nav_select();
    CHECK(toggle_val == true);
    CHECK(toggle_calls == 3);

    // Row 1: IntSlider
    ui.nav_down();
    CHECK(ui.selected_index() == 1);
    ui.nav_right();
    CHECK(int_val == 15);
    ui.nav_right();
    CHECK(int_val == 20);
    ui.nav_right(); // Clamped at max.
    CHECK(int_val == 20);
    ui.nav_left();
    CHECK(int_val == 15);
    ui.nav_left();
    ui.nav_left();
    ui.nav_left();
    CHECK(int_val == 0);
    ui.nav_left(); // Clamped at min.
    CHECK(int_val == 0);
    const int calls_before_select = int_calls;
    ui.nav_select(); // Without on_activate, re-applies current value via on_int.
    CHECK(int_calls == calls_before_select + 1);
    CHECK(int_val == 0);

    // Row 2: IntSlider (reversed bounds, step <= 0 -> 1, custom on_activate)
    ui.nav_down();
    CHECK(ui.selected_index() == 2);
    ui.nav_right();
    CHECK(int2_val == 6);
    CHECK(int2_calls == 1);
    ui.nav_select();
    CHECK(int2_activate_calls == 1);
    CHECK(int2_calls == 1); // on_activate took precedence over on_int.

    // Row 3: FloatSlider
    ui.nav_down();
    CHECK(ui.selected_index() == 3);
    ui.nav_right(); // -0.1f + 0.1f -> snapped to exact 0.0f
    CHECK(float_val == 0.0f);
    ui.nav_right();
    CHECK(approx_eq(float_val, 0.1f));
    ui.nav_right();
    CHECK(approx_eq(float_val, 0.2f));
    ui.nav_right(); // Clamped at 0.2f.
    CHECK(approx_eq(float_val, 0.2f));
    for (int i = 0; i < 6; ++i) {
        ui.nav_left();
    }
    CHECK(approx_eq(float_val, -0.2f)); // Clamped at -0.2f.
    const int float_calls_before = float_calls;
    ui.nav_select();
    CHECK(float_calls == float_calls_before + 1);

    // Row 4: Choice wraparound + nav_select stepping
    ui.nav_down();
    CHECK(ui.selected_index() == 4);
    ui.nav_left(); // Wrap 0 -> 2.
    CHECK(choice_idx == 2);
    ui.nav_right(); // Wrap 2 -> 0.
    CHECK(choice_idx == 0);
    ui.nav_right(); // 0 -> 1.
    CHECK(choice_idx == 1);
    ui.nav_select(); // No on_activate -> advances 1 -> 2.
    CHECK(choice_idx == 2);
    CHECK(choice_calls == 4);

    // Row 5: Choice with on_activate
    ui.nav_down();
    CHECK(ui.selected_index() == 5);
    ui.nav_select();
    CHECK(choice2_activate_calls == 1);
    CHECK(choice2_calls == 0);
    CHECK(choice2_idx == 0);
    ui.nav_right();
    CHECK(choice2_idx == 1);
    CHECK(choice2_calls == 1);

    // Row 6: Choice with empty options
    ui.nav_down();
    CHECK(ui.selected_index() == 6);
    ui.nav_left();
    ui.nav_right();
    ui.nav_select();
    CHECK(empty_choice_calls == 0);

    // Row 7: Action ignores left/right, fires on select
    ui.nav_down();
    CHECK(ui.selected_index() == 7);
    ui.nav_left();
    ui.nav_right();
    CHECK(action_calls == 0);
    ui.nav_select();
    CHECK(action_calls == 1);
}

void test_reset_to_root() {
    vise_menu::MenuUi ui{};
    ui.set_open(true);
    ui.set_page_builder([](const std::string& id) {
        vise_menu::MenuPage page{};
        page.id = id;
        if (id == "main") {
            page.rows.push_back(make_header("Root Header"));
            page.rows.push_back(make_submenu("Sub One", "sub1"));
            page.rows.push_back(make_action("Root Tail"));
        } else if (id == "sub1") {
            page.rows.push_back(make_action("S1 Item"));
            page.rows.push_back(make_submenu("Sub Two", "sub2"));
        } else {
            page.rows.push_back(make_action("S2 A"));
            page.rows.push_back(make_action("S2 B"));
        }
        return page;
    });

    CHECK(ui.current_menu_id() == "main");
    CHECK(ui.selected_index() == 1);
    ui.nav_select();
    CHECK(ui.current_menu_id() == "sub1");
    ui.nav_down();
    ui.nav_select();
    CHECK(ui.current_menu_id() == "sub2");
    ui.nav_down();
    CHECK(ui.selected_index() == 1);

    ui.reset_to_root();
    CHECK(ui.current_menu_id() == "main");
    CHECK(ui.selected_index() == 1); // Skips Root Header at 0.
    CHECK(ui.is_open());

    // Stack was cleared, so nav_back() closes the menu immediately.
    ui.nav_back();
    CHECK(!ui.is_open());
}

void test_toast_expiry_and_headless_render() {
    IMGUI_CHECKVERSION();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1280.0f, 720.0f);
    io.DeltaTime = 1.0f / 60.0f;

    ImFont* font = io.Fonts->AddFontDefault();
    unsigned char* tex_pixels = nullptr;
    int tex_w = 0;
    int tex_h = 0;
    io.Fonts->GetTexDataAsRGBA32(&tex_pixels, &tex_w, &tex_h);

    auto render_and_count_vtx = [&](vise_menu::MenuUi& ui, const vise_menu::HudState& hud, float dt) -> int {
        io.DisplaySize = ImVec2(1280.0f, 720.0f);
        io.DeltaTime = dt > 0.0f ? dt : (1.0f / 60.0f);
        ImGui::NewFrame();
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        const int before = dl->VtxBuffer.Size;
        ui.render(dl, 1280.0f, 720.0f, font, font, font, hud, dt);
        const int after = dl->VtxBuffer.Size;
        ImGui::EndFrame();
        return after - before;
    };

    vise_menu::MenuUi ui{};
    vise_menu::HudState hud{};

    // Guard rails: null draw list or tiny screen dimensions must be safe no-ops.
    ui.render(nullptr, 1280.0f, 720.0f, font, font, font, hud, 0.016f);
    ImGui::NewFrame();
    ui.render(ImGui::GetBackgroundDrawList(), 8.0f, 8.0f, font, font, font, hud, 0.016f);
    ImGui::EndFrame();

    // Menu closed, speedometer off, no toast -> 0 vertices.
    CHECK(render_and_count_vtx(ui, hud, 0.05f) == 0);

    // Push a 0.35s toast and advance in 0.10s frames:
    // Remaining after each frame: 0.25 -> 0.15 -> 0.05 -> 0.00 (expired).
    ui.push_toast("Toast Expiry Test", 0.35);
    CHECK(render_and_count_vtx(ui, hud, 0.10f) > 0);
    CHECK(render_and_count_vtx(ui, hud, 0.10f) > 0);
    CHECK(render_and_count_vtx(ui, hud, 0.10f) > 0);
    CHECK(render_and_count_vtx(ui, hud, 0.10f) == 0);
    CHECK(render_and_count_vtx(ui, hud, 0.10f) == 0);

    // dt_sec is clamped to 0.1s per render call and minimum duration is 0.25s:
    // A single huge dt (5.0s) must subtract at most 0.1s -> remaining 0.15s > 0.
    ui.push_toast("Clamped Delta", 0.05); // Clamped up to 0.25s.
    CHECK(render_and_count_vtx(ui, hud, 5.0f) > 0);  // 0.15s left
    CHECK(render_and_count_vtx(ui, hud, 5.0f) > 0);  // 0.05s left
    CHECK(render_and_count_vtx(ui, hud, 5.0f) == 0); // 0.00s -> expired

    // Pushing an empty toast clears an active toast immediately.
    ui.push_toast("Clear Me", 3.0);
    CHECK(render_and_count_vtx(ui, hud, 0.05f) > 0);
    ui.push_toast("");
    CHECK(render_and_count_vtx(ui, hud, 0.05f) == 0);

    // Full open menu + scrolling (> 12 rows) + speedometer across all 5 themes.
    ui.set_page_builder([](const std::string& id) {
        vise_menu::MenuPage page{};
        page.id = id;
        page.subtitle = "Theme Stress";
        page.rows.push_back(make_header("Section 1"));
        page.rows.push_back(make_submenu("Submenu", "sub"));
        {
            vise_menu::MenuRow r{};
            r.kind = vise_menu::RowKind::Toggle;
            r.label = "Toggle On";
            r.bool_val = true;
            r.description = "Enabled toggle row";
            page.rows.push_back(std::move(r));
        }
        {
            vise_menu::MenuRow r{};
            r.kind = vise_menu::RowKind::IntSlider;
            r.label = "Int Slider";
            r.int_val = 42;
            r.int_min = 0;
            r.int_max = 100;
            page.rows.push_back(std::move(r));
        }
        {
            vise_menu::MenuRow r{};
            r.kind = vise_menu::RowKind::FloatSlider;
            r.label = "Float Slider";
            r.float_val = 1.5f;
            r.float_fmt = "%.1fx";
            page.rows.push_back(std::move(r));
        }
        {
            vise_menu::MenuRow r{};
            r.kind = vise_menu::RowKind::Choice;
            r.label = "Choice";
            r.choices = {"A", "B", "C"};
            r.choice_index = 1;
            page.rows.push_back(std::move(r));
        }
        page.rows.push_back(make_header("Section 2"));
        for (int i = 0; i < 10; ++i) {
            vise_menu::MenuRow r = make_action("Extra Row " + std::to_string(i));
            r.right_text = "F" + std::to_string(i + 1);
            page.rows.push_back(std::move(r));
        }
        return page;
    });

    ui.set_open(true);
    hud.show_speedometer = true;
    hud.in_vehicle = true;
    hud.speed_kmh = 215.0f;
    ui.push_toast("Theme Render Check", 2.0);

    for (int t = 0; t < static_cast<int>(vise_menu::ThemeId::Count); ++t) {
        vise_menu::MenuSettings s = ui.settings();
        s.theme = t;
        ui.set_settings(s);
        ui.nav_down();
        CHECK(render_and_count_vtx(ui, hud, 1.0f / 60.0f) > 100);
    }

    // Exercise scroll window moving past kMaxVisibleRows (12) and back up onto Section 2.
    for (int i = 0; i < 14; ++i) {
        ui.nav_down();
    }
    CHECK(render_and_count_vtx(ui, hud, 1.0f / 60.0f) > 100);
    for (int i = 0; i < 10; ++i) {
        ui.nav_up();
    }
    CHECK(render_and_count_vtx(ui, hud, 1.0f / 60.0f) > 100);

    ImGui::DestroyContext(ctx);
}

} // namespace

int main() {
    test_open_close_and_settings();
    test_navigation_wraparound_and_section_headers();
    test_submenu_push_pop_and_memory();
    test_horizontal_controls_and_callbacks();
    test_reset_to_root();
    test_toast_expiry_and_headless_render();

    if (g_failures != 0) {
        std::fprintf(stderr, "vise_menu_ui_tests FAILED (%d assertion failure(s))\n", g_failures);
        return 1;
    }

    std::puts("vise_menu_ui_tests PASS");
    return 0;
}

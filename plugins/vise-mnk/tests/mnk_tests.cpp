#include "mnk_config.hpp"
#include "mnk_mapper.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

int g_failures = 0;

void check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::fprintf(stderr, "FAIL (line %d): %s\n", line, expr);
        ++g_failures;
    }
}

#define EXPECT(cond) check((cond), #cond, __LINE__)

void test_x_key_fixes_qte_and_never_fires_trigger() {
    vise_mnk::MnkMapper mapper{};
    vise_mnk::MnkConfig cfg{};
    vise_mnk::MnkInputSnapshot in{};
    in.key_x = true;

    const auto pad = mapper.update(in, cfg);
    EXPECT(pad.wButtons == vise_mnk::kBtnX);
    EXPECT(pad.bRightTrigger == 0u);
    EXPECT(pad.bLeftTrigger == 0u);
    EXPECT(pad.sThumbLX == 0 && pad.sThumbLY == 0);
    EXPECT(pad.sThumbRX == 0 && pad.sThumbRY == 0);
}

void test_lmb_and_rmb_triggers() {
    vise_mnk::MnkMapper mapper{};
    vise_mnk::MnkConfig cfg{};

    {
        vise_mnk::MnkInputSnapshot in{};
        in.mouse_lmb = true;
        const auto pad = mapper.update(in, cfg);
        EXPECT(pad.bRightTrigger == 255u);
        EXPECT(pad.bLeftTrigger == 0u);
        EXPECT((pad.wButtons & vise_mnk::kBtnX) == 0u);
        EXPECT(pad.wButtons == 0u);
    }

    {
        vise_mnk::MnkInputSnapshot in{};
        in.mouse_rmb = true;
        const auto pad = mapper.update(in, cfg);
        EXPECT(pad.bLeftTrigger == 255u);
        EXPECT(pad.bRightTrigger == 0u);
        EXPECT(pad.wButtons == 0u);
    }

    // Outside client rect while unlocked -> mouse buttons blocked
    {
        vise_mnk::MnkInputSnapshot in{};
        in.mouse_look_active = false;
        in.mouse_buttons_allowed = false;
        in.mouse_lmb = true;
        in.mouse_rmb = true;
        const auto pad = mapper.update(in, cfg);
        EXPECT(pad.bRightTrigger == 0u);
        EXPECT(pad.bLeftTrigger == 0u);
    }
}

void test_wasd_cardinal_diagonal_and_walk() {
    vise_mnk::MnkMapper mapper{};
    vise_mnk::MnkConfig cfg{};

    // Pure forward (W)
    {
        vise_mnk::MnkInputSnapshot in{};
        in.key_w = true;
        const auto pad = mapper.update(in, cfg);
        EXPECT(pad.sThumbLX == 0);
        EXPECT(pad.sThumbLY == 32767);
    }

    // Diagonal (W + D) normalized cleanly
    {
        vise_mnk::MnkInputSnapshot in{};
        in.key_w = true;
        in.key_d = true;
        const auto pad = mapper.update(in, cfg);
        EXPECT(pad.sThumbLX > 23100 && pad.sThumbLX < 23240);
        EXPECT(pad.sThumbLY > 23100 && pad.sThumbLY < 23240);
        const double mag = std::hypot(static_cast<double>(pad.sThumbLX), static_cast<double>(pad.sThumbLY));
        EXPECT(std::fabs(mag - 32767.0) < 5.0);
    }

    // Opposing keys cancel cleanly (W + S, A + D)
    {
        vise_mnk::MnkInputSnapshot in{};
        in.key_w = true;
        in.key_s = true;
        in.key_a = true;
        in.key_d = true;
        const auto pad = mapper.update(in, cfg);
        EXPECT(pad.sThumbLX == 0);
        EXPECT(pad.sThumbLY == 0);
    }

    // Left Alt slow-walk modifier (~45%)
    {
        vise_mnk::MnkInputSnapshot in{};
        in.key_w = true;
        in.key_left_alt = true;
        const auto pad = mapper.update(in, cfg);
        EXPECT(pad.sThumbLX == 0);
        EXPECT(pad.sThumbLY > 14500 && pad.sThumbLY < 15000);
    }
}

void test_all_face_bumper_stick_dpad_menu_bindings() {
    vise_mnk::MnkMapper mapper{};
    vise_mnk::MnkConfig cfg{};

    auto expect_btn = [&](auto setter, std::uint16_t expected_btn) {
        vise_mnk::MnkInputSnapshot in{};
        setter(in);
        const auto pad = mapper.update(in, cfg);
        EXPECT(pad.wButtons == expected_btn);
        EXPECT(pad.bLeftTrigger == 0u);
        EXPECT(pad.bRightTrigger == 0u);
    };

    expect_btn([](auto& s) { s.key_space = true; }, vise_mnk::kBtnX);
    expect_btn([](auto& s) { s.key_shift = true; }, vise_mnk::kBtnA);
    expect_btn([](auto& s) { s.key_enter = true; }, vise_mnk::kBtnA);
    expect_btn([](auto& s) { s.key_r = true; }, vise_mnk::kBtnB);
    expect_btn([](auto& s) { s.key_backspace = true; }, vise_mnk::kBtnB);
    expect_btn([](auto& s) { s.key_f = true; }, vise_mnk::kBtnY);
    expect_btn([](auto& s) { s.key_tab = true; }, vise_mnk::kBtnLeftShoulder);
    expect_btn([](auto& s) { s.key_q = true; }, vise_mnk::kBtnRightShoulder);
    expect_btn([](auto& s) { s.key_left_ctrl = true; }, vise_mnk::kBtnLeftThumb);
    expect_btn([](auto& s) { s.key_c = true; }, vise_mnk::kBtnRightThumb);
    expect_btn([](auto& s) { s.mouse_mmb = true; }, vise_mnk::kBtnRightThumb);
    expect_btn([](auto& s) { s.key_v = true; }, vise_mnk::kBtnBack);
    expect_btn([](auto& s) { s.key_esc = true; }, vise_mnk::kBtnStart);
    expect_btn([](auto& s) { s.key_p = true; }, vise_mnk::kBtnStart);
    expect_btn([](auto& s) { s.key_e = true; }, vise_mnk::kBtnDpadRight);
    expect_btn([](auto& s) { s.key_z = true; }, vise_mnk::kBtnDpadDown);
    expect_btn([](auto& s) { s.key_up = true; }, vise_mnk::kBtnDpadUp);
    expect_btn([](auto& s) { s.key_down = true; }, vise_mnk::kBtnDpadDown);
    expect_btn([](auto& s) { s.key_left = true; }, vise_mnk::kBtnDpadLeft);
    expect_btn([](auto& s) { s.key_right = true; }, vise_mnk::kBtnDpadRight);
}

void test_mouse_look_sensitivity_invert_aim_and_clamping() {
    vise_mnk::MnkConfig cfg{};
    cfg.sensitivity = 1.0f;
    cfg.aim_sensitivity = 0.5f;
    cfg.deadzone_comp = 0.0f;
    cfg.invert_y = false;

    // Normal mouse right (+dx) and up (-dy) -> +RX, +RY
    {
        vise_mnk::MnkMapper mapper{};
        vise_mnk::MnkInputSnapshot in{};
        in.mouse_look_active = true;
        in.mouse_dx = 10.0f;
        in.mouse_dy = -10.0f;
        const auto pad = mapper.update(in, cfg);
        EXPECT(pad.sThumbRX > 17000 && pad.sThumbRX < 19000);
        EXPECT(pad.sThumbRY > 17000 && pad.sThumbRY < 19000);

        // Next tick with zero delta decays smoothly (non-zero, strictly smaller)
        in.mouse_dx = 0.0f;
        in.mouse_dy = 0.0f;
        const auto decayed = mapper.update(in, cfg);
        EXPECT(decayed.sThumbRX > 0 && decayed.sThumbRX < pad.sThumbRX);
        EXPECT(decayed.sThumbRY > 0 && decayed.sThumbRY < pad.sThumbRY);
    }

    // Invert Y flips vertical axis
    {
        vise_mnk::MnkMapper mapper{};
        vise_mnk::MnkConfig inv_cfg = cfg;
        inv_cfg.invert_y = true;
        vise_mnk::MnkInputSnapshot in{};
        in.mouse_look_active = true;
        in.mouse_dy = -10.0f;
        const auto pad = mapper.update(in, inv_cfg);
        EXPECT(pad.sThumbRY < -17000);
    }

    // Aiming (RMB) scales sensitivity down by aim_sensitivity
    {
        vise_mnk::MnkMapper m1{};
        vise_mnk::MnkMapper m2{};
        vise_mnk::MnkInputSnapshot hip{};
        hip.mouse_look_active = true;
        hip.mouse_dx = 10.0f;
        vise_mnk::MnkInputSnapshot ads = hip;
        ads.mouse_rmb = true;
        const auto p_hip = m1.update(hip, cfg);
        const auto p_ads = m2.update(ads, cfg);
        EXPECT(p_ads.bLeftTrigger == 255u);
        EXPECT(p_ads.sThumbRX > 0 && p_ads.sThumbRX < p_hip.sThumbRX);
    }

    // Extreme cardinal mouse deltas clamp cleanly to [-32767, 32767]
    {
        vise_mnk::MnkMapper mapper{};
        vise_mnk::MnkInputSnapshot in{};
        in.mouse_look_active = true;
        in.mouse_dx = 100000.0f;
        const auto px = mapper.update(in, cfg);
        EXPECT(px.sThumbRX == 32767);
        EXPECT(px.sThumbRY == 0);

        mapper.reset();
        in.mouse_dx = 0.0f;
        in.mouse_dy = 100000.0f;
        const auto py = mapper.update(in, cfg);
        EXPECT(py.sThumbRX == 0);
        EXPECT(py.sThumbRY == -32767);

        // Extreme diagonal mouse delta clamps cleanly to unit circle (radius ~32767)
        mapper.reset();
        in.mouse_dx = 100000.0f;
        in.mouse_dy = 100000.0f;
        const auto pd = mapper.update(in, cfg);
        const double mag = std::hypot(static_cast<double>(pd.sThumbRX), static_cast<double>(pd.sThumbRY));
        EXPECT(pd.sThumbRX > 23100 && pd.sThumbRX < 23240);
        EXPECT(pd.sThumbRY < -23100 && pd.sThumbRY > -23240);
        EXPECT(std::fabs(mag - 32767.0) < 5.0);
    }

    // Keyboard I/J/K/L fallback works when mouse look is inactive
    {
        vise_mnk::MnkMapper mapper{};
        vise_mnk::MnkInputSnapshot in{};
        in.mouse_look_active = false;
        in.key_i = true;
        in.key_l = true;
        const auto pad = mapper.update(in, cfg);
        EXPECT(pad.sThumbRX > 23100 && pad.sThumbRX < 23240);
        EXPECT(pad.sThumbRY > 23100 && pad.sThumbRY < 23240);
    }
}

void test_menu_open_unfocused_and_disabled_suppression() {
    vise_mnk::MnkMapper mapper{};
    vise_mnk::MnkConfig cfg{};

    // Prime mouse smoother first
    {
        vise_mnk::MnkInputSnapshot in{};
        in.mouse_look_active = true;
        in.mouse_dx = 12.0f;
        const auto pad = mapper.update(in, cfg);
        EXPECT(pad.sThumbRX > 0);
    }

    // Menu open must zero everything AND reset smoother
    {
        vise_mnk::MnkInputSnapshot in{};
        in.menu_open = true;
        in.mouse_look_active = true;
        in.key_w = true;
        in.key_x = true;
        in.key_enter = true;
        in.key_up = true;
        in.mouse_lmb = true;
        in.mouse_rmb = true;
        in.mouse_dx = 15.0f;
        const auto pad = mapper.update(in, cfg);
        EXPECT(pad == vise_mnk::VirtualGamepad{});
    }

    // Closing menu with zero delta should stay at 0 (smoother was reset!)
    {
        vise_mnk::MnkInputSnapshot in{};
        in.mouse_look_active = true;
        const auto pad = mapper.update(in, cfg);
        EXPECT(pad == vise_mnk::VirtualGamepad{});
    }

    // Unfocused zeroes everything
    {
        vise_mnk::MnkInputSnapshot in{};
        in.focused = false;
        in.key_w = true;
        in.key_x = true;
        in.mouse_lmb = true;
        const auto pad = mapper.update(in, cfg);
        EXPECT(pad == vise_mnk::VirtualGamepad{});
    }

    // Disabled config zeroes everything
    {
        vise_mnk::MnkConfig off_cfg{};
        off_cfg.enabled = false;
        vise_mnk::MnkInputSnapshot in{};
        in.key_w = true;
        in.key_x = true;
        in.mouse_lmb = true;
        const auto pad = mapper.update(in, off_cfg);
        EXPECT(pad == vise_mnk::VirtualGamepad{});
    }
}

void test_mouse_wheel_pulses() {
    vise_mnk::MnkMapper mapper{};
    vise_mnk::MnkConfig cfg{};

    // Hipfire wheel up -> D-Pad Left pulse
    {
        vise_mnk::MnkInputSnapshot in{};
        in.mouse_wheel = 1;
        const auto p1 = mapper.update(in, cfg);
        EXPECT((p1.wButtons & vise_mnk::kBtnDpadLeft) != 0u);
        in.mouse_wheel = 0;
        const auto p2 = mapper.update(in, cfg);
        EXPECT((p2.wButtons & vise_mnk::kBtnDpadLeft) != 0u);
        const auto p3 = mapper.update(in, cfg);
        EXPECT(p3.wButtons == 0u);
    }

    // Aiming (RMB) wheel up -> D-Pad Up (zoom in)
    {
        vise_mnk::MnkInputSnapshot in{};
        in.mouse_rmb = true;
        in.mouse_wheel = 1;
        const auto p1 = mapper.update(in, cfg);
        EXPECT(p1.bLeftTrigger == 255u);
        EXPECT((p1.wButtons & vise_mnk::kBtnDpadUp) != 0u);
    }
}

void test_ini_config_parsing_and_serialization() {
    // Defaults
    const vise_mnk::MnkConfig def{};
    EXPECT(def.enabled == true);
    EXPECT(def.mouse_look_on_start == false);
    EXPECT(std::fabs(def.sensitivity - 1.0f) < 0.001f);
    EXPECT(std::fabs(def.aim_sensitivity - 0.65f) < 0.001f);
    EXPECT(def.invert_y == false);

    // Parse custom INI with comments, whitespace, and clamping
    const char* sample =
        "# comment\n"
        "[vise-mnk]\n"
        "enabled = 1\n"
        "mouse_look_on_start = true ; inline comment\n"
        "sensitivity = 1.75\n"
        "aim_sensitivity = 0.50\n"
        "invert_y = yes\n"
        "deadzone_comp = 0.15\n"
        "walk_scale = 0.40\n"
        "mouse_wheel_enabled = off\n";

    const auto parsed = vise_mnk::parse_config_text(sample);
    EXPECT(parsed.enabled == true);
    EXPECT(parsed.mouse_look_on_start == true);
    EXPECT(std::fabs(parsed.sensitivity - 1.75f) < 0.001f);
    EXPECT(std::fabs(parsed.aim_sensitivity - 0.50f) < 0.001f);
    EXPECT(parsed.invert_y == true);
    EXPECT(std::fabs(parsed.deadzone_comp - 0.15f) < 0.001f);
    EXPECT(std::fabs(parsed.walk_scale - 0.40f) < 0.001f);
    EXPECT(parsed.mouse_wheel_enabled == false);

    // Round-trip serialize -> parse
    const std::string text = vise_mnk::serialize_config_text(parsed);
    const auto reparsed = vise_mnk::parse_config_text(text);
    EXPECT(reparsed.enabled == parsed.enabled);
    EXPECT(reparsed.mouse_look_on_start == parsed.mouse_look_on_start);
    EXPECT(std::fabs(reparsed.sensitivity - parsed.sensitivity) < 0.01f);
    EXPECT(std::fabs(reparsed.aim_sensitivity - parsed.aim_sensitivity) < 0.01f);
    EXPECT(reparsed.invert_y == parsed.invert_y);
    EXPECT(std::fabs(reparsed.deadzone_comp - parsed.deadzone_comp) < 0.01f);
    EXPECT(std::fabs(reparsed.walk_scale - parsed.walk_scale) < 0.01f);
    EXPECT(reparsed.mouse_wheel_enabled == parsed.mouse_wheel_enabled);

    // Out-of-range values clamp safely, invalid values fall back to defaults
    const auto clamped = vise_mnk::parse_config_text(
        "sensitivity = 999.0\n"
        "aim_sensitivity = -5.0\n"
        "walk_scale = bogus\n");
    EXPECT(std::fabs(clamped.sensitivity - 5.0f) < 0.001f);
    EXPECT(std::fabs(clamped.aim_sensitivity - 0.1f) < 0.001f);
    EXPECT(std::fabs(clamped.walk_scale - 0.45f) < 0.001f);
}

} // namespace

int main() {
    test_x_key_fixes_qte_and_never_fires_trigger();
    test_lmb_and_rmb_triggers();
    test_wasd_cardinal_diagonal_and_walk();
    test_all_face_bumper_stick_dpad_menu_bindings();
    test_mouse_look_sensitivity_invert_aim_and_clamping();
    test_menu_open_unfocused_and_disabled_suppression();
    test_mouse_wheel_pulses();
    test_ini_config_parsing_and_serialization();

    if (g_failures > 0) {
        std::fprintf(stderr, "vise_mnk_tests FAILED (%d failure(s))\n", g_failures);
        return 1;
    }
    std::puts("vise_mnk_tests PASS");
    return 0;
}

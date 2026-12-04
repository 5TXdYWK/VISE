#include "menu_ui.hpp"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>

namespace vise_menu {

namespace {

constexpr int kMaxVisibleRows = 12;

std::mutex g_toast_mutex;

struct ThemePalette {
    ImU32 header_tl;
    ImU32 header_tr;
    ImU32 header_bl;
    ImU32 header_br;
    ImU32 accent;
    ImU32 accent_dim;
    ImU32 footer_bg;
    ImU32 toggle_on;
    ImU32 toggle_on_sel;
};

ThemePalette palette_for(int theme_id) noexcept {
    switch (static_cast<ThemeId>(theme_id)) {
        case ThemeId::ViceDusk:
            return {
                IM_COL32(27, 53, 136, 250),   // #1B3588
                IM_COL32(68, 42, 140, 250),
                IM_COL32(114, 38, 126, 250),
                IM_COL32(140, 44, 126, 250),  // #8C2C7E
                IM_COL32(46, 232, 255, 255),  // Cyan accent
                IM_COL32(46, 232, 255, 110),
                IM_COL32(22, 13, 36, 242),
                IM_COL32(46, 232, 255, 255),
                IM_COL32(0, 124, 148, 255),
            };
        case ThemeId::Crimson:
            return {
                IM_COL32(186, 28, 42, 250),
                IM_COL32(148, 20, 32, 250),
                IM_COL32(102, 11, 20, 250),
                IM_COL32(72, 7, 13, 250),
                IM_COL32(255, 86, 102, 255),
                IM_COL32(255, 86, 102, 110),
                IM_COL32(34, 10, 14, 242),
                IM_COL32(52, 232, 142, 255),
                IM_COL32(13, 138, 78, 255),
            };
        case ThemeId::Emerald:
            return {
                IM_COL32(26, 145, 88, 250),
                IM_COL32(20, 118, 70, 250),
                IM_COL32(11, 80, 47, 250),
                IM_COL32(7, 56, 32, 250),
                IM_COL32(60, 232, 146, 255),
                IM_COL32(60, 232, 146, 110),
                IM_COL32(9, 30, 20, 242),
                IM_COL32(68, 242, 155, 255),
                IM_COL32(12, 125, 68, 255),
            };
        case ThemeId::Midnight:
            return {
                IM_COL32(36, 40, 50, 252),
                IM_COL32(26, 30, 38, 252),
                IM_COL32(16, 19, 25, 252),
                IM_COL32(10, 12, 16, 252),
                IM_COL32(240, 194, 84, 255),
                IM_COL32(240, 194, 84, 110),
                IM_COL32(13, 15, 20, 246),
                IM_COL32(240, 194, 84, 255),
                IM_COL32(158, 115, 18, 255),
            };
        case ThemeId::ClassicBlue:
        default:
            return {
                IM_COL32(26, 84, 184, 250),   // #1A54B8
                IM_COL32(22, 72, 164, 250),
                IM_COL32(13, 53, 128, 250),   // #0D3580
                IM_COL32(9, 38, 98, 250),
                IM_COL32(78, 158, 255, 255),
                IM_COL32(78, 158, 255, 115),
                IM_COL32(9, 20, 38, 242),
                IM_COL32(46, 230, 138, 255),
                IM_COL32(13, 138, 78, 255),
            };
    }
}

float snap_px(float v) noexcept {
    return std::floor(v + 0.5f);
}

ImU32 scale_alpha(ImU32 col, float factor) noexcept {
    const float clamped = std::clamp(factor, 0.0f, 1.0f);
    const unsigned int a = static_cast<unsigned int>((col >> IM_COL32_A_SHIFT) & 0xFFu);
    const unsigned int na = static_cast<unsigned int>(std::round(static_cast<float>(a) * clamped));
    return (col & ~(0xFFu << IM_COL32_A_SHIFT)) | ((na & 0xFFu) << IM_COL32_A_SHIFT);
}

std::string to_upper_ascii(const std::string& input) {
    std::string out = input;
    for (char& c : out) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string format_float_value(const MenuRow& row) {
    if (!row.right_text.empty()) {
        return row.right_text;
    }
    const char* fmt = row.float_fmt.empty() ? "%.1f" : row.float_fmt.c_str();
    char buf[64]{};
    const int written = std::snprintf(buf, sizeof(buf), fmt, static_cast<double>(row.float_val));
    if (written <= 0) {
        std::snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(row.float_val));
    }
    return std::string(buf);
}

void draw_drop_shadow(ImDrawList* dl, ImVec2 min_p, ImVec2 max_p, float rounding = 0.0f) {
    dl->AddRectFilled(
        ImVec2(min_p.x - 1.0f, min_p.y + 1.0f),
        ImVec2(max_p.x + 2.0f, max_p.y + 3.0f),
        IM_COL32(0, 0, 0, 72),
        rounding);
    dl->AddRectFilled(
        ImVec2(min_p.x - 3.0f, min_p.y + 3.0f),
        ImVec2(max_p.x + 5.0f, max_p.y + 6.0f),
        IM_COL32(0, 0, 0, 36),
        rounding);
}

void draw_double_chevron_right(ImDrawList* dl, float right_x, float center_y, float size, ImU32 col) {
    const float h = size * 0.45f;
    const float w = size * 0.40f;
    const float gap = size * 0.42f;
    const float thickness = 1.65f;

    const float x2_tip = right_x;
    const ImVec2 p2[3] = {
        ImVec2(x2_tip - w, center_y - h),
        ImVec2(x2_tip, center_y),
        ImVec2(x2_tip - w, center_y + h),
    };
    dl->AddPolyline(p2, 3, col, ImDrawFlags_None, thickness);

    const float x1_tip = right_x - gap;
    const ImVec2 p1[3] = {
        ImVec2(x1_tip - w, center_y - h),
        ImVec2(x1_tip, center_y),
        ImVec2(x1_tip - w, center_y + h),
    };
    dl->AddPolyline(p1, 3, col, ImDrawFlags_None, thickness);
}

void draw_up_down_chevrons(ImDrawList* dl, float center_x, float center_y,
                           ImU32 up_col, ImU32 down_col) {
    const float w = 4.6f;
    const float h = 3.4f;
    const float gap = 1.8f;
    const float thickness = 1.6f;

    const ImVec2 up[3] = {
        ImVec2(center_x - w, center_y - gap),
        ImVec2(center_x, center_y - gap - h),
        ImVec2(center_x + w, center_y - gap),
    };
    dl->AddPolyline(up, 3, up_col, ImDrawFlags_None, thickness);

    const ImVec2 dn[3] = {
        ImVec2(center_x - w, center_y + gap),
        ImVec2(center_x, center_y + gap + h),
        ImVec2(center_x + w, center_y + gap),
    };
    dl->AddPolyline(dn, 3, down_col, ImDrawFlags_None, thickness);
}

void draw_slider_value(ImDrawList* dl, ImFont* font, float font_size,
                       float right_x, float row_center_y,
                       const std::string& val_text, bool selected, const ThemePalette& pal) {
    const float arrow_w = 4.2f;
    const float arrow_h = 3.8f;
    const float arrow_pad = 7.0f;
    const float thickness = 1.5f;

    const ImVec2 text_sz = font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, val_text.c_str());
    const float right_arrow_tip = right_x;
    const float text_x = snap_px(right_arrow_tip - arrow_w - arrow_pad - text_sz.x);
    const float text_y = snap_px(row_center_y - text_sz.y * 0.5f);
    const float left_arrow_tip = text_x - arrow_pad - arrow_w;

    const ImU32 arrow_col = selected ? IM_COL32(20, 28, 40, 220) : pal.accent;
    const ImU32 text_col = selected ? IM_COL32(11, 14, 20, 255) : IM_COL32(236, 241, 248, 245);

    const ImVec2 left_pts[3] = {
        ImVec2(left_arrow_tip + arrow_w, row_center_y - arrow_h),
        ImVec2(left_arrow_tip, row_center_y),
        ImVec2(left_arrow_tip + arrow_w, row_center_y + arrow_h),
    };
    dl->AddPolyline(left_pts, 3, arrow_col, ImDrawFlags_None, thickness);

    dl->AddText(font, font_size, ImVec2(text_x, text_y), text_col, val_text.c_str());

    const ImVec2 right_pts[3] = {
        ImVec2(right_arrow_tip - arrow_w, row_center_y - arrow_h),
        ImVec2(right_arrow_tip, row_center_y),
        ImVec2(right_arrow_tip - arrow_w, row_center_y + arrow_h),
    };
    dl->AddPolyline(right_pts, 3, arrow_col, ImDrawFlags_None, thickness);
}

void draw_toggle_pill(ImDrawList* dl, ImFont* bold_font, float font_size,
                      float right_x, float row_center_y,
                      bool enabled, bool selected, const ThemePalette& pal) {
    const float pill_w = 38.0f;
    const float pill_h = 17.0f;
    const float x1 = snap_px(right_x);
    const float x0 = x1 - pill_w;
    const float y0 = snap_px(row_center_y - pill_h * 0.5f);
    const float y1 = y0 + pill_h;
    const float rounding = 3.0f;

    ImU32 fill_col = 0;
    ImU32 border_col = 0;
    ImU32 txt_col = 0;
    const char* label = enabled ? "ON" : "OFF";

    if (enabled) {
        if (selected) {
            fill_col = pal.toggle_on_sel;
            border_col = pal.toggle_on_sel;
            txt_col = IM_COL32(255, 255, 255, 255);
        } else {
            fill_col = scale_alpha(pal.toggle_on, 0.16f);
            border_col = scale_alpha(pal.toggle_on, 0.85f);
            txt_col = pal.toggle_on;
        }
    } else {
        if (selected) {
            fill_col = IM_COL32(15, 23, 42, 24);
            border_col = IM_COL32(15, 23, 42, 96);
            txt_col = IM_COL32(62, 74, 92, 255);
        } else {
            fill_col = IM_COL32(255, 255, 255, 14);
            border_col = IM_COL32(148, 163, 184, 90);
            txt_col = IM_COL32(142, 156, 176, 225);
        }
    }

    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fill_col, rounding);
    dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), border_col, rounding, ImDrawFlags_None, 1.0f);

    const float tag_size = std::max(10.5f, font_size * 0.72f);
    const ImVec2 sz = bold_font->CalcTextSizeA(tag_size, FLT_MAX, 0.0f, label);
    const float tx = snap_px(x0 + (pill_w - sz.x) * 0.5f);
    const float ty = snap_px(y0 + (pill_h - sz.y) * 0.5f);
    dl->AddText(bold_font, tag_size, ImVec2(tx, ty), txt_col, label);
}

void draw_speedometer(ImDrawList* dl, float screen_w, float screen_h,
                      ImFont* bold_font,
                      const HudState& hud, const ThemePalette& pal) {
    if (!hud.show_speedometer || !hud.in_vehicle) {
        return;
    }

    const float scale = std::clamp(screen_h / 1080.0f, 0.72f, 1.35f);
    const float box_w = snap_px(184.0f * scale);
    const float box_h = snap_px(76.0f * scale);
    const float margin_x = snap_px(28.0f * scale);
    const float margin_y = snap_px(28.0f * scale);

    const float x1 = screen_w - margin_x;
    const float x0 = x1 - box_w;
    const float y1 = screen_h - margin_y;
    const float y0 = y1 - box_h;

    draw_drop_shadow(dl, ImVec2(x0, y0), ImVec2(x1, y1), 3.0f);

    // Dark translucent gradient panel
    dl->AddRectFilledMultiColor(
        ImVec2(x0, y0), ImVec2(x1, y1),
        IM_COL32(14, 21, 34, 226), IM_COL32(14, 21, 34, 226),
        IM_COL32(8, 12, 20, 240), IM_COL32(8, 12, 20, 240));
    dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(255, 255, 255, 26), 0.0f, ImDrawFlags_None, 1.0f);

    // Top theme accent hairline
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y0 + 2.0f), pal.accent);

    const float kmh = std::isfinite(hud.speed_kmh) ? std::clamp(hud.speed_kmh, 0.0f, 9999.0f) : 0.0f;
    const float display_speed = hud.use_mph ? (kmh * 0.621371f) : kmh;
    const int speed_int = static_cast<int>(std::round(display_speed));

    char speed_buf[16]{};
    std::snprintf(speed_buf, sizeof(speed_buf), "%d", speed_int);
    const char* unit = hud.use_mph ? "MPH" : "KM/H";

    const float num_size = std::clamp(44.0f * scale, 31.0f, 54.0f);
    const float unit_size = std::clamp(14.5f * scale, 11.5f, 19.0f);
    const float label_size = std::clamp(11.5f * scale, 9.5f, 14.0f);
    const float pad_x = snap_px(14.0f * scale);

    const ImVec2 num_sz = bold_font->CalcTextSizeA(num_size, FLT_MAX, 0.0f, speed_buf);
    const ImVec2 unit_sz = bold_font->CalcTextSizeA(unit_size, FLT_MAX, 0.0f, unit);

    const float num_y = snap_px(y0 + 7.0f * scale);
    const float baseline_y = snap_px(num_y + num_sz.y);
    const float unit_x = snap_px(x1 - pad_x - unit_sz.x);
    const float unit_y = snap_px(baseline_y - unit_sz.y - 4.0f * scale);
    const float num_x = snap_px(std::max(x0 + pad_x, unit_x - 8.0f * scale - num_sz.x));

    dl->AddText(bold_font, label_size, ImVec2(x0 + pad_x, snap_px(y0 + 10.0f * scale)),
                IM_COL32(148, 163, 184, 180), "SPEED");

    // Subtle drop shadow under digits
    dl->AddText(bold_font, num_size, ImVec2(num_x + 1.0f, num_y + 1.0f), IM_COL32(0, 0, 0, 145), speed_buf);
    dl->AddText(bold_font, num_size, ImVec2(num_x, num_y), IM_COL32(246, 249, 255, 255), speed_buf);
    dl->AddText(bold_font, unit_size, ImVec2(unit_x, unit_y), pal.accent, unit);

    // Sleek speed bar
    const float bar_h = std::max(4.0f, snap_px(4.5f * scale));
    const float bar_x0 = x0 + pad_x;
    const float bar_x1 = x1 - pad_x;
    const float bar_y1 = y1 - snap_px(10.0f * scale);
    const float bar_y0 = bar_y1 - bar_h;
    const float ratio = std::clamp(kmh / 300.0f, 0.0f, 1.0f);

    dl->AddRectFilled(ImVec2(bar_x0, bar_y0), ImVec2(bar_x1, bar_y1), IM_COL32(255, 255, 255, 28), 1.5f);
    if (ratio > 0.005f) {
        const float fill_x1 = bar_x0 + (bar_x1 - bar_x0) * ratio;
        const ImU32 high_col = (ratio > 0.78f)
            ? IM_COL32(255, 92, 92, 255)
            : (ratio > 0.50f ? IM_COL32(255, 198, 72, 255) : pal.accent);
        dl->AddRectFilledMultiColor(
            ImVec2(bar_x0, bar_y0), ImVec2(fill_x1, bar_y1),
            pal.accent, high_col, high_col, pal.accent);
    }
}

void draw_toast(ImDrawList* dl, float screen_w, float screen_h,
                ImFont* body_font, const std::string& text,
                double remaining_sec, const ThemePalette& pal) {
    if (text.empty() || remaining_sec <= 0.0) {
        return;
    }

    const float alpha = static_cast<float>(std::clamp(remaining_sec / 0.45, 0.0, 1.0));
    const float font_size = std::clamp(0.021f * screen_h, 14.0f, 20.0f);
    const float max_text_w = std::clamp(screen_w * 0.42f, 220.0f, 520.0f);
    const ImVec2 sz = body_font->CalcTextSizeA(font_size, FLT_MAX, max_text_w, text.c_str());

    const float pad_x = 18.0f;
    const float pad_y = 9.0f;
    const float pill_w = snap_px(sz.x + pad_x * 2.0f + 4.0f);
    const float pill_h = snap_px(sz.y + pad_y * 2.0f);

    const float x0 = snap_px((screen_w - pill_w) * 0.5f);
    const float y1 = snap_px(screen_h - std::clamp(0.055f * screen_h, 32.0f, 64.0f));
    const float y0 = y1 - pill_h;
    const float x1 = x0 + pill_w;

    dl->AddRectFilled(
        ImVec2(x0 - 2.0f, y0 + 2.0f),
        ImVec2(x1 + 2.0f, y1 + 4.0f),
        scale_alpha(IM_COL32(0, 0, 0, 75), alpha),
        3.0f);
    dl->AddRectFilled(
        ImVec2(x0, y0), ImVec2(x1, y1),
        scale_alpha(IM_COL32(10, 15, 25, 236), alpha),
        2.0f);
    dl->AddRect(
        ImVec2(x0, y0), ImVec2(x1, y1),
        scale_alpha(IM_COL32(255, 255, 255, 28), alpha),
        2.0f, ImDrawFlags_None, 1.0f);

    // Crisp left theme accent strip
    dl->AddRectFilled(
        ImVec2(x0, y0), ImVec2(x0 + 3.0f, y1),
        scale_alpha(pal.accent, alpha));

    const float tx = snap_px(x0 + pad_x + 3.0f);
    const float ty = snap_px(y0 + pad_y);
    dl->AddText(body_font, font_size, ImVec2(tx, ty),
                scale_alpha(IM_COL32(242, 246, 252, 255), alpha),
                text.c_str(), nullptr, max_text_w);
}

} // namespace

MenuUi::MenuUi() = default;

void MenuUi::set_open(bool open) noexcept {
    if (open_ == open) {
        return;
    }
    open_ = open;
    if (open_) {
        smooth_sel_y_ = -1.0f;
    }
}

void MenuUi::push_toast(std::string message, double duration_sec) {
    std::lock_guard<std::mutex> lock(g_toast_mutex);
    if (message.empty()) {
        toast_text_.clear();
        toast_remaining_sec_ = 0.0;
        return;
    }
    toast_text_ = std::move(message);
    toast_remaining_sec_ = std::max(0.25, duration_sec);
}

void MenuUi::set_page_builder(std::function<MenuPage(const std::string& menu_id)> builder) {
    page_builder_ = std::move(builder);
    ensure_page_loaded();
}

void MenuUi::reset_to_root() {
    nav_stack_.clear();
    current_menu_id_ = "main";
    selected_index_ = 0;
    scroll_offset_ = 0;
    smooth_sel_y_ = -1.0f;
    ensure_page_loaded();
}

void MenuUi::ensure_page_loaded() {
    if (page_builder_) {
        active_page_ = page_builder_(current_menu_id_);
        if (active_page_.id.empty()) {
            active_page_.id = current_menu_id_;
        }
    }
    clamp_selection();
}

bool MenuUi::is_selectable(int index) const noexcept {
    if (index < 0 || index >= static_cast<int>(active_page_.rows.size())) {
        return false;
    }
    return active_page_.rows[static_cast<std::size_t>(index)].kind != RowKind::SectionHeader;
}

void MenuUi::clamp_selection() {
    const int n = static_cast<int>(active_page_.rows.size());
    if (n <= 0) {
        selected_index_ = 0;
        scroll_offset_ = 0;
        return;
    }

    selected_index_ = std::clamp(selected_index_, 0, n - 1);
    if (!is_selectable(selected_index_)) {
        int found = -1;
        for (int i = selected_index_ + 1; i < n; ++i) {
            if (is_selectable(i)) {
                found = i;
                break;
            }
        }
        if (found < 0) {
            for (int i = selected_index_ - 1; i >= 0; --i) {
                if (is_selectable(i)) {
                    found = i;
                    break;
                }
            }
        }
        selected_index_ = (found >= 0) ? found : 0;
    }

    if (n <= kMaxVisibleRows) {
        scroll_offset_ = 0;
        return;
    }

    if (selected_index_ < scroll_offset_) {
        scroll_offset_ = selected_index_;
    } else if (selected_index_ >= scroll_offset_ + kMaxVisibleRows) {
        scroll_offset_ = selected_index_ - kMaxVisibleRows + 1;
    }

    // Keep an immediately preceding SectionHeader visible above the selected row.
    if (scroll_offset_ > 0 && selected_index_ == scroll_offset_ &&
        active_page_.rows[static_cast<std::size_t>(scroll_offset_ - 1)].kind == RowKind::SectionHeader) {
        --scroll_offset_;
    }

    scroll_offset_ = std::clamp(scroll_offset_, 0, n - kMaxVisibleRows);
}

void MenuUi::enter_submenu(const std::string& target_id) {
    if (target_id.empty() || nav_stack_.size() >= 32u) {
        return;
    }
    last_selected_[current_menu_id_] = selected_index_;
    nav_stack_.push_back(current_menu_id_);
    current_menu_id_ = target_id;

    const auto it = last_selected_.find(current_menu_id_);
    selected_index_ = (it != last_selected_.end()) ? it->second : 0;
    scroll_offset_ = 0;
    smooth_sel_y_ = -1.0f;
    ensure_page_loaded();
}

void MenuUi::nav_up() {
    ensure_page_loaded();
    const int n = static_cast<int>(active_page_.rows.size());
    if (n <= 0) {
        return;
    }
    for (int step = 1; step <= n; ++step) {
        const int cand = (selected_index_ - step + n) % n;
        if (is_selectable(cand)) {
            selected_index_ = cand;
            break;
        }
    }
    last_selected_[current_menu_id_] = selected_index_;
    clamp_selection();
}

void MenuUi::nav_down() {
    ensure_page_loaded();
    const int n = static_cast<int>(active_page_.rows.size());
    if (n <= 0) {
        return;
    }
    for (int step = 1; step <= n; ++step) {
        const int cand = (selected_index_ + step) % n;
        if (is_selectable(cand)) {
            selected_index_ = cand;
            break;
        }
    }
    last_selected_[current_menu_id_] = selected_index_;
    clamp_selection();
}

void MenuUi::step_row_horizontal(int delta) {
    ensure_page_loaded();
    if (!is_selectable(selected_index_)) {
        return;
    }

    const MenuRow row = active_page_.rows[static_cast<std::size_t>(selected_index_)];
    switch (row.kind) {
        case RowKind::Toggle: {
            const bool next = !row.bool_val;
            if (row.on_toggle) {
                row.on_toggle(next);
            }
            break;
        }
        case RowKind::IntSlider: {
            const int64_t step = row.int_step > 0 ? static_cast<int64_t>(row.int_step) : 1;
            const int64_t lo = static_cast<int64_t>(std::min(row.int_min, row.int_max));
            const int64_t hi = static_cast<int64_t>(std::max(row.int_min, row.int_max));
            const int64_t stepped = static_cast<int64_t>(row.int_val) + static_cast<int64_t>(delta) * step;
            const int next = static_cast<int>(std::clamp(stepped, lo, hi));
            if (row.on_int) {
                row.on_int(next);
            }
            break;
        }
        case RowKind::FloatSlider: {
            const float step = row.float_step > 0.0f ? row.float_step : 0.1f;
            const float lo = std::min(row.float_min, row.float_max);
            const float hi = std::max(row.float_min, row.float_max);
            float next = std::clamp(row.float_val + static_cast<float>(delta) * step, lo, hi);
            if (std::fabs(next) < 1e-6f) {
                next = 0.0f;
            }
            if (row.on_float) {
                row.on_float(next);
            }
            break;
        }
        case RowKind::Choice: {
            const int count = static_cast<int>(row.choices.size());
            if (count > 0) {
                const int next = ((row.choice_index + delta) % count + count) % count;
                if (row.on_choice) {
                    row.on_choice(next);
                }
            }
            break;
        }
        case RowKind::Action:
        case RowKind::Submenu:
        case RowKind::SectionHeader:
        default:
            break;
    }

    ensure_page_loaded();
}

void MenuUi::nav_left() {
    step_row_horizontal(-1);
}

void MenuUi::nav_right() {
    step_row_horizontal(1);
}

void MenuUi::nav_select() {
    ensure_page_loaded();
    if (!is_selectable(selected_index_)) {
        return;
    }

    const MenuRow row = active_page_.rows[static_cast<std::size_t>(selected_index_)];
    switch (row.kind) {
        case RowKind::Action:
            if (row.on_activate) {
                row.on_activate();
            }
            ensure_page_loaded();
            break;
        case RowKind::Submenu:
            if (row.on_activate) {
                row.on_activate();
            }
            enter_submenu(row.target_menu);
            break;
        case RowKind::Toggle:
            if (row.on_toggle) {
                row.on_toggle(!row.bool_val);
            }
            ensure_page_loaded();
            break;
        case RowKind::IntSlider:
            if (row.on_activate) {
                row.on_activate();
            } else if (row.on_int) {
                row.on_int(row.int_val);
            }
            ensure_page_loaded();
            break;
        case RowKind::FloatSlider:
            if (row.on_activate) {
                row.on_activate();
            } else if (row.on_float) {
                row.on_float(row.float_val);
            }
            ensure_page_loaded();
            break;
        case RowKind::Choice:
            if (row.on_activate) {
                row.on_activate();
                ensure_page_loaded();
            } else {
                step_row_horizontal(1);
            }
            break;
        case RowKind::SectionHeader:
        default:
            break;
    }
}

void MenuUi::nav_back() {
    if (nav_stack_.empty()) {
        set_open(false);
        return;
    }
    last_selected_[current_menu_id_] = selected_index_;
    current_menu_id_ = nav_stack_.back();
    nav_stack_.pop_back();

    const auto it = last_selected_.find(current_menu_id_);
    selected_index_ = (it != last_selected_.end()) ? it->second : 0;
    scroll_offset_ = 0;
    smooth_sel_y_ = -1.0f;
    ensure_page_loaded();
}

void MenuUi::render(ImDrawList* dl, float screen_w, float screen_h,
                    ImFont* title_font, ImFont* body_font, ImFont* bold_font,
                    const HudState& hud, float dt_sec) {
    if (!dl || !std::isfinite(screen_w) || !std::isfinite(screen_h) ||
        screen_w <= 16.0f || screen_h <= 16.0f) {
        return;
    }

    ImFont* fallback_font = ImGui::GetFont();
    ImFont* f_body = body_font ? body_font : fallback_font;
    ImFont* f_bold = bold_font ? bold_font : f_body;
    ImFont* f_title = title_font ? title_font : f_bold;
    if (!f_body) {
        return;
    }

    const float clamped_dt = std::isfinite(dt_sec) ? std::clamp(dt_sec, 0.0f, 0.1f) : 0.0f;
    const ThemePalette pal = palette_for(settings_.theme);

    // Tick and snapshot toast state safely across threads.
    std::string toast_copy;
    double toast_rem = 0.0;
    {
        std::lock_guard<std::mutex> lock(g_toast_mutex);
        if (toast_remaining_sec_ > 0.0) {
            toast_remaining_sec_ = std::max(0.0, toast_remaining_sec_ - static_cast<double>(clamped_dt));
            toast_rem = toast_remaining_sec_;
            toast_copy = toast_text_;
            if (toast_remaining_sec_ <= 0.0) {
                toast_text_.clear();
            }
        }
    }

    // Speedometer HUD renders independently of menu open state.
    draw_speedometer(dl, screen_w, screen_h, f_bold, hud, pal);

    if (open_) {
        ensure_page_loaded();

        const float safe_width = std::isfinite(settings_.width) ? settings_.width : 0.225f;
        const float safe_pos_x = std::isfinite(settings_.pos_x) ? settings_.pos_x : 0.024f;
        const float safe_pos_y = std::isfinite(settings_.pos_y) ? settings_.pos_y : 0.036f;

        const float menu_w = snap_px(std::clamp(safe_width * screen_w, 280.0f, 480.0f));
        const float menu_x = snap_px(std::clamp(safe_pos_x * screen_w, 8.0f,
                                                std::max(8.0f, screen_w - menu_w - 8.0f)));
        const float menu_y = snap_px(std::clamp(safe_pos_y * screen_h, 8.0f,
                                                std::max(8.0f, screen_h - 220.0f)));
        const float pad_x = 12.0f;

        const float header_h = snap_px(std::clamp(0.095f * screen_h, 72.0f, 108.0f));
        const float sub_h = snap_px(std::clamp(0.034f * screen_h, 26.0f, 38.0f));
        const float row_h = snap_px(std::clamp(0.035f * screen_h, 27.0f, 40.0f));
        const float footer_h = snap_px(std::clamp(0.030f * screen_h, 22.0f, 34.0f));

        const int total_rows = static_cast<int>(active_page_.rows.size());
        const int visible_rows = std::min(total_rows, kMaxVisibleRows);
        const float list_h = static_cast<float>(std::max(visible_rows, 1)) * row_h;

        // Compute 1-based selectable item counter (skips SectionHeaders).
        int selectable_total = 0;
        int selectable_pos = 0;
        for (int i = 0; i < total_rows; ++i) {
            if (is_selectable(i)) {
                ++selectable_total;
                if (i == selected_index_) {
                    selectable_pos = selectable_total;
                }
            }
        }

        char counter_buf[32]{};
        std::snprintf(counter_buf, sizeof(counter_buf), "%d / %d", selectable_pos, selectable_total);

        const float body_size = std::clamp(0.0225f * screen_h, 15.0f, 19.0f);
        const float sub_size = std::clamp(body_size * 0.84f, 13.0f, 16.5f);
        const float title_size = std::clamp(header_h * 0.44f, 28.0f, 44.0f);

        const float sub_y = menu_y + header_h;
        const float list_y = sub_y + sub_h;
        const float footer_y = list_y + list_h;
        const float total_main_h = (footer_y + footer_h) - menu_y;

        // Soft drop shadow behind main menu column
        draw_drop_shadow(dl, ImVec2(menu_x, menu_y), ImVec2(menu_x + menu_w, menu_y + total_main_h));

        // -----------------------------------------------------------------
        // 1. Iconic GTAVMenuBase Header Banner
        // -----------------------------------------------------------------
        dl->AddRectFilledMultiColor(
            ImVec2(menu_x, menu_y), ImVec2(menu_x + menu_w, menu_y + header_h),
            pal.header_tl, pal.header_tr, pal.header_br, pal.header_bl);

        // Subtle top glossy highlight band
        dl->AddRectFilledMultiColor(
            ImVec2(menu_x, menu_y), ImVec2(menu_x + menu_w, menu_y + header_h * 0.46f),
            IM_COL32(255, 255, 255, 30), IM_COL32(255, 255, 255, 20),
            IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 0));

        // Subtle angled architectural sheen stripes clipped to banner
        dl->PushClipRect(ImVec2(menu_x, menu_y), ImVec2(menu_x + menu_w, menu_y + header_h), true);
        {
            const float s1_x = menu_x + menu_w * 0.68f;
            const ImVec2 stripe1[4] = {
                ImVec2(s1_x, menu_y),
                ImVec2(s1_x + 26.0f, menu_y),
                ImVec2(s1_x - 14.0f, menu_y + header_h),
                ImVec2(s1_x - 40.0f, menu_y + header_h),
            };
            dl->AddConvexPolyFilled(stripe1, 4, IM_COL32(255, 255, 255, 14));

            const float s2_x = menu_x + menu_w * 0.84f;
            const ImVec2 stripe2[4] = {
                ImVec2(s2_x, menu_y),
                ImVec2(s2_x + 12.0f, menu_y),
                ImVec2(s2_x - 28.0f, menu_y + header_h),
                ImVec2(s2_x - 40.0f, menu_y + header_h),
            };
            dl->AddConvexPolyFilled(stripe2, 4, IM_COL32(255, 255, 255, 10));
        }
        dl->PopClipRect();

        // Crisp bottom accent hairline on banner
        dl->AddRectFilled(
            ImVec2(menu_x, menu_y + header_h - 2.0f),
            ImVec2(menu_x + menu_w, menu_y + header_h),
            scale_alpha(pal.accent, 0.85f));

        // Centered stylized "VISE Menu" title with crisp drop shadow
        const char* title_str = "VISE Menu";
        const ImVec2 title_sz = f_title->CalcTextSizeA(title_size, FLT_MAX, 0.0f, title_str);
        const float title_x = snap_px(menu_x + (menu_w - title_sz.x) * 0.5f);
        const float title_y = snap_px(menu_y + (header_h - title_sz.y) * 0.5f - 1.0f);
        dl->AddText(f_title, title_size, ImVec2(title_x + 2.0f, title_y + 2.0f), IM_COL32(0, 0, 0, 165), title_str);
        dl->AddText(f_title, title_size, ImVec2(title_x + 1.0f, title_y + 1.0f), IM_COL32(0, 0, 0, 105), title_str);
        dl->AddText(f_title, title_size, ImVec2(title_x, title_y), IM_COL32(255, 255, 255, 255), title_str);

        // -----------------------------------------------------------------
        // 2. Solid Black Subheader Bar
        // -----------------------------------------------------------------
        dl->AddRectFilled(
            ImVec2(menu_x, sub_y),
            ImVec2(menu_x + menu_w, sub_y + sub_h),
            IM_COL32(0, 0, 0, 248));
        dl->AddLine(
            ImVec2(menu_x, sub_y + sub_h - 1.0f),
            ImVec2(menu_x + menu_w, sub_y + sub_h - 1.0f),
            IM_COL32(255, 255, 255, 20), 1.0f);

        const std::string subtitle = active_page_.subtitle.empty()
            ? std::string("MAIN MENU")
            : to_upper_ascii(active_page_.subtitle);

        const ImVec2 sub_sz = f_bold->CalcTextSizeA(sub_size, FLT_MAX, 0.0f, subtitle.c_str());
        const ImVec2 cnt_sz = f_bold->CalcTextSizeA(sub_size, FLT_MAX, 0.0f, counter_buf);
        const float sub_text_y = snap_px(sub_y + (sub_h - sub_sz.y) * 0.5f);
        const float cnt_text_y = snap_px(sub_y + (sub_h - cnt_sz.y) * 0.5f);

        dl->AddText(f_bold, sub_size, ImVec2(menu_x + pad_x, sub_text_y), pal.accent, subtitle.c_str());
        dl->AddText(f_bold, sub_size, ImVec2(menu_x + menu_w - pad_x - cnt_sz.x, cnt_text_y),
                    IM_COL32(240, 244, 248, 250), counter_buf);

        // -----------------------------------------------------------------
        // 3. Option Rows Background + Smooth Selection Bar
        // -----------------------------------------------------------------
        dl->AddRectFilledMultiColor(
            ImVec2(menu_x, list_y), ImVec2(menu_x + menu_w, list_y + list_h),
            IM_COL32(15, 22, 34, 220), IM_COL32(15, 22, 34, 220),
            IM_COL32(10, 14, 22, 235), IM_COL32(10, 14, 22, 235));

        if (total_rows <= 0) {
            const char* empty_msg = "No items available";
            const ImVec2 esz = f_body->CalcTextSizeA(body_size, FLT_MAX, 0.0f, empty_msg);
            dl->AddText(f_body, body_size,
                        ImVec2(snap_px(menu_x + pad_x), snap_px(list_y + (row_h - esz.y) * 0.5f)),
                        IM_COL32(148, 163, 184, 200), empty_msg);
        } else {
            // Subtle alternating row stripes for scanability
            for (int vis = 0; vis < visible_rows; ++vis) {
                if ((vis & 1) == 1) {
                    const float ry = list_y + static_cast<float>(vis) * row_h;
                    dl->AddRectFilled(
                        ImVec2(menu_x, ry), ImVec2(menu_x + menu_w, ry + row_h),
                        IM_COL32(255, 255, 255, 5));
                }
            }

            // Smooth exponential interpolation of selection highlight bar
            const int sel_vis = selected_index_ - scroll_offset_;
            const bool sel_in_view = (sel_vis >= 0 && sel_vis < visible_rows && is_selectable(selected_index_));
            if (sel_in_view) {
                const float target_y = list_y + static_cast<float>(sel_vis) * row_h;
                if (!std::isfinite(smooth_sel_y_) || smooth_sel_y_ < 0.0f || clamped_dt <= 0.0f ||
                    std::fabs(smooth_sel_y_ - target_y) > row_h * 6.0f) {
                    smooth_sel_y_ = target_y;
                } else {
                    const float lerp_t = 1.0f - std::exp(-24.0f * clamped_dt);
                    smooth_sel_y_ += (target_y - smooth_sel_y_) * lerp_t;
                    if (std::fabs(smooth_sel_y_ - target_y) < 0.35f) {
                        smooth_sel_y_ = target_y;
                    }
                }

                const float bar_y0 = snap_px(std::clamp(smooth_sel_y_, list_y, list_y + list_h - row_h));
                const float bar_y1 = bar_y0 + row_h;

                dl->AddRectFilledMultiColor(
                    ImVec2(menu_x, bar_y0), ImVec2(menu_x + menu_w, bar_y1),
                    IM_COL32(244, 247, 252, 250), IM_COL32(244, 247, 252, 250),
                    IM_COL32(230, 236, 244, 248), IM_COL32(230, 236, 244, 248));
                // Crisp 3px theme accent indicator on the left edge of active row
                dl->AddRectFilled(
                    ImVec2(menu_x, bar_y0), ImVec2(menu_x + 3.0f, bar_y1),
                    pal.accent);
            }

            // Draw individual rows
            for (int vis = 0; vis < visible_rows; ++vis) {
                const int idx = scroll_offset_ + vis;
                if (idx < 0 || idx >= total_rows) {
                    break;
                }

                const MenuRow& row = active_page_.rows[static_cast<std::size_t>(idx)];
                const float ry0 = list_y + static_cast<float>(vis) * row_h;
                const float ry1 = ry0 + row_h;
                const float rcy = ry0 + row_h * 0.5f;
                const bool is_sel = (idx == selected_index_) && is_selectable(idx);

                if (row.kind == RowKind::SectionHeader) {
                    dl->AddRectFilled(
                        ImVec2(menu_x, ry0), ImVec2(menu_x + menu_w, ry1),
                        IM_COL32(0, 0, 0, 72));
                    const std::string hdr = to_upper_ascii(row.label);
                    const float hdr_size = std::clamp(body_size * 0.78f, 11.5f, 14.5f);
                    const ImVec2 hsz = f_bold->CalcTextSizeA(hdr_size, FLT_MAX, 0.0f, hdr.c_str());
                    const float hy = snap_px(rcy - hsz.y * 0.5f);
                    dl->AddText(f_bold, hdr_size, ImVec2(menu_x + pad_x, hy), pal.accent, hdr.c_str());
                    const float line_x0 = menu_x + pad_x + hsz.x + 8.0f;
                    if (line_x0 < menu_x + menu_w - pad_x) {
                        dl->AddLine(
                            ImVec2(line_x0, snap_px(rcy)),
                            ImVec2(menu_x + menu_w - pad_x, snap_px(rcy)),
                            pal.accent_dim, 1.0f);
                    }
                    continue;
                }

                // Determine right-hand reserved width so label never overlaps right control.
                float right_reserve = 12.0f;
                std::string value_str;
                switch (row.kind) {
                    case RowKind::Submenu:
                        right_reserve = 28.0f;
                        break;
                    case RowKind::Toggle:
                        right_reserve = 52.0f;
                        break;
                    case RowKind::IntSlider:
                        value_str = row.right_text.empty() ? std::to_string(row.int_val) : row.right_text;
                        right_reserve = f_body->CalcTextSizeA(body_size, FLT_MAX, 0.0f, value_str.c_str()).x + 36.0f;
                        break;
                    case RowKind::FloatSlider:
                        value_str = format_float_value(row);
                        right_reserve = f_body->CalcTextSizeA(body_size, FLT_MAX, 0.0f, value_str.c_str()).x + 36.0f;
                        break;
                    case RowKind::Choice: {
                        if (!row.choices.empty()) {
                            const int ci = std::clamp(row.choice_index, 0, static_cast<int>(row.choices.size()) - 1);
                            value_str = row.choices[static_cast<std::size_t>(ci)];
                        } else {
                            value_str = row.right_text;
                        }
                        right_reserve = f_body->CalcTextSizeA(body_size, FLT_MAX, 0.0f, value_str.c_str()).x + 36.0f;
                        break;
                    }
                    case RowKind::Action:
                        if (!row.right_text.empty()) {
                            right_reserve = f_body->CalcTextSizeA(body_size, FLT_MAX, 0.0f, row.right_text.c_str()).x + 18.0f;
                        }
                        break;
                    case RowKind::SectionHeader:
                    default:
                        break;
                }

                const ImU32 text_col = is_sel ? IM_COL32(11, 14, 20, 255) : IM_COL32(238, 242, 247, 245);
                ImFont* row_font = is_sel ? f_bold : f_body;
                const ImVec2 lsz = row_font->CalcTextSizeA(body_size, FLT_MAX, 0.0f, row.label.c_str());
                const float lx = menu_x + pad_x + (is_sel ? 2.0f : 0.0f);
                const float ly = snap_px(rcy - lsz.y * 0.5f);
                const float label_clip_max = std::max(lx + 40.0f, menu_x + menu_w - pad_x - right_reserve);

                dl->PushClipRect(ImVec2(menu_x, ry0), ImVec2(label_clip_max, ry1), true);
                dl->AddText(row_font, body_size, ImVec2(lx, ly), text_col, row.label.c_str());
                dl->PopClipRect();

                const float right_edge = menu_x + menu_w - pad_x;
                switch (row.kind) {
                    case RowKind::Submenu: {
                        const ImU32 chev_col = is_sel ? IM_COL32(11, 14, 20, 235) : IM_COL32(205, 218, 236, 215);
                        draw_double_chevron_right(dl, right_edge, rcy, 10.0f, chev_col);
                        break;
                    }
                    case RowKind::Toggle:
                        draw_toggle_pill(dl, f_bold, body_size, right_edge, rcy, row.bool_val, is_sel, pal);
                        break;
                    case RowKind::IntSlider:
                    case RowKind::FloatSlider:
                    case RowKind::Choice:
                        draw_slider_value(dl, row_font, body_size, right_edge, rcy, value_str, is_sel, pal);
                        break;
                    case RowKind::Action:
                        if (!row.right_text.empty()) {
                            const ImVec2 rsz = f_body->CalcTextSizeA(body_size * 0.90f, FLT_MAX, 0.0f, row.right_text.c_str());
                            const ImU32 rcol = is_sel ? IM_COL32(36, 44, 58, 235) : IM_COL32(168, 182, 204, 220);
                            dl->AddText(f_body, body_size * 0.90f,
                                        ImVec2(snap_px(right_edge - rsz.x), snap_px(rcy - rsz.y * 0.5f)),
                                        rcol, row.right_text.c_str());
                        }
                        break;
                    case RowKind::SectionHeader:
                    default:
                        break;
                }
            }
        }

        // -----------------------------------------------------------------
        // 4. Bottom Chevron Footer Bar
        // -----------------------------------------------------------------
        dl->AddRectFilled(
            ImVec2(menu_x, footer_y),
            ImVec2(menu_x + menu_w, footer_y + footer_h),
            pal.footer_bg);
        dl->AddLine(
            ImVec2(menu_x, footer_y),
            ImVec2(menu_x + menu_w, footer_y),
            IM_COL32(255, 255, 255, 26), 1.0f);

        const bool can_scroll_up = (scroll_offset_ > 0) || (selectable_total > 1);
        const bool can_scroll_dn = (scroll_offset_ + visible_rows < total_rows) || (selectable_total > 1);
        const ImU32 up_col = can_scroll_up ? IM_COL32(236, 242, 250, 235) : IM_COL32(140, 154, 174, 90);
        const ImU32 dn_col = can_scroll_dn ? IM_COL32(236, 242, 250, 235) : IM_COL32(140, 154, 174, 90);
        draw_up_down_chevrons(dl, snap_px(menu_x + menu_w * 0.5f), snap_px(footer_y + footer_h * 0.5f),
                              up_col, dn_col);

        const float foot_size = std::clamp(body_size * 0.78f, 11.5f, 14.5f);
        const ImVec2 fcnt_sz = f_bold->CalcTextSizeA(foot_size, FLT_MAX, 0.0f, counter_buf);
        dl->AddText(f_bold, foot_size,
                    ImVec2(snap_px(menu_x + menu_w - pad_x - fcnt_sz.x),
                           snap_px(footer_y + (footer_h - fcnt_sz.y) * 0.5f)),
                    IM_COL32(198, 210, 226, 215), counter_buf);

        if (!nav_stack_.empty()) {
            const char* back_hint = "BACK";
            const ImVec2 bsz = f_body->CalcTextSizeA(foot_size, FLT_MAX, 0.0f, back_hint);
            dl->AddText(f_body, foot_size,
                        ImVec2(menu_x + pad_x, snap_px(footer_y + (footer_h - bsz.y) * 0.5f)),
                        IM_COL32(150, 166, 188, 185), back_hint);
        }

        // Crisp 1px outer frame around main menu column
        dl->AddRect(
            ImVec2(menu_x, menu_y),
            ImVec2(menu_x + menu_w, footer_y + footer_h),
            IM_COL32(255, 255, 255, 22), 0.0f, ImDrawFlags_None, 1.0f);

        // -----------------------------------------------------------------
        // 5. Separate Description Footer Box (5px vertical gap)
        // -----------------------------------------------------------------
        std::string desc_text;
        if (is_selectable(selected_index_)) {
            desc_text = active_page_.rows[static_cast<std::size_t>(selected_index_)].description;
        }
        const char* hint_str = "Arrows/Num: Nav | Enter: Select | Backspace: Back | F4: Hide";

        const float desc_y = footer_y + footer_h + 5.0f;
        const float wrap_w = std::max(60.0f, menu_w - pad_x * 2.0f);
        const float desc_font_size = std::clamp(body_size * 0.88f, 13.0f, 16.5f);
        const float hint_font_size = std::clamp(body_size * 0.72f, 11.0f, 13.5f);

        const ImVec2 desc_sz = desc_text.empty()
            ? ImVec2(0.0f, 0.0f)
            : f_body->CalcTextSizeA(desc_font_size, FLT_MAX, wrap_w, desc_text.c_str());
        const ImVec2 hint_sz = f_body->CalcTextSizeA(hint_font_size, FLT_MAX, wrap_w, hint_str);

        const float top_pad = 9.0f;
        const float bot_pad = 7.0f;
        const float mid_gap = desc_text.empty() ? 0.0f : 7.0f;
        const float desc_h = snap_px(top_pad + desc_sz.y + mid_gap + (desc_text.empty() ? 0.0f : 6.0f) + hint_sz.y + bot_pad);

        draw_drop_shadow(dl, ImVec2(menu_x, desc_y), ImVec2(menu_x + menu_w, desc_y + desc_h));
        dl->AddRectFilledMultiColor(
            ImVec2(menu_x, desc_y), ImVec2(menu_x + menu_w, desc_y + desc_h),
            IM_COL32(13, 19, 30, 232), IM_COL32(13, 19, 30, 232),
            IM_COL32(8, 12, 20, 242), IM_COL32(8, 12, 20, 242));
        dl->AddRect(
            ImVec2(menu_x, desc_y), ImVec2(menu_x + menu_w, desc_y + desc_h),
            IM_COL32(255, 255, 255, 20), 0.0f, ImDrawFlags_None, 1.0f);

        // Crisp 2px top theme hairline
        dl->AddRectFilled(
            ImVec2(menu_x, desc_y), ImVec2(menu_x + menu_w, desc_y + 2.0f),
            pal.accent);

        float cur_y = desc_y + top_pad;
        if (!desc_text.empty()) {
            dl->AddText(f_body, desc_font_size, ImVec2(menu_x + pad_x, snap_px(cur_y)),
                        IM_COL32(226, 233, 244, 242), desc_text.c_str(), nullptr, wrap_w);
            cur_y += desc_sz.y + mid_gap;
            dl->AddLine(
                ImVec2(menu_x + pad_x, snap_px(cur_y)),
                ImVec2(menu_x + menu_w - pad_x, snap_px(cur_y)),
                IM_COL32(255, 255, 255, 20), 1.0f);
            cur_y += 6.0f;
        }

        dl->AddText(f_body, hint_font_size, ImVec2(menu_x + pad_x, snap_px(cur_y)),
                    IM_COL32(148, 163, 184, 215), hint_str, nullptr, wrap_w);
    }

    // Live toast notification pill (bottom-center, smooth fade-out).
    draw_toast(dl, screen_w, screen_h, f_body, toast_copy, toast_rem, pal);
}

} // namespace vise_menu

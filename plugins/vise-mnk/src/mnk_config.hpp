#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace vise_mnk {

inline constexpr float kSensitivityMin        = 0.10f;
inline constexpr float kSensitivityMax        = 5.00f;
inline constexpr float kSensitivityDefault    = 1.00f;

inline constexpr float kAimSensMultMin        = 0.15f;
inline constexpr float kAimSensMultMax        = 1.50f;
inline constexpr float kAimSensMultDefault    = 0.60f;

inline constexpr float kDeadzoneCompMin       = 0.00f;
inline constexpr float kDeadzoneCompMax       = 0.35f;
inline constexpr float kDeadzoneCompDefault   = 0.14f;

inline constexpr float kMouseSmoothingMin     = 0.00f;
inline constexpr float kMouseSmoothingMax     = 0.80f;
inline constexpr float kMouseSmoothingDefault = 0.35f;

inline constexpr float kWalkScaleMin          = 0.20f;
inline constexpr float kWalkScaleMax          = 0.80f;
inline constexpr float kWalkScaleDefault      = 0.45f;

struct MnkConfig {
    bool enabled = true;
    bool mouse_look_on_start = false;
    float sensitivity = kSensitivityDefault;
    float aim_sens_mult = kAimSensMultDefault;
    float deadzone_comp = kDeadzoneCompDefault;
    float mouse_smoothing = kMouseSmoothingDefault;
    bool invert_y = false;
    float walk_scale = kWalkScaleDefault;
    bool mouse_wheel_enabled = false;
};

namespace detail {

inline std::string_view trim_ascii(std::string_view sv) noexcept {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) {
        sv.remove_prefix(1u);
    }
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) {
        sv.remove_suffix(1u);
    }
    return sv;
}

inline std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const unsigned char ch : sv) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

inline bool parse_bool(std::string_view raw, bool fallback) noexcept {
    const std::string lower = to_lower_ascii(trim_ascii(raw));
    if (lower == "1" || lower == "true" || lower == "yes" || lower == "on") {
        return true;
    }
    if (lower == "0" || lower == "false" || lower == "no" || lower == "off") {
        return false;
    }
    return fallback;
}

inline float clamp_finite(float val, float fallback, float min_val, float max_val) noexcept {
    if (!std::isfinite(val)) {
        return fallback;
    }
    return std::clamp(val, min_val, max_val);
}

// Locale-independent decimal float parser (handles optional +/- sign and decimal point).
inline float parse_float(std::string_view raw, float fallback, float min_val, float max_val) noexcept {
    const std::string_view s = trim_ascii(raw);
    if (s.empty()) {
        return fallback;
    }

    std::size_t i = 0u;
    bool negative = false;
    if (s[i] == '+') {
        ++i;
    } else if (s[i] == '-') {
        negative = true;
        ++i;
    }
    if (i >= s.size()) {
        return fallback;
    }

    double value = 0.0;
    bool saw_digit = false;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        saw_digit = true;
        value = value * 10.0 + static_cast<double>(s[i] - '0');
        ++i;
    }
    if (i < s.size() && s[i] == '.') {
        ++i;
        double frac = 0.1;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            saw_digit = true;
            value += static_cast<double>(s[i] - '0') * frac;
            frac *= 0.1;
            ++i;
        }
    }
    if (!saw_digit || i != s.size()) {
        return fallback;
    }
    if (negative) {
        value = -value;
    }
    return clamp_finite(static_cast<float>(value), fallback, min_val, max_val);
}

// Locale-independent fixed 2-decimal formatter (always emits '.' decimal separator).
inline std::string format_fixed_2(float value) {
    const double d = std::isfinite(value) ? static_cast<double>(value) : 0.0;
    const long long scaled = std::llround(d * 100.0);
    const bool neg = (scaled < 0);
    const unsigned long long abs_scaled = neg
        ? static_cast<unsigned long long>(-(scaled + 1)) + 1ull
        : static_cast<unsigned long long>(scaled);
    const unsigned long long whole = abs_scaled / 100ull;
    const unsigned long long frac = abs_scaled % 100ull;
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%s%llu.%02llu", neg ? "-" : "", whole, frac);
    return std::string(buf);
}

} // namespace detail

inline MnkConfig clamp_mnk_config(MnkConfig cfg) noexcept {
    cfg.sensitivity = detail::clamp_finite(
        cfg.sensitivity, kSensitivityDefault, kSensitivityMin, kSensitivityMax);
    cfg.aim_sens_mult = detail::clamp_finite(
        cfg.aim_sens_mult, kAimSensMultDefault, kAimSensMultMin, kAimSensMultMax);
    cfg.deadzone_comp = detail::clamp_finite(
        cfg.deadzone_comp, kDeadzoneCompDefault, kDeadzoneCompMin, kDeadzoneCompMax);
    cfg.mouse_smoothing = detail::clamp_finite(
        cfg.mouse_smoothing, kMouseSmoothingDefault, kMouseSmoothingMin, kMouseSmoothingMax);
    cfg.walk_scale = detail::clamp_finite(
        cfg.walk_scale, kWalkScaleDefault, kWalkScaleMin, kWalkScaleMax);
    return cfg;
}

inline MnkConfig parse_config_text(std::string_view text) {
    MnkConfig cfg{};
    std::size_t pos = 0u;
    while (pos < text.size()) {
        std::size_t eol = text.find('\n', pos);
        if (eol == std::string_view::npos) {
            eol = text.size();
        }
        std::string_view line = text.substr(pos, eol - pos);
        pos = (eol < text.size()) ? (eol + 1u) : text.size();

        const std::size_t hash_pos = line.find('#');
        if (hash_pos != std::string_view::npos) {
            line = line.substr(0u, hash_pos);
        }
        const std::size_t semi_pos = line.find(';');
        if (semi_pos != std::string_view::npos) {
            line = line.substr(0u, semi_pos);
        }
        line = detail::trim_ascii(line);
        if (line.empty() || line.front() == '[') {
            continue;
        }

        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            continue;
        }
        const std::string key = detail::to_lower_ascii(detail::trim_ascii(line.substr(0u, eq)));
        const std::string_view val = detail::trim_ascii(line.substr(eq + 1u));

        if (key == "enabled") {
            cfg.enabled = detail::parse_bool(val, cfg.enabled);
        } else if (key == "mouse_look_on_start") {
            cfg.mouse_look_on_start = detail::parse_bool(val, cfg.mouse_look_on_start);
        } else if (key == "sensitivity") {
            cfg.sensitivity = detail::parse_float(val, cfg.sensitivity, kSensitivityMin, kSensitivityMax);
        } else if (key == "aim_sens_mult" || key == "aim_sensitivity") {
            cfg.aim_sens_mult = detail::parse_float(val, cfg.aim_sens_mult, kAimSensMultMin, kAimSensMultMax);
        } else if (key == "deadzone_comp") {
            cfg.deadzone_comp = detail::parse_float(val, cfg.deadzone_comp, kDeadzoneCompMin, kDeadzoneCompMax);
        } else if (key == "mouse_smoothing") {
            cfg.mouse_smoothing = detail::parse_float(
                val, cfg.mouse_smoothing, kMouseSmoothingMin, kMouseSmoothingMax);
        } else if (key == "invert_y") {
            cfg.invert_y = detail::parse_bool(val, cfg.invert_y);
        } else if (key == "walk_scale") {
            cfg.walk_scale = detail::parse_float(val, cfg.walk_scale, kWalkScaleMin, kWalkScaleMax);
        } else if (key == "mouse_wheel_enabled" || key == "wheel_dpad") {
            cfg.mouse_wheel_enabled = detail::parse_bool(val, cfg.mouse_wheel_enabled);
        }
    }
    return cfg;
}

inline std::string serialize_mnk_config(const MnkConfig& raw_cfg) {
    const MnkConfig cfg = clamp_mnk_config(raw_cfg);
    std::string out;
    out.reserve(320u);
    out += "# VISE Universal PC Mouse & Keyboard Plugin (vise-mnk.asi)\n";
    out += "[vise-mnk]\n";
    out += "enabled = ";
    out += cfg.enabled ? "1\n" : "0\n";
    out += "mouse_look_on_start = ";
    out += cfg.mouse_look_on_start ? "1\n" : "0\n";
    out += "sensitivity = ";
    out += detail::format_fixed_2(cfg.sensitivity);
    out += "\n";
    out += "aim_sens_mult = ";
    out += detail::format_fixed_2(cfg.aim_sens_mult);
    out += "\n";
    out += "deadzone_comp = ";
    out += detail::format_fixed_2(cfg.deadzone_comp);
    out += "\n";
    out += "mouse_smoothing = ";
    out += detail::format_fixed_2(cfg.mouse_smoothing);
    out += "\n";
    out += "invert_y = ";
    out += cfg.invert_y ? "1\n" : "0\n";
    out += "walk_scale = ";
    out += detail::format_fixed_2(cfg.walk_scale);
    out += "\n";
    out += "mouse_wheel_enabled = ";
    out += cfg.mouse_wheel_enabled ? "1\n" : "0\n";
    return out;
}

inline std::string serialize_config_text(const MnkConfig& cfg) {
    return serialize_mnk_config(cfg);
}

inline MnkConfig load_config_file(const std::filesystem::path& path, bool* out_found = nullptr) {
    if (out_found != nullptr) {
        *out_found = false;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        return MnkConfig{};
    }
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        return MnkConfig{};
    }
    std::string content(
        (std::istreambuf_iterator<char>(in)),
        std::istreambuf_iterator<char>());
    if (out_found != nullptr) {
        *out_found = true;
    }
    return parse_config_text(content);
}

inline MnkConfig load_mnk_config(const std::filesystem::path& path, bool* out_found = nullptr) {
    return load_config_file(path, out_found);
}

inline bool save_mnk_config(const std::filesystem::path& path, const MnkConfig& cfg) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    const std::string text = serialize_mnk_config(cfg);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.flush();
    return out.good();
}

inline bool save_config_file(const std::filesystem::path& path, const MnkConfig& cfg) {
    return save_mnk_config(path, cfg);
}

} // namespace vise_mnk

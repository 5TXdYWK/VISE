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

struct MnkConfig {
    bool enabled = true;
    bool mouse_look_on_start = false;
    float sensitivity = 1.0f;
    float aim_sensitivity = 0.65f;
    bool invert_y = false;
    float deadzone_comp = 0.12f;
    float walk_scale = 0.45f;
    bool mouse_wheel_enabled = true;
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
    const float result = static_cast<float>(value);
    if (!std::isfinite(result)) {
        return fallback;
    }
    return std::clamp(result, min_val, max_val);
}

} // namespace detail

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
            cfg.sensitivity = detail::parse_float(val, cfg.sensitivity, 0.1f, 5.0f);
        } else if (key == "aim_sensitivity") {
            cfg.aim_sensitivity = detail::parse_float(val, cfg.aim_sensitivity, 0.1f, 2.0f);
        } else if (key == "invert_y") {
            cfg.invert_y = detail::parse_bool(val, cfg.invert_y);
        } else if (key == "deadzone_comp") {
            cfg.deadzone_comp = detail::parse_float(val, cfg.deadzone_comp, 0.0f, 0.35f);
        } else if (key == "walk_scale") {
            cfg.walk_scale = detail::parse_float(val, cfg.walk_scale, 0.2f, 0.8f);
        } else if (key == "mouse_wheel_enabled") {
            cfg.mouse_wheel_enabled = detail::parse_bool(val, cfg.mouse_wheel_enabled);
        }
    }
    return cfg;
}

inline std::string serialize_config_text(const MnkConfig& cfg) {
    char buf[512]{};
    std::snprintf(
        buf,
        sizeof(buf),
        "# VISE Universal PC Mouse & Keyboard Plugin (vise-mnk.asi)\n"
        "[vise-mnk]\n"
        "enabled = %d\n"
        "mouse_look_on_start = %d\n"
        "sensitivity = %.2f\n"
        "aim_sensitivity = %.2f\n"
        "invert_y = %d\n"
        "deadzone_comp = %.2f\n"
        "walk_scale = %.2f\n"
        "mouse_wheel_enabled = %d\n",
        cfg.enabled ? 1 : 0,
        cfg.mouse_look_on_start ? 1 : 0,
        static_cast<double>(std::clamp(cfg.sensitivity, 0.1f, 5.0f)),
        static_cast<double>(std::clamp(cfg.aim_sensitivity, 0.1f, 2.0f)),
        cfg.invert_y ? 1 : 0,
        static_cast<double>(std::clamp(cfg.deadzone_comp, 0.0f, 0.35f)),
        static_cast<double>(std::clamp(cfg.walk_scale, 0.2f, 0.8f)),
        cfg.mouse_wheel_enabled ? 1 : 0);
    return std::string(buf);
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

inline bool save_config_file(const std::filesystem::path& path, const MnkConfig& cfg) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    const std::string text = serialize_config_text(cfg);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return out.good();
}

} // namespace vise_mnk

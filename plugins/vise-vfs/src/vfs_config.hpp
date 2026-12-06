#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace vise_vfs {

struct VfsConfig {
    bool enabled = true;
    bool enable_stream_overrides = true;
    bool log_redirects = false;
    bool log_first_hits = true;
    bool allow_rpf_overrides = true;
    std::string mods_dir = "mods";
    std::string stream_dir = "mods/stream";
    std::size_t max_files = 65536u;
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

inline std::size_t parse_size(std::string_view raw, std::size_t fallback,
                              std::size_t min_val, std::size_t max_val) noexcept {
    const std::string_view trimmed = trim_ascii(raw);
    if (trimmed.empty()) {
        return fallback;
    }
    std::size_t acc = 0u;
    for (const char ch : trimmed) {
        if (ch < '0' || ch > '9') {
            return fallback;
        }
        const std::size_t digit = static_cast<std::size_t>(ch - '0');
        if (acc > (max_val - digit) / 10u) {
            return max_val;
        }
        acc = acc * 10u + digit;
    }
    return std::clamp(acc, min_val, max_val);
}

} // namespace detail

inline VfsConfig parse_config_text(std::string_view text) {
    VfsConfig cfg{};
    std::size_t pos = 0u;
    while (pos < text.size()) {
        std::size_t eol = text.find('\n', pos);
        if (eol == std::string_view::npos) {
            eol = text.size();
        }
        std::string_view line = text.substr(pos, eol - pos);
        pos = (eol < text.size()) ? (eol + 1u) : text.size();

        // Strip inline comments (# or ;)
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
        } else if (key == "enable_stream_overrides") {
            cfg.enable_stream_overrides = detail::parse_bool(val, cfg.enable_stream_overrides);
        } else if (key == "log_redirects") {
            cfg.log_redirects = detail::parse_bool(val, cfg.log_redirects);
        } else if (key == "log_first_hits") {
            cfg.log_first_hits = detail::parse_bool(val, cfg.log_first_hits);
        } else if (key == "allow_rpf_overrides") {
            cfg.allow_rpf_overrides = detail::parse_bool(val, cfg.allow_rpf_overrides);
        } else if (key == "mods_dir" && !val.empty()) {
            // Strip optional surrounding quotes
            std::string_view cleaned = val;
            if (cleaned.size() >= 2u &&
                ((cleaned.front() == '"' && cleaned.back() == '"') ||
                 (cleaned.front() == '\'' && cleaned.back() == '\''))) {
                cleaned = cleaned.substr(1u, cleaned.size() - 2u);
            }
            if (!cleaned.empty()) {
                cfg.mods_dir.assign(cleaned);
            }
        } else if (key == "stream_dir" && !val.empty()) {
            // Strip optional surrounding quotes
            std::string_view cleaned = val;
            if (cleaned.size() >= 2u &&
                ((cleaned.front() == '"' && cleaned.back() == '"') ||
                 (cleaned.front() == '\'' && cleaned.back() == '\''))) {
                cleaned = cleaned.substr(1u, cleaned.size() - 2u);
            }
            if (!cleaned.empty()) {
                cfg.stream_dir.assign(cleaned);
            }
        } else if (key == "max_files") {
            cfg.max_files = detail::parse_size(val, cfg.max_files, 16u, 524288u);
        }
    }
    return cfg;
}

inline VfsConfig load_config_file(const std::filesystem::path& path, bool* out_found = nullptr) {
    if (out_found != nullptr) {
        *out_found = false;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        return VfsConfig{};
    }
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        return VfsConfig{};
    }
    std::string content(
        (std::istreambuf_iterator<char>(in)),
        std::istreambuf_iterator<char>());
    if (out_found != nullptr) {
        *out_found = true;
    }
    return parse_config_text(content);
}

} // namespace vise_vfs

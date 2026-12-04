#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vise::core {

struct PeIdentity {
    uint16_t machine = 0;
    uint32_t image_size = 0;
    uint32_t coff_timestamp = 0;
    std::string sha256;
};

struct ScriptTickHook {
    uint32_t rva = 0;
    std::vector<uint8_t> prologue;
    uint32_t patch_len = 0;
};

struct Profile {
    std::string schema;
    std::string build;
    std::string executable;
    std::string sha256;
    uint32_t pe_image_size = 0;
    uint32_t coff_timestamp = 0;
    bool identity_verified = false;
    bool integration_verified = false;
    std::optional<std::string> adapter;
    std::vector<std::string> approved_runner_builds;
    std::vector<std::string> capabilities;
    std::string notes;
    std::optional<ScriptTickHook> script_tick;
};

enum class ProfileError {
    none,
    io_error,
    json_syntax,
    invalid_schema,
    missing_field,
    invalid_field,
    unknown_field,
};

struct ProfileParseResult {
    ProfileError error = ProfileError::none;
    Profile profile{};
    std::string message;
};

ProfileParseResult parse_profile_json(std::string_view json_text);
ProfileParseResult load_profile_file(const std::filesystem::path& path);

std::optional<PeIdentity> inspect_pe_header(std::span<const std::byte> image_bytes) noexcept;

enum class ProfileMatchStatus {
    matched,
    image_size_mismatch,
    timestamp_mismatch,
    sha256_mismatch,
};

struct ProfileMatchResult {
    ProfileMatchStatus status = ProfileMatchStatus::matched;
    bool integration_verified = false;
    std::string message;
};

ProfileMatchResult match_profile(const Profile& profile, const PeIdentity& identity);

} // namespace vise::core

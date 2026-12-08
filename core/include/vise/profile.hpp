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

// A game function, called on the script thread, that returns the running
// script's resource container, or null when that script has none. Natives
// such as ITEMSETS::CREATE_ITEMSET dereference that container, so when the
// profile names this function the live tick waits for a script that has one.
// The prologue bytes are checked before the function is ever called.
struct ScriptContextProbe {
    uint32_t rva = 0;
    std::vector<uint8_t> prologue;
};

// A native handler to watch: VISE hooks it (vise::core::NearHook) and writes
// each call's arguments, and the memory they point to, to vise.log. For
// reverse engineering only; the call itself is not changed. `prologue` pins the
// handler's first bytes (8 to 64 of them, and at least move_len); the first
// `move_len` (5 to 16) must be whole instructions with no RIP-relative operand.
// `name` is 1 to 128 bytes.
struct NativeWatchHook {
    std::string name;
    uint32_t rva = 0;
    std::vector<uint8_t> prologue;
    uint32_t move_len = 0;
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
    std::optional<ScriptContextProbe> script_context;
    std::vector<NativeWatchHook> native_watch;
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

bool is_profile_schema_filename(const std::filesystem::path& path);
bool is_native_map_filename(const std::filesystem::path& path);
bool is_json_schema_document(std::string_view json_text) noexcept;

struct LoadedProfileEntry {
    std::filesystem::path path;
    Profile profile{};
};

struct ProfileLoadFailure {
    std::filesystem::path path;
    ProfileError error = ProfileError::none;
    std::string message;
};

struct ProfileDirectoryLoadResult {
    bool directory_available = false;
    std::vector<LoadedProfileEntry> profiles;
    std::vector<std::filesystem::path> native_map_paths;
    std::vector<std::filesystem::path> skipped_schema_paths;
    std::vector<ProfileLoadFailure> failures;
};

ProfileDirectoryLoadResult load_profiles_from_directory(const std::filesystem::path& profiles_dir);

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

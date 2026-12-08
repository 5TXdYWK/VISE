#include <vise/profile.hpp>

#include "profile_fixture_config.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using vise::core::PeIdentity;
using vise::core::Profile;
using vise::core::ProfileError;
using vise::core::ProfileMatchStatus;
using vise::core::inspect_pe_header;
using vise::core::load_profile_file;
using vise::core::match_profile;
using vise::core::parse_profile_json;

#define CHECK(...)                                                                \
    do {                                                                          \
        if (!(__VA_ARGS__)) {                                                     \
            std::fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #__VA_ARGS__); \
            return false;                                                         \
        }                                                                         \
    } while (false)

void write_le16(std::vector<std::byte>& buffer, std::size_t offset, uint16_t value)
{
    buffer[offset] = static_cast<std::byte>(value & 0xFFu);
    buffer[offset + 1u] = static_cast<std::byte>((value >> 8u) & 0xFFu);
}

void write_le32(std::vector<std::byte>& buffer, std::size_t offset, uint32_t value)
{
    buffer[offset] = static_cast<std::byte>(value & 0xFFu);
    buffer[offset + 1u] = static_cast<std::byte>((value >> 8u) & 0xFFu);
    buffer[offset + 2u] = static_cast<std::byte>((value >> 16u) & 0xFFu);
    buffer[offset + 3u] = static_cast<std::byte>((value >> 24u) & 0xFFu);
}

std::vector<std::byte> make_synthetic_pe(uint16_t machine, uint16_t optional_magic,
                                         uint32_t coff_timestamp, uint32_t size_of_image,
                                         uint32_t pe_offset = 0x80u,
                                         uint16_t optional_header_size = 240u)
{
    const std::size_t total_size =
        static_cast<std::size_t>(pe_offset) + 4u + 20u + static_cast<std::size_t>(optional_header_size);
    std::vector<std::byte> bytes(total_size, std::byte{0});

    // DOS header magic "MZ" and e_lfanew at 0x3C.
    bytes[0] = static_cast<std::byte>('M');
    bytes[1] = static_cast<std::byte>('Z');
    write_le32(bytes, 0x3Cu, pe_offset);

    // PE signature "PE\0\0".
    bytes[pe_offset] = static_cast<std::byte>('P');
    bytes[pe_offset + 1u] = static_cast<std::byte>('E');
    bytes[pe_offset + 2u] = std::byte{0};
    bytes[pe_offset + 3u] = std::byte{0};

    // COFF header.
    const std::size_t coff_offset = static_cast<std::size_t>(pe_offset) + 4u;
    write_le16(bytes, coff_offset + 0u, machine);
    write_le32(bytes, coff_offset + 4u, coff_timestamp);
    write_le16(bytes, coff_offset + 16u, optional_header_size);

    // Optional header.
    const std::size_t optional_offset = coff_offset + 20u;
    write_le16(bytes, optional_offset + 0u, optional_magic);
    if (optional_header_size >= 60u)
        write_le32(bytes, optional_offset + 56u, size_of_image);

    return bytes;
}

bool test_load_sample_profile()
{
    const auto path = std::filesystem::path(sample_profile_path);
    const auto loaded = load_profile_file(path);
    CHECK(loaded.error == ProfileError::none);
    CHECK(loaded.message.empty());

    const Profile& p = loaded.profile;
    CHECK(p.schema == "vise.profile.v1");
    CHECK(p.build == "1.0.2.1");
    CHECK(p.executable == "game_scarlett_master.exe");
    CHECK(p.sha256 == "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993");
    CHECK(p.pe_image_size == 184995840u);
    CHECK(p.coff_timestamp == 0x6AF783D4u);
    CHECK(p.identity_verified);
    CHECK(!p.integration_verified);
    CHECK(!p.adapter.has_value());
    CHECK(p.approved_runner_builds.empty());
    CHECK(p.capabilities.empty());
    CHECK(p.notes.empty());
    CHECK(p.script_tick.has_value());
    CHECK(p.script_tick->rva == 0x03DE2550u);
    CHECK(p.script_tick->patch_len == 19u);
    const std::vector<uint8_t> expected_prologue = {
        0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u, 0x56u, 0x57u,
        0x55u, 0x53u, 0x48u, 0x81u, 0xECu, 0xD8u, 0x04u, 0x00u, 0x00u,
    };
    CHECK(p.script_tick->prologue == expected_prologue);
    CHECK(p.script_context.has_value());
    CHECK(p.script_context->rva == 0x00A54D90u);
    CHECK(p.script_context->prologue.size() == 37u);
    CHECK(p.script_context->prologue.front() == 0x56u);
    CHECK(p.script_context->prologue.back() == 0x00u);
    CHECK(p.native_watch.empty());

    const auto missing = load_profile_file(path.parent_path() / "does-not-exist-profile.json");
    CHECK(missing.error == ProfileError::io_error);
    CHECK(!missing.message.empty());

    const auto directory = load_profile_file(path.parent_path());
    CHECK(directory.error == ProfileError::io_error);
    return true;
}

bool test_parse_full_optional_fields()
{
    constexpr std::string_view full_json = R"json({
        "schema": "vise.profile.v1",
        "build": "2.0.0.0",
        "executable": "game_test.exe",
        "sha256": "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
        "pe_image_size": 4096,
        "coff_timestamp": "0x0000123a",
        "validation": {
            "identity": "unverified",
            "integration": "verified"
        },
        "host": {
            "adapter": "offline-adapter",
            "approved_runner_builds": ["runner-1", "runner-2"]
        },
        "capabilities": ["script_tick", "overlay"],
        "notes": "line1\n\"quoted\" \u0041"
    })json";

    const auto parsed = parse_profile_json(full_json);
    CHECK(parsed.error == ProfileError::none);
    CHECK(parsed.profile.build == "2.0.0.0");
    CHECK(parsed.profile.executable == "game_test.exe");
    CHECK(parsed.profile.pe_image_size == 4096u);
    CHECK(parsed.profile.coff_timestamp == 0x123Au);
    CHECK(!parsed.profile.identity_verified);
    CHECK(parsed.profile.integration_verified);
    CHECK(parsed.profile.adapter.has_value());
    CHECK(*parsed.profile.adapter == "offline-adapter");
    CHECK(parsed.profile.approved_runner_builds.size() == 2u);
    CHECK(parsed.profile.approved_runner_builds[0] == "runner-1");
    CHECK(parsed.profile.approved_runner_builds[1] == "runner-2");
    CHECK(parsed.profile.capabilities.size() == 2u);
    CHECK(parsed.profile.capabilities[0] == "script_tick");
    CHECK(parsed.profile.capabilities[1] == "overlay");
    CHECK(parsed.profile.notes == "line1\n\"quoted\" A");
    CHECK(!parsed.profile.script_tick.has_value());

    // Empty hooks object is also valid and leaves script_tick unset.
    constexpr std::string_view empty_hooks_json = R"json({
        "schema": "vise.profile.v1",
        "build": "2.0.0.1",
        "executable": "game_test.exe",
        "sha256": "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
        "pe_image_size": 4096,
        "coff_timestamp": "0x0000123a",
        "validation": {"identity": "unverified", "integration": "not_verified"},
        "host": {"adapter": null, "approved_runner_builds": []},
        "capabilities": [],
        "hooks": {}
    })json";
    const auto empty_hooks = parse_profile_json(empty_hooks_json);
    CHECK(empty_hooks.error == ProfileError::none);
    CHECK(!empty_hooks.profile.script_tick.has_value());
    CHECK(!empty_hooks.profile.script_context.has_value());

    // hooks.script_context: rva plus 8 to 64 bytes of code to check.
    const auto with_context = [](std::string_view context_json) {
        std::string json = R"json({
            "schema": "vise.profile.v1",
            "build": "2.0.0.2",
            "executable": "game_test.exe",
            "sha256": "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
            "pe_image_size": 4096,
            "coff_timestamp": "0x0000123a",
            "validation": {"identity": "unverified", "integration": "not_verified"},
            "host": {"adapter": null, "approved_runner_builds": []},
            "capabilities": [],
            "hooks": {"script_context": )json";
        json += context_json;
        json += "}}";
        return parse_profile_json(json);
    };
    const auto context = with_context(R"({"rva": "0x00A54D90", "prologue": "56 48 83 EC 30 48 8D 74"})");
    CHECK(context.error == ProfileError::none);
    CHECK(context.profile.script_context.has_value());
    CHECK(context.profile.script_context->rva == 0x00A54D90u);
    CHECK(context.profile.script_context->prologue.size() == 8u);
    CHECK(context.profile.script_context->prologue[0] == 0x56u);
    CHECK(context.profile.script_context->prologue[7] == 0x74u);
    CHECK(!context.profile.script_tick.has_value());
    CHECK(with_context(R"({"rva": "0x10", "prologue": "56 48 83"})").error ==
          ProfileError::invalid_field);
    std::string max_prologue = "90";
    for (int i = 1; i < 64; ++i)
        max_prologue += " 90";
    CHECK(with_context(R"({"rva": "0x10", "prologue": ")" + max_prologue + R"("})").error ==
          ProfileError::none);
    CHECK(with_context(R"({"rva": "0x10", "prologue": ")" + max_prologue + R"( 90"})").error ==
          ProfileError::invalid_field);
    CHECK(with_context(R"({"rva": 0, "prologue": "56 48 83 EC 30 48 8D 74"})").error ==
          ProfileError::invalid_field);
    CHECK(with_context(R"({"prologue": "56 48 83 EC 30 48 8D 74"})").error ==
          ProfileError::missing_field);
    CHECK(with_context(R"({"rva": "0x10"})").error == ProfileError::missing_field);
    CHECK(with_context(R"({"rva": "0x10", "prologue": "56 48 83 EC 30 48 8D 74", "x": 1})").error ==
          ProfileError::unknown_field);
    CHECK(with_context(R"("0x10")").error == ProfileError::invalid_field);

    // hooks.native_watch: name, rva, 8-64 prologue bytes, move_len 5-16.
    CHECK(empty_hooks.profile.native_watch.empty());
    const auto with_watch = [](std::string_view watch_json) {
        std::string json = R"json({
            "schema": "vise.profile.v1",
            "build": "2.0.0.3",
            "executable": "game_test.exe",
            "sha256": "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
            "pe_image_size": 4096,
            "coff_timestamp": "0x0000123a",
            "validation": {"identity": "unverified", "integration": "not_verified"},
            "host": {"adapter": null, "approved_runner_builds": []},
            "capabilities": [],
            "hooks": {"native_watch": )json";
        json += watch_json;
        json += "}}";
        return parse_profile_json(json);
    };
    const auto watch = with_watch(
        R"([{"name": "HUD::A", "rva": "0x044C1670", "prologue": "56 48 83 EC 30 83 79 10 00", "move_len": 5},
            {"name": "HUD::B", "rva": 4096, "prologue": "56 48 83 EC 30 83 79 10", "move_len": 8}])");
    CHECK(watch.error == ProfileError::none);
    CHECK(watch.profile.native_watch.size() == 2u);
    CHECK(watch.profile.native_watch[0].name == "HUD::A");
    CHECK(watch.profile.native_watch[0].rva == 0x044C1670u);
    CHECK(watch.profile.native_watch[0].prologue.size() == 9u);
    CHECK(watch.profile.native_watch[0].prologue[8] == 0x00u);
    CHECK(watch.profile.native_watch[0].move_len == 5u);
    CHECK(watch.profile.native_watch[1].rva == 4096u);
    CHECK(watch.profile.native_watch[1].move_len == 8u);
    CHECK(!watch.profile.script_tick.has_value());
    CHECK(with_watch("[]").error == ProfileError::none);

    const std::string_view good_bytes = "56 48 83 EC 30 83 79 10";
    const auto one = [&](std::string_view fields) {
        return with_watch("[{" + std::string(fields) + "}]").error;
    };
    const std::string b = "\"prologue\": \"" + std::string(good_bytes) + "\"";
    CHECK(one(R"("name": "N", "rva": "0x10", "move_len": 4, )" + b) == ProfileError::invalid_field);
    CHECK(one(R"("name": "N", "rva": "0x10", "move_len": 17, )" + b) == ProfileError::invalid_field);
    CHECK(one(R"("name": "N", "rva": "0x10", "move_len": 9, )" + b) == ProfileError::invalid_field);
    CHECK(one(R"("name": "N", "rva": "0x10", "move_len": 5, "prologue": "56 48 83 EC 30")") ==
          ProfileError::invalid_field);
    CHECK(one(R"("name": "", "rva": "0x10", "move_len": 5, )" + b) == ProfileError::invalid_field);
    // Names are 1 to 128 bytes, and the error says so.
    const std::string name_128(128u, 'N');
    CHECK(one("\"name\": \"" + name_128 + "\", \"rva\": \"0x10\", \"move_len\": 5, " + b) ==
          ProfileError::none);
    const auto long_name =
        with_watch("[{\"name\": \"" + name_128 + "N\", \"rva\": \"0x10\", \"move_len\": 5, " + b + "}]");
    CHECK(long_name.error == ProfileError::invalid_field);
    CHECK(long_name.message.find("1 to 128 bytes") != std::string::npos);
    CHECK(one(R"("name": "N", "rva": 0, "move_len": 5, )" + b) == ProfileError::invalid_field);
    CHECK(one(R"("name": "N", "rva": "0x10", "move_len": "5", )" + b) == ProfileError::invalid_field);
    CHECK(one(R"("rva": "0x10", "move_len": 5, )" + b) == ProfileError::missing_field);
    CHECK(one(R"("name": "N", "rva": "0x10", )" + b) == ProfileError::missing_field);
    CHECK(one(R"("name": "N", "rva": "0x10", "move_len": 5, "x": 1, )" + b) ==
          ProfileError::unknown_field);
    CHECK(with_watch(R"({"name": "N"})").error == ProfileError::invalid_field);
    CHECK(with_watch(R"(["N"])").error == ProfileError::invalid_field);
    CHECK(with_watch(R"([{"name": "A", "rva": "0x10", "move_len": 5, "prologue": "56 48 83 EC 30 83 79 10"},
                         {"name": "B", "rva": 16, "move_len": 5, "prologue": "56 48 83 EC 30 83 79 10"}])")
              .error == ProfileError::invalid_field);
    return true;
}

bool test_reject_invalid_profiles()
{
    // Bad JSON syntax.
    CHECK(parse_profile_json("").error == ProfileError::json_syntax);
    CHECK(parse_profile_json("   \n\t  ").error == ProfileError::json_syntax);
    CHECK(parse_profile_json("{").error == ProfileError::json_syntax);
    CHECK(parse_profile_json("{\"schema\": \"vise.profile.v1\",}").error ==
          ProfileError::json_syntax);
    CHECK(parse_profile_json("{} trailing").error == ProfileError::json_syntax);
    CHECK(parse_profile_json("{\"a\": 1, \"a\": 2}").error == ProfileError::json_syntax);

    {
        std::string deep;
        for (int i = 0; i < 40; ++i)
            deep.push_back('[');
        for (int i = 0; i < 40; ++i)
            deep.push_back(']');
        CHECK(parse_profile_json(deep).error == ProfileError::json_syntax);
    }

    // Wrong schema / non-object root.
    CHECK(parse_profile_json("[]").error == ProfileError::invalid_schema);
    CHECK(parse_profile_json(R"json({
        "schema": "vise.profile.v2",
        "build": "1.0.2.1",
        "executable": "game.exe",
        "sha256": "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993",
        "pe_image_size": 100,
        "coff_timestamp": "0x1",
        "validation": {"identity": "unverified", "integration": "not_verified"},
        "host": {"adapter": null, "approved_runner_builds": []},
        "capabilities": []
    })json").error == ProfileError::invalid_schema);

    // Unknown top-level and nested fields.
    CHECK(parse_profile_json(R"json({
        "schema": "vise.profile.v1",
        "build": "1.0.2.1",
        "executable": "game.exe",
        "sha256": "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993",
        "pe_image_size": 100,
        "coff_timestamp": "0x1",
        "validation": {"identity": "unverified", "integration": "not_verified"},
        "host": {"adapter": null, "approved_runner_builds": []},
        "capabilities": [],
        "extra_field": true
    })json").error == ProfileError::unknown_field);

    CHECK(parse_profile_json(R"json({
        "schema": "vise.profile.v1",
        "build": "1.0.2.1",
        "executable": "game.exe",
        "sha256": "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993",
        "pe_image_size": 100,
        "coff_timestamp": "0x1",
        "validation": {"identity": "unverified", "integration": "not_verified", "extra": 1},
        "host": {"adapter": null, "approved_runner_builds": []},
        "capabilities": []
    })json").error == ProfileError::unknown_field);

    CHECK(parse_profile_json(R"json({
        "schema": "vise.profile.v1",
        "build": "1.0.2.1",
        "executable": "game.exe",
        "sha256": "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993",
        "pe_image_size": 100,
        "coff_timestamp": "0x1",
        "validation": {"identity": "unverified", "integration": "not_verified"},
        "host": {"adapter": null, "approved_runner_builds": [], "extra": "x"},
        "capabilities": []
    })json").error == ProfileError::unknown_field);

    // Missing required fields.
    CHECK(parse_profile_json(R"json({
        "schema": "vise.profile.v1",
        "executable": "game.exe",
        "sha256": "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993",
        "pe_image_size": 100,
        "coff_timestamp": "0x1",
        "validation": {"identity": "unverified", "integration": "not_verified"},
        "host": {"adapter": null, "approved_runner_builds": []},
        "capabilities": []
    })json").error == ProfileError::missing_field);

    CHECK(parse_profile_json(R"json({
        "schema": "vise.profile.v1",
        "build": "1.0.2.1",
        "executable": "game.exe",
        "sha256": "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993",
        "pe_image_size": 100,
        "coff_timestamp": "0x1",
        "validation": {"identity": "unverified"},
        "host": {"adapter": null, "approved_runner_builds": []},
        "capabilities": []
    })json").error == ProfileError::missing_field);

    // Bad sha256 (wrong length and uppercase hex).
    CHECK(parse_profile_json(R"json({
        "schema": "vise.profile.v1",
        "build": "1.0.2.1",
        "executable": "game.exe",
        "sha256": "e95020b2",
        "pe_image_size": 100,
        "coff_timestamp": "0x1",
        "validation": {"identity": "unverified", "integration": "not_verified"},
        "host": {"adapter": null, "approved_runner_builds": []},
        "capabilities": []
    })json").error == ProfileError::invalid_field);

    CHECK(parse_profile_json(R"json({
        "schema": "vise.profile.v1",
        "build": "1.0.2.1",
        "executable": "game.exe",
        "sha256": "E95020B2FA4A721DB3DF59FDECF75621730AC559D8835252F6C3B658D5A08993",
        "pe_image_size": 100,
        "coff_timestamp": "0x1",
        "validation": {"identity": "unverified", "integration": "not_verified"},
        "host": {"adapter": null, "approved_runner_builds": []},
        "capabilities": []
    })json").error == ProfileError::invalid_field);

    // Bad pe_image_size (zero, negative, float, overflow).
    CHECK(parse_profile_json(R"json({
        "schema": "vise.profile.v1",
        "build": "1.0.2.1",
        "executable": "game.exe",
        "sha256": "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993",
        "pe_image_size": 0,
        "coff_timestamp": "0x1",
        "validation": {"identity": "unverified", "integration": "not_verified"},
        "host": {"adapter": null, "approved_runner_builds": []},
        "capabilities": []
    })json").error == ProfileError::invalid_field);

    CHECK(parse_profile_json(R"json({
        "schema": "vise.profile.v1",
        "build": "1.0.2.1",
        "executable": "game.exe",
        "sha256": "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993",
        "pe_image_size": 12.5,
        "coff_timestamp": "0x1",
        "validation": {"identity": "unverified", "integration": "not_verified"},
        "host": {"adapter": null, "approved_runner_builds": []},
        "capabilities": []
    })json").error == ProfileError::invalid_field);

    // Bad coff_timestamp (missing prefix, non-hex, uppercase prefix, 32-bit overflow).
    for (std::string_view bad_ts : {"6AF783D4", "0X6AF783D4", "0x", "0xZZZZ", "0x100000000"}) {
        const std::string doc =
            "{\"schema\":\"vise.profile.v1\",\"build\":\"1.0.2.1\",\"executable\":\"game.exe\","
            "\"sha256\":\"e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993\","
            "\"pe_image_size\":100,\"coff_timestamp\":\"" +
            std::string(bad_ts) +
            "\",\"validation\":{\"identity\":\"unverified\",\"integration\":\"not_verified\"},"
            "\"host\":{\"adapter\":null,\"approved_runner_builds\":[]},\"capabilities\":[]}";
        CHECK(parse_profile_json(doc).error == ProfileError::invalid_field);
    }

    // Duplicate capabilities and empty capability.
    CHECK(parse_profile_json(R"json({
        "schema": "vise.profile.v1",
        "build": "1.0.2.1",
        "executable": "game.exe",
        "sha256": "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993",
        "pe_image_size": 100,
        "coff_timestamp": "0x6AF783D4",
        "validation": {"identity": "unverified", "integration": "not_verified"},
        "host": {"adapter": null, "approved_runner_builds": []},
        "capabilities": ["script_tick", "overlay", "script_tick"]
    })json").error == ProfileError::invalid_field);

    CHECK(parse_profile_json(R"json({
        "schema": "vise.profile.v1",
        "build": "1.0.2.1",
        "executable": "game.exe",
        "sha256": "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993",
        "pe_image_size": 100,
        "coff_timestamp": "0x6AF783D4",
        "validation": {"identity": "unverified", "integration": "not_verified"},
        "host": {"adapter": null, "approved_runner_builds": []},
        "capabilities": [""]
    })json").error == ProfileError::invalid_field);

    // Invalid validation enums.
    CHECK(parse_profile_json(R"json({
        "schema": "vise.profile.v1",
        "build": "1.0.2.1",
        "executable": "game.exe",
        "sha256": "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993",
        "pe_image_size": 100,
        "coff_timestamp": "0x6AF783D4",
        "validation": {"identity": "verified", "integration": "not_verified"},
        "host": {"adapter": null, "approved_runner_builds": []},
        "capabilities": []
    })json").error == ProfileError::invalid_field);

    CHECK(parse_profile_json(R"json({
        "schema": "vise.profile.v1",
        "build": "1.0.2.1",
        "executable": "game.exe",
        "sha256": "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993",
        "pe_image_size": 100,
        "coff_timestamp": "0x6AF783D4",
        "validation": {"identity": "local_file_verified", "integration": "unknown"},
        "host": {"adapter": null, "approved_runner_builds": []},
        "capabilities": []
    })json").error == ProfileError::invalid_field);

    // Invalid hooks / script_tick configurations.
    const auto with_hooks = [](std::string_view hooks_json) {
        return std::string(
                   "{\"schema\":\"vise.profile.v1\",\"build\":\"1.0.2.1\",\"executable\":\"game.exe\","
                   "\"sha256\":\"e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993\","
                   "\"pe_image_size\":100,\"coff_timestamp\":\"0x6AF783D4\","
                   "\"validation\":{\"identity\":\"unverified\",\"integration\":\"not_verified\"},"
                   "\"host\":{\"adapter\":null,\"approved_runner_builds\":[]},\"capabilities\":[],"
                   "\"hooks\":") +
               std::string(hooks_json) + "}";
    };

    // hooks non-object / unknown hook key / unknown script_tick field.
    CHECK(parse_profile_json(with_hooks("[]")).error == ProfileError::invalid_field);
    CHECK(parse_profile_json(with_hooks("{\"other\":{}}")).error == ProfileError::unknown_field);
    CHECK(parse_profile_json(with_hooks("{\"script_tick\":123}")).error ==
          ProfileError::invalid_field);
    CHECK(parse_profile_json(with_hooks(
                                 "{\"script_tick\":{\"rva\":\"0x10\",\"prologue\":\"90 90 90 90 90 90 90 90 90 90 90 90 90 90\",\"patch_len\":14,\"extra\":1}}"))
              .error == ProfileError::unknown_field);

    // Missing required fields in script_tick.
    CHECK(parse_profile_json(with_hooks(
                                 "{\"script_tick\":{\"prologue\":\"90 90 90 90 90 90 90 90 90 90 90 90 90 90\",\"patch_len\":14}}"))
              .error == ProfileError::missing_field);
    CHECK(parse_profile_json(with_hooks(
                                 "{\"script_tick\":{\"rva\":\"0x10\",\"patch_len\":14}}"))
              .error == ProfileError::missing_field);
    CHECK(parse_profile_json(with_hooks(
                                 "{\"script_tick\":{\"rva\":\"0x10\",\"prologue\":\"90 90 90 90 90 90 90 90 90 90 90 90 90 90\"}}"))
              .error == ProfileError::missing_field);

    // patch_len too short (< 14) and too long (> 64).
    CHECK(parse_profile_json(with_hooks(
                                 "{\"script_tick\":{\"rva\":\"0x10\",\"prologue\":\"90 90 90 90 90 90 90 90 90 90 90 90 90\",\"patch_len\":13}}"))
              .error == ProfileError::invalid_field);
    CHECK(parse_profile_json(with_hooks(
                                 "{\"script_tick\":{\"rva\":\"0x10\",\"prologue\":\"90 90 90 90 90 90 90 90 90 90 90 90 90 90\",\"patch_len\":65}}"))
              .error == ProfileError::invalid_field);

    // Prologue size mismatch vs patch_len.
    CHECK(parse_profile_json(with_hooks(
                                 "{\"script_tick\":{\"rva\":\"0x10\",\"prologue\":\"90 90 90 90 90 90 90 90 90 90 90 90 90 90\",\"patch_len\":15}}"))
              .error == ProfileError::invalid_field);

    // Invalid prologue tokens (wildcards, bad hex, odd length).
    CHECK(parse_profile_json(with_hooks(
                                 "{\"script_tick\":{\"rva\":\"0x10\",\"prologue\":\"?? 90 90 90 90 90 90 90 90 90 90 90 90 90\",\"patch_len\":14}}"))
              .error == ProfileError::invalid_field);
    CHECK(parse_profile_json(with_hooks(
                                 "{\"script_tick\":{\"rva\":\"0x10\",\"prologue\":\"ZZ 90 90 90 90 90 90 90 90 90 90 90 90 90\",\"patch_len\":14}}"))
              .error == ProfileError::invalid_field);

    // Zero or invalid rva.
    CHECK(parse_profile_json(with_hooks(
                                 "{\"script_tick\":{\"rva\":\"0x0\",\"prologue\":\"90 90 90 90 90 90 90 90 90 90 90 90 90 90\",\"patch_len\":14}}"))
              .error == ProfileError::invalid_field);
    CHECK(parse_profile_json(with_hooks(
                                 "{\"script_tick\":{\"rva\":0,\"prologue\":\"90 90 90 90 90 90 90 90 90 90 90 90 90 90\",\"patch_len\":14}}"))
              .error == ProfileError::invalid_field);
    CHECK(parse_profile_json(with_hooks(
                                 "{\"script_tick\":{\"rva\":\"0x100000000\",\"prologue\":\"90 90 90 90 90 90 90 90 90 90 90 90 90 90\",\"patch_len\":14}}"))
              .error == ProfileError::invalid_field);

    return true;
}

bool test_inspect_pe_header()
{
    // Valid synthetic PE32+ matching profiles/1.0.2.1.json.
    {
        const auto pe = make_synthetic_pe(0x8664u, 0x020Bu, 0x6AF783D4u, 184995840u);
        const auto id = inspect_pe_header(pe);
        CHECK(id.has_value());
        CHECK(id->machine == 0x8664u);
        CHECK(id->image_size == 184995840u);
        CHECK(id->coff_timestamp == 0x6AF783D4u);
        CHECK(id->sha256.empty());
    }

    // Valid synthetic PE32.
    {
        const auto pe32 = make_synthetic_pe(0x014Cu, 0x010Bu, 0x11223344u, 0x00100000u, 0x40u, 224u);
        const auto id = inspect_pe_header(pe32);
        CHECK(id.has_value());
        CHECK(id->machine == 0x014Cu);
        CHECK(id->image_size == 0x00100000u);
        CHECK(id->coff_timestamp == 0x11223344u);
    }

    // Reject empty and truncated buffers.
    CHECK(!inspect_pe_header(std::span<const std::byte>{}).has_value());
    {
        std::vector<std::byte> tiny(32u, std::byte{0});
        tiny[0] = static_cast<std::byte>('M');
        tiny[1] = static_cast<std::byte>('Z');
        CHECK(!inspect_pe_header(tiny).has_value());
    }

    // Reject bad DOS magic.
    {
        auto pe = make_synthetic_pe(0x8664u, 0x020Bu, 0x6AF783D4u, 184995840u);
        pe[0] = static_cast<std::byte>('Z');
        CHECK(!inspect_pe_header(pe).has_value());
    }

    // Reject bad e_lfanew (overlapping DOS header and out-of-bounds).
    {
        auto pe = make_synthetic_pe(0x8664u, 0x020Bu, 0x6AF783D4u, 184995840u);
        write_le32(pe, 0x3Cu, 0x20u);
        CHECK(!inspect_pe_header(pe).has_value());

        write_le32(pe, 0x3Cu, 0xFFFFFF00u);
        CHECK(!inspect_pe_header(pe).has_value());
    }

    // Reject bad PE signature.
    {
        auto pe = make_synthetic_pe(0x8664u, 0x020Bu, 0x6AF783D4u, 184995840u);
        pe[0x80u + 1u] = static_cast<std::byte>('X');
        CHECK(!inspect_pe_header(pe).has_value());
    }

    // Reject bad optional header magic.
    {
        auto pe = make_synthetic_pe(0x8664u, 0x0107u, 0x6AF783D4u, 184995840u);
        CHECK(!inspect_pe_header(pe).has_value());
    }

    // Reject optional header too small or truncated buffer.
    {
        const auto small_opt =
            make_synthetic_pe(0x8664u, 0x020Bu, 0x6AF783D4u, 184995840u, 0x80u, 40u);
        CHECK(!inspect_pe_header(small_opt).has_value());

        const auto full = make_synthetic_pe(0x8664u, 0x020Bu, 0x6AF783D4u, 184995840u);
        const std::span<const std::byte> truncated(full.data(), full.size() - 1u);
        CHECK(!inspect_pe_header(truncated).has_value());
    }

    return true;
}

bool test_match_profile()
{
    const auto loaded = load_profile_file(std::filesystem::path(sample_profile_path));
    CHECK(loaded.error == ProfileError::none);
    const Profile& profile = loaded.profile;

    const auto pe_bytes = make_synthetic_pe(0x8664u, 0x020Bu, 0x6AF783D4u, 184995840u);
    const auto inspected = inspect_pe_header(pe_bytes);
    CHECK(inspected.has_value());

    // Exact match without sha256.
    {
        const auto result = match_profile(profile, *inspected);
        CHECK(result.status == ProfileMatchStatus::matched);
        CHECK(!result.integration_verified);
        CHECK(!result.message.empty());
    }

    // Exact match with lowercase sha256.
    {
        PeIdentity with_hash = *inspected;
        with_hash.sha256 = "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993";
        const auto result = match_profile(profile, with_hash);
        CHECK(result.status == ProfileMatchStatus::matched);
        CHECK(!result.integration_verified);
    }

    // Exact match with uppercase sha256 (case-insensitive).
    {
        PeIdentity upper_hash = *inspected;
        upper_hash.sha256 = "E95020B2FA4A721DB3DF59FDECF75621730AC559D8835252F6C3B658D5A08993";
        const auto result = match_profile(profile, upper_hash);
        CHECK(result.status == ProfileMatchStatus::matched);
        CHECK(!result.integration_verified);
    }

    // Propagates integration_verified == true when profile is verified.
    {
        Profile verified_profile = profile;
        verified_profile.integration_verified = true;
        const auto result = match_profile(verified_profile, *inspected);
        CHECK(result.status == ProfileMatchStatus::matched);
        CHECK(result.integration_verified);
    }

    // Image size mismatch.
    {
        PeIdentity bad_size = *inspected;
        bad_size.image_size = 184995841u;
        const auto result = match_profile(profile, bad_size);
        CHECK(result.status == ProfileMatchStatus::image_size_mismatch);
        CHECK(!result.integration_verified);
        CHECK(!result.message.empty());
    }

    // Timestamp mismatch.
    {
        PeIdentity bad_ts = *inspected;
        bad_ts.coff_timestamp = 0x6AF783D5u;
        const auto result = match_profile(profile, bad_ts);
        CHECK(result.status == ProfileMatchStatus::timestamp_mismatch);
        CHECK(!result.integration_verified);
        CHECK(!result.message.empty());
    }

    // SHA-256 mismatch.
    {
        PeIdentity bad_hash = *inspected;
        bad_hash.sha256 = "0000000000000000000000000000000000000000000000000000000000000000";
        const auto result = match_profile(profile, bad_hash);
        CHECK(result.status == ProfileMatchStatus::sha256_mismatch);
        CHECK(!result.integration_verified);
        CHECK(!result.message.empty());
    }

    return true;
}

} // namespace

int main()
{
    if (!test_load_sample_profile())
        return 1;
    if (!test_parse_full_optional_fields())
        return 1;
    if (!test_reject_invalid_profiles())
        return 1;
    if (!test_inspect_pe_header())
        return 1;
    if (!test_match_profile())
        return 1;

    std::puts("VISE profile tests passed");
    return 0;
}

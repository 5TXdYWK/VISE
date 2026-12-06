#include "vfs_config.hpp"
#include "vfs_device_wrapper.hpp"
#include "vfs_index.hpp"

#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace {

int g_failures = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_failures;
    }
}

void test_path_normalization() {
    std::string key;

    check(vise_vfs::normalize_vfs_path("common:/data/handling.meta", key) &&
              key == "common:/data/handling.meta",
          "basic common:/ path");

    check(vise_vfs::normalize_vfs_path("COMMON:\\DATA\\Levels\\Americas\\dlclist.xml", key) &&
              key == "common:/data/levels/americas/dlclist.xml",
          "case-insensitive backslash normalization");

    check(vise_vfs::normalize_vfs_path("platform:///data//ui/./loose/map.xml", key) &&
              key == "platform:/data/ui/loose/map.xml",
          "repeated slash and dot segment normalization");

    check(vise_vfs::normalize_vfs_path("g:\\common.rpf", key) &&
              key == "g:/common.rpf",
          "game drive g:/ normalization");

    check(vise_vfs::normalize_vfs_path("dlc_custom_01:/x64/vehicles.rpf", key) &&
              key == "dlc_custom_01:/x64/vehicles.rpf",
          "custom dlc mount normalization");

    // Traversal & malformed rejections
    check(!vise_vfs::normalize_vfs_path("common:/data/../secret.xml", key),
          "reject .. traversal");
    check(!vise_vfs::normalize_vfs_path("common:/..", key),
          "reject root .. traversal");
    check(!vise_vfs::normalize_vfs_path("common:/", key),
          "reject empty subpath");
    check(!vise_vfs::normalize_vfs_path("no_colon/path.xml", key),
          "reject path without mount colon");
    check(!vise_vfs::normalize_vfs_path(":/leading_colon.xml", key),
          "reject empty mount name");
    check(!vise_vfs::normalize_vfs_path("bad mount:/file.xml", key),
          "reject whitespace in mount name");
    check(!vise_vfs::normalize_vfs_path("common:/data/bad:colon.xml", key),
          "reject secondary colon in subpath");
    check(!vise_vfs::normalize_vfs_path(std::string_view("common:/data/a\0b.xml", 19), key),
          "reject embedded NUL byte");
}

void test_config_parser() {
    const char* sample = R"(
# VISE VFS config
[vfs]
enabled = true
mods_dir = "custom_mods"
log_redirects = yes ; verbose
log_first_hits = false
allow_rpf_overrides = 0
max_files = 1024
)";
    const auto cfg = vise_vfs::parse_config_text(sample);
    check(cfg.enabled, "cfg.enabled == true");
    check(cfg.mods_dir == "custom_mods", "cfg.mods_dir parsed with quotes stripped");
    check(cfg.log_redirects, "cfg.log_redirects == true");
    check(!cfg.log_first_hits, "cfg.log_first_hits == false");
    check(!cfg.allow_rpf_overrides, "cfg.allow_rpf_overrides == false");
    check(cfg.max_files == 1024u, "cfg.max_files == 1024");
}

void test_directory_scan_and_hot_rescan() {
    const auto tmp = std::filesystem::temp_directory_path() / "vise_vfs_unit_mods_test";
    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);

    std::filesystem::create_directories(tmp / "common" / "data" / "levels" / "americas", ec);
    std::filesystem::create_directories(tmp / "platform" / "data", ec);
    std::filesystem::create_directories(tmp / "g", ec);

    {
        std::ofstream(tmp / "README.txt") << "ignored root file\n";
        std::ofstream(tmp / "common" / "data" / "handling.meta") << "<CHandlingDataMgr/>";
        std::ofstream(tmp / "common" / "data" / "levels" / "americas" / "dlclist.xml") << "<SMandatoryPacksData/>";
        std::ofstream(tmp / "platform" / "data" / "events.ymt") << "ymt";
        std::ofstream(tmp / "g" / "common.rpf") << "rpf9";
    }

    vise_vfs::VfsIndex index;
    auto stats = index.scan(tmp, 1024u, true);
    check(stats.root_exists, "scan found root");
    check(stats.file_count == 4u, "scan indexed 4 loose overrides (ignoring root README.txt)");
    check(stats.mount_count == 3u, "scan discovered 3 mounts (common, g, platform)");

    std::string resolved;
    check(index.has_override("COMMON:\\DATA\\HANDLING.META"), "has_override matches case-insensitively");
    check(index.resolve("common:/data/handling.meta", resolved) &&
              resolved.find("handling.meta") != std::string::npos,
          "resolve returns local disk path");
    check(!index.has_override("common:/data/unmodded_stock.meta"),
          "non-overridden path returns false");
    check(index.has_override("g:/common.rpf"), "g:/ rpf override indexed when enabled");

    // Toggle off -> lookups return false without losing index
    index.set_enabled(false);
    check(!index.has_override("common:/data/handling.meta"), "disabled VFS returns false");
    index.set_enabled(true);
    check(index.has_override("common:/data/handling.meta"), "re-enabled VFS returns true");

    // Disable RPF overrides + hot-rescan
    stats = index.scan(tmp, 1024u, false);
    check(stats.file_count == 3u && stats.skipped_rpf_files == 1u,
          "hot-rescan skips .rpf when allow_rpf_overrides=false");
    check(!index.has_override("g:/common.rpf"), "rpf override removed after rescan");

    // Counters check
    const auto cnt = index.counters();
    check(cnt.lookups_total >= 4u && cnt.redirect_hits >= 3u,
          "lookup and hit counters incremented");

    std::filesystem::remove_all(tmp, ec);
}

// Mock fiDeviceLocal backend for testing all 81 slots + path rewriting
struct MockLocalRecorder {
    std::string last_open_path;
    std::string last_bulk_path;
    std::string last_attr_path;
    std::string last_size_path;
    std::string last_rename_from;
    std::string last_rename_to;
    std::string last_log_vfs;
    std::string last_log_local;
    uint64_t handle_read_calls = 0u;
    int redirect_log_calls = 0;
};

MockLocalRecorder g_mock{};

uint64_t mock_open_ex(vise_vfs::FiDeviceObject*, const char* path, uint8_t, uint32_t, uint32_t) {
    g_mock.last_open_path = path ? path : "";
    return 0x1234u;
}

uint64_t mock_open_bulk(vise_vfs::FiDeviceObject*, const char* path, uint64_t* out_ptr) {
    g_mock.last_bulk_path = path ? path : "";
    if (out_ptr != nullptr) {
        *out_ptr = 0u;
    }
    return 0x5678u;
}

int32_t mock_read(vise_vfs::FiDeviceObject*, uint64_t handle, void*, int32_t count) {
    ++g_mock.handle_read_calls;
    return (handle == 0x1234u) ? count : -1;
}

uint8_t mock_rename(vise_vfs::FiDeviceObject*, const char* from, const char* to) {
    g_mock.last_rename_from = from ? from : "";
    g_mock.last_rename_to = to ? to : "";
    return 1u;
}

uint64_t mock_get_file_size(vise_vfs::FiDeviceObject*, const char* path) {
    g_mock.last_size_path = path ? path : "";
    return 4096u;
}

uint32_t mock_get_attributes(vise_vfs::FiDeviceObject*, const char* path) {
    g_mock.last_attr_path = path ? path : "";
    return 0x20u; // FILE_ATTRIBUTE_ARCHIVE
}

const char* mock_debug_name(vise_vfs::FiDeviceObject*) {
    return "Local";
}

uint64_t mock_stub_slot(vise_vfs::FiDeviceObject*) {
    return 0u;
}

void mock_redirect_log(const char* vfs, const char* local, void*) {
    g_mock.last_log_vfs = vfs ? vfs : "";
    g_mock.last_log_local = local ? local : "";
    ++g_mock.redirect_log_calls;
}

void test_loose_device_vtable_routing() {
    g_mock = {};

    std::array<void*, vise_vfs::kFiDeviceVtableSlotCount> local_vt{};
    local_vt.fill(reinterpret_cast<void*>(&mock_stub_slot));
    local_vt[vise_vfs::fi_slot::kOpenEx]        = reinterpret_cast<void*>(&mock_open_ex);
    local_vt[vise_vfs::fi_slot::kOpenBulk]      = reinterpret_cast<void*>(&mock_open_bulk);
    local_vt[vise_vfs::fi_slot::kRead]          = reinterpret_cast<void*>(&mock_read);
    local_vt[vise_vfs::fi_slot::kRename]        = reinterpret_cast<void*>(&mock_rename);
    local_vt[vise_vfs::fi_slot::kGetFileSize]   = reinterpret_cast<void*>(&mock_get_file_size);
    local_vt[vise_vfs::fi_slot::kGetAttributes] = reinterpret_cast<void*>(&mock_get_attributes);
    local_vt[vise_vfs::fi_slot::kGetDebugName]  = reinterpret_cast<void*>(&mock_debug_name);

    vise_vfs::FiDeviceObject mock_local{local_vt.data()};

    vise_vfs::VfsIndex index;
    check(index.insert_override("common:/data/handling.meta", "F:/mods/common/data/handling.meta"),
          "insert synthetic override 1");
    check(index.insert_override("common:/data/handling.bak", "F:/mods/common/data/handling.bak"),
          "insert synthetic override 2");

    vise_vfs::LooseFileDevice loose;
    check(loose.bind(&mock_local, &index, &mock_redirect_log, nullptr),
          "LooseFileDevice::bind succeeded");

    auto* dev = loose.as_device();
    check(dev != nullptr && dev->vtable != nullptr, "wrapped device has valid vtable");

    // Debug name returns "ViseVfs"
    using DebugNameFn = const char* (*)(vise_vfs::FiDeviceObject*);
    auto get_name = reinterpret_cast<DebugNameFn>(dev->vtable[vise_vfs::fi_slot::kGetDebugName]);
    check(std::strcmp(get_name(dev), "ViseVfs") == 0, "GetDebugName returns ViseVfs");

    // GetAttributes rewrites path
    using GetAttrFn = uint32_t (*)(vise_vfs::FiDeviceObject*, const char*);
    auto get_attr = reinterpret_cast<GetAttrFn>(dev->vtable[vise_vfs::fi_slot::kGetAttributes]);
    check(get_attr(dev, "COMMON:\\data\\handling.meta") == 0x20u &&
              g_mock.last_attr_path == "F:/mods/common/data/handling.meta",
          "GetAttributes rewrote VFS path to local override");

    // OpenEx rewrites path + invokes redirect logger
    using OpenExFn = uint64_t (*)(vise_vfs::FiDeviceObject*, const char*, uint8_t, uint32_t, uint32_t);
    auto open_ex = reinterpret_cast<OpenExFn>(dev->vtable[vise_vfs::fi_slot::kOpenEx]);
    const uint64_t handle = open_ex(dev, "common:/data/handling.meta", 1u, 3u, 0x80u);
    check(handle == 0x1234u &&
              g_mock.last_open_path == "F:/mods/common/data/handling.meta" &&
              g_mock.redirect_log_calls == 1 &&
              g_mock.last_log_vfs == "common:/data/handling.meta",
          "OpenEx rewrote path and fired redirect log callback");

    // Handle-based Read inherits mock_read directly!
    using ReadFn = int32_t (*)(vise_vfs::FiDeviceObject*, uint64_t, void*, int32_t);
    auto read_fn = reinterpret_cast<ReadFn>(dev->vtable[vise_vfs::fi_slot::kRead]);
    check(dev->vtable[vise_vfs::fi_slot::kRead] == local_vt[vise_vfs::fi_slot::kRead] &&
              read_fn(dev, handle, nullptr, 512) == 512 &&
              g_mock.handle_read_calls == 1u,
          "Read slot inherited verbatim from fiDeviceLocal");

    // OpenBulk rewrites path
    using OpenBulkFn = uint64_t (*)(vise_vfs::FiDeviceObject*, const char*, uint64_t*);
    auto open_bulk = reinterpret_cast<OpenBulkFn>(dev->vtable[vise_vfs::fi_slot::kOpenBulk]);
    uint64_t ptr = 99u;
    check(open_bulk(dev, "common:/data/handling.meta", &ptr) == 0x5678u &&
              ptr == 0u &&
              g_mock.last_bulk_path == "F:/mods/common/data/handling.meta",
          "OpenBulk rewrote path cleanly");

    // Rename rewrites both source and destination paths
    using RenameFn = uint8_t (*)(vise_vfs::FiDeviceObject*, const char*, const char*);
    auto rename_fn = reinterpret_cast<RenameFn>(dev->vtable[vise_vfs::fi_slot::kRename]);
    check(rename_fn(dev, "common:/data/handling.meta", "common:/data/handling.bak") == 1u &&
              g_mock.last_rename_from == "F:/mods/common/data/handling.meta" &&
              g_mock.last_rename_to == "F:/mods/common/data/handling.bak",
          "Rename rewrote both paths");

    // FixRelativeName copies resolved local path into caller buffer
    using FixRelFn = const char* (*)(vise_vfs::FiDeviceObject*, char*, int32_t, const char*);
    auto fix_rel = reinterpret_cast<FixRelFn>(dev->vtable[vise_vfs::fi_slot::kFixRelativeName]);
    char dest[128]{};
    const char* fixed = fix_rel(dev, dest, static_cast<int32_t>(sizeof(dest)), "common:/data/handling.meta");
    check(fixed == dest && std::strcmp(dest, "F:/mods/common/data/handling.meta") == 0,
          "FixRelativeName wrote resolved local path");

    // GetFileSize rewrites path and passes through non-overridden path unchanged
    using GetSizeFn = uint64_t (*)(vise_vfs::FiDeviceObject*, const char*);
    auto get_size = reinterpret_cast<GetSizeFn>(dev->vtable[vise_vfs::fi_slot::kGetFileSize]);
    check(get_size(dev, "common:/data/handling.meta") == 4096u &&
              g_mock.last_size_path == "F:/mods/common/data/handling.meta",
          "GetFileSize rewrote overridden path");
    check(get_size(dev, "F:/raw/local.bin") == 4096u &&
              g_mock.last_size_path == "F:/raw/local.bin",
          "GetFileSize passed non-overridden local path through untouched");

    check(index.counters().device_calls_rewritten >= 6u,
          "device rewrite counter tracked all path rewrites");

    loose.unbind();
}

} // namespace

int main() {
    test_path_normalization();
    test_config_parser();
    test_directory_scan_and_hot_rescan();
    test_loose_device_vtable_routing();

    if (g_failures != 0) {
        std::fprintf(stderr, "vise_vfs_tests FAILED (%d failure(s))\n", g_failures);
        return 1;
    }
    std::puts("vise_vfs_tests PASS");
    return 0;
}

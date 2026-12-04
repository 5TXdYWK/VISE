#ifndef _WIN32
#error "adapter_boot_tests.cpp is Windows-only"
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <vise.h>
#include <vise/core_runtime.h>
#include <vise/process_scanner.hpp>
#include <vise/profile.hpp>

#include "adapter_boot_config.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

namespace {

constexpr std::size_t synthetic_alloc_size = 0x2000u;
constexpr uint32_t synthetic_pe_offset = 0x80u;
constexpr uint16_t synthetic_machine = 0x8664u;
constexpr uint32_t synthetic_timestamp = 0x5A5A1234u;
constexpr uint16_t synthetic_opt_header_size = 240u;
constexpr uint16_t synthetic_pe32plus_magic = 0x020Bu;
constexpr uint32_t synthetic_image_size = 0x00123000u;

static_assert(synthetic_image_size == 1191936u);

constexpr std::string_view synthetic_build = "0.0.0-synthetic";
constexpr std::string_view synthetic_profile_json = R"json({
  "schema": "vise.profile.v1",
  "build": "0.0.0-synthetic",
  "executable": "synthetic_runner.exe",
  "sha256": "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
  "pe_image_size": 1191936,
  "coff_timestamp": "0x5A5A1234",
  "validation": {
    "identity": "local_file_verified",
    "integration": "not_verified"
  },
  "host": {
    "adapter": "xinput1_4",
    "approved_runner_builds": []
  },
  "capabilities": []
}
)json";

struct XInputGamepad {
    WORD buttons;
    BYTE left_trigger;
    BYTE right_trigger;
    SHORT thumb_lx;
    SHORT thumb_ly;
    SHORT thumb_rx;
    SHORT thumb_ry;
};

struct XInputState {
    DWORD packet_number;
    XInputGamepad gamepad;
};

static_assert(sizeof(XInputGamepad) == 12u);
static_assert(sizeof(XInputState) == 16u);

using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XInputState*);
using CoreGetStatusFn = int(VISE_CALL*)(vise_core_status_info_t*);
using CoreShutdownFn = void(VISE_CALL*)();

int fail(const char* reason)
{
    std::fprintf(stderr, "VISE adapter boot tests: %s\n", reason);
    return 1;
}

bool contains(std::string_view text, std::string_view needle) noexcept
{
    return text.find(needle) != std::string_view::npos;
}

void write_le16(std::byte* buffer, std::size_t offset, uint16_t value) noexcept
{
    buffer[offset] = static_cast<std::byte>(value & 0xFFu);
    buffer[offset + 1u] = static_cast<std::byte>((value >> 8u) & 0xFFu);
}

void write_le32(std::byte* buffer, std::size_t offset, uint32_t value) noexcept
{
    buffer[offset] = static_cast<std::byte>(value & 0xFFu);
    buffer[offset + 1u] = static_cast<std::byte>((value >> 8u) & 0xFFu);
    buffer[offset + 2u] = static_cast<std::byte>((value >> 16u) & 0xFFu);
    buffer[offset + 3u] = static_cast<std::byte>((value >> 24u) & 0xFFu);
}

class ScopedVirtualImage {
public:
    ScopedVirtualImage() = default;

    ~ScopedVirtualImage()
    {
        if (base_ != nullptr) {
            VirtualFree(base_, 0, MEM_RELEASE);
            base_ = nullptr;
        }
    }

    ScopedVirtualImage(const ScopedVirtualImage&) = delete;
    ScopedVirtualImage& operator=(const ScopedVirtualImage&) = delete;

    bool create_synthetic_pe32plus() noexcept
    {
        void* mem = VirtualAlloc(nullptr,
                                 synthetic_alloc_size,
                                 MEM_COMMIT | MEM_RESERVE,
                                 PAGE_READWRITE);
        if (mem == nullptr)
            return false;

        base_ = mem;
        auto* bytes = static_cast<std::byte*>(base_);

        // DOS header: "MZ" magic and e_lfanew at 0x3C.
        bytes[0] = static_cast<std::byte>('M');
        bytes[1] = static_cast<std::byte>('Z');
        write_le32(bytes, 0x3Cu, synthetic_pe_offset);

        // PE signature: "PE\0\0".
        bytes[synthetic_pe_offset + 0u] = static_cast<std::byte>('P');
        bytes[synthetic_pe_offset + 1u] = static_cast<std::byte>('E');
        bytes[synthetic_pe_offset + 2u] = std::byte{0};
        bytes[synthetic_pe_offset + 3u] = std::byte{0};

        // COFF file header.
        const std::size_t coff_offset = static_cast<std::size_t>(synthetic_pe_offset) + 4u;
        write_le16(bytes, coff_offset + 0u, synthetic_machine);
        write_le32(bytes, coff_offset + 4u, synthetic_timestamp);
        write_le16(bytes, coff_offset + 16u, synthetic_opt_header_size);

        // PE32+ optional header.
        const std::size_t opt_offset = coff_offset + 20u;
        write_le16(bytes, opt_offset + 0u, synthetic_pe32plus_magic);
        write_le32(bytes, opt_offset + 56u, synthetic_image_size);

        DWORD old_protect = 0;
        if (!VirtualProtect(base_, synthetic_alloc_size, PAGE_READONLY, &old_protect))
            return false;

        return true;
    }

    std::uintptr_t address() const noexcept
    {
        return reinterpret_cast<std::uintptr_t>(base_);
    }

private:
    void* base_ = nullptr;
};

class ScopedTempDir {
public:
    ScopedTempDir() = default;

    ~ScopedTempDir()
    {
        if (!path_.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(path_, ec);
        }
    }

    ScopedTempDir(const ScopedTempDir&) = delete;
    ScopedTempDir& operator=(const ScopedTempDir&) = delete;

    bool create(std::string_view prefix)
    {
        std::error_code ec;
        const auto base = std::filesystem::temp_directory_path(ec);
        if (ec)
            return false;

        const auto pid = static_cast<unsigned long>(GetCurrentProcessId());
        const auto stamp = static_cast<unsigned long long>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        for (unsigned attempt = 0; attempt < 128u; ++attempt) {
            const auto candidate = base / (std::string(prefix) + "-" +
                                           std::to_string(pid) + "-" +
                                           std::to_string(stamp) + "-" +
                                           std::to_string(attempt));
            if (std::filesystem::create_directory(candidate, ec) && !ec) {
                path_ = candidate;
                return true;
            }
            ec.clear();
        }
        return false;
    }

    const std::filesystem::path& path() const noexcept
    {
        return path_;
    }

private:
    std::filesystem::path path_;
};

class ScopedLibrary {
public:
    ScopedLibrary() = default;
    explicit ScopedLibrary(HMODULE handle) noexcept : handle_(handle) {}

    ~ScopedLibrary()
    {
        (void)reset();
    }

    ScopedLibrary(const ScopedLibrary&) = delete;
    ScopedLibrary& operator=(const ScopedLibrary&) = delete;

    bool reset() noexcept
    {
        if (handle_ == nullptr)
            return true;
        HMODULE handle = handle_;
        handle_ = nullptr;
        return FreeLibrary(handle) != 0;
    }

    HMODULE get() const noexcept
    {
        return handle_;
    }

private:
    HMODULE handle_ = nullptr;
};

class ScopedCoreShutdown {
public:
    ScopedCoreShutdown() = default;

    ~ScopedCoreShutdown()
    {
        shutdown();
    }

    ScopedCoreShutdown(const ScopedCoreShutdown&) = delete;
    ScopedCoreShutdown& operator=(const ScopedCoreShutdown&) = delete;

    void arm(CoreShutdownFn fn) noexcept
    {
        fn_ = fn;
    }

    bool armed() const noexcept
    {
        return fn_ != nullptr;
    }

    void shutdown() noexcept
    {
        if (fn_ != nullptr) {
            CoreShutdownFn fn = fn_;
            fn_ = nullptr;
            fn();
        }
    }

private:
    CoreShutdownFn fn_ = nullptr;
};

bool copy_staged_file(const char8_t* source, const std::filesystem::path& destination)
{
    std::error_code ec;
    return std::filesystem::copy_file(std::filesystem::path(source),
                                      destination,
                                      std::filesystem::copy_options::overwrite_existing,
                                      ec) && !ec;
}

bool write_text_file(const std::filesystem::path& path, std::string_view content)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return out.good();
}

bool read_text_file(const std::filesystem::path& path, std::string& out_text)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    out_text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !in.bad();
}

int test_process_scanner(const ScopedVirtualImage& image)
{
    const auto parsed = vise::core::parse_profile_json(synthetic_profile_json);
    if (parsed.error != vise::core::ProfileError::none) {
        std::fprintf(stderr, "synthetic profile parse error: %s\n", parsed.message.c_str());
        return fail("could not parse synthetic profile JSON");
    }

    if (parsed.profile.pe_image_size != synthetic_image_size ||
        parsed.profile.coff_timestamp != synthetic_timestamp) {
        return fail("parsed synthetic profile fields did not match expected values");
    }

    const auto match = vise::core::find_mapped_pe_for_profile(parsed.profile);
    if (!match.has_value())
        return fail("find_mapped_pe_for_profile did not find synthetic mapped PE image");

    if (match->base_address != image.address()) {
        std::fprintf(stderr,
                     "expected base 0x%016llX, got 0x%016llX\n",
                     static_cast<unsigned long long>(image.address()),
                     static_cast<unsigned long long>(match->base_address));
        return fail("find_mapped_pe_for_profile returned wrong base address");
    }

    if (match->identity.machine != synthetic_machine ||
        match->identity.image_size != synthetic_image_size ||
        match->identity.coff_timestamp != synthetic_timestamp) {
        return fail("find_mapped_pe_for_profile returned unexpected PE identity");
    }

    vise::core::Profile mismatched_timestamp = parsed.profile;
    mismatched_timestamp.coff_timestamp = synthetic_timestamp + 1u;
    if (vise::core::find_mapped_pe_for_profile(mismatched_timestamp).has_value())
        return fail("find_mapped_pe_for_profile matched despite mismatched timestamp");

    vise::core::Profile mismatched_size = parsed.profile;
    mismatched_size.pe_image_size = synthetic_image_size + 0x1000u;
    if (vise::core::find_mapped_pe_for_profile(mismatched_size).has_value())
        return fail("find_mapped_pe_for_profile matched despite mismatched image size");

    return 0;
}

int test_proxy_adapter_boot(const ScopedVirtualImage& image)
{
    // Declare temp_dir before proxy_lib so staged DLLs are unloaded and vise.log
    // is closed before Windows deletes the temporary directory on scope exit.
    ScopedTempDir temp_dir;
    if (!temp_dir.create("vise-adapter-boot"))
        return fail("could not create temporary staging directory");

    std::error_code ec;
    const auto profiles_dir = temp_dir.path() / "profiles";
    const auto plugins_dir = temp_dir.path() / "plugins";
    if (!std::filesystem::create_directory(profiles_dir, ec) || ec ||
        !std::filesystem::create_directory(plugins_dir, ec) || ec) {
        return fail("could not create profiles/plugins staging subdirectories");
    }

    const auto staged_adapter = temp_dir.path() / "xinput1_4.dll";
    const auto staged_core = temp_dir.path() / "vise_core.dll";
    const auto staged_profile = profiles_dir / "synthetic.json";
    const auto staged_hello = plugins_dir / "01-hello.asi";
    const auto staged_missing = plugins_dir / "02-missing.asi";
    const auto log_path = temp_dir.path() / "vise.log";

    if (!copy_staged_file(adapter_xinput_path, staged_adapter) ||
        !copy_staged_file(core_dll_path, staged_core) ||
        !copy_staged_file(hello_fixture, staged_hello) ||
        !copy_staged_file(missing_export_fixture, staged_missing)) {
        return fail("could not copy staged binaries into temporary directory");
    }

    if (!write_text_file(staged_profile, synthetic_profile_json))
        return fail("could not write synthetic profile JSON");

    ScopedLibrary proxy_lib(LoadLibraryExW(
        staged_adapter.c_str(),
        nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32));
    if (proxy_lib.get() == nullptr) {
        std::fprintf(stderr, "LoadLibraryExW failed with Win32 error %lu\n",
                     static_cast<unsigned long>(GetLastError()));
        return fail("could not load staged xinput1_4.dll");
    }

    auto* xinput_get_state = reinterpret_cast<XInputGetStateFn>(
        reinterpret_cast<void*>(GetProcAddress(proxy_lib.get(), "XInputGetState")));
    if (xinput_get_state == nullptr)
        return fail("staged xinput1_4.dll did not export XInputGetState");

    XInputState xinput_state{};
    const DWORD xinput_result = xinput_get_state(0, &xinput_state);
    if (xinput_result != ERROR_SUCCESS && xinput_result != ERROR_DEVICE_NOT_CONNECTED) {
        std::fprintf(stderr, "unexpected XInputGetState result: %lu\n",
                     static_cast<unsigned long>(xinput_result));
        return fail("forwarded XInputGetState returned invalid Win32 status");
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    HMODULE core_module = nullptr;
    CoreGetStatusFn get_status = nullptr;
    ScopedCoreShutdown core_shutdown;
    vise_core_status_info_t status{};
    bool active = false;

    while (std::chrono::steady_clock::now() < deadline) {
        if (core_module == nullptr)
            core_module = GetModuleHandleW(L"vise_core.dll");

        if (core_module != nullptr && get_status == nullptr) {
            get_status = reinterpret_cast<CoreGetStatusFn>(
                reinterpret_cast<void*>(GetProcAddress(core_module, "vise_core_get_status")));
        }

        if (core_module != nullptr && !core_shutdown.armed()) {
            core_shutdown.arm(reinterpret_cast<CoreShutdownFn>(
                reinterpret_cast<void*>(GetProcAddress(core_module, "vise_core_shutdown"))));
        }

        if (get_status != nullptr) {
            status = vise_core_status_info_t{};
            status.size = sizeof(status);
            if (get_status(&status) == 1) {
                if (status.state == VISE_CORE_ACTIVE) {
                    active = true;
                    break;
                }
                if (status.state == VISE_CORE_FAILED) {
                    return fail("vise_core.dll transitioned to VISE_CORE_FAILED");
                }
            }
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }

    if (!active) {
        std::fprintf(stderr,
                     "timed out waiting for VISE_CORE_ACTIVE (core_module=%p, state=%d)\n",
                     static_cast<void*>(core_module),
                     static_cast<int>(status.state));
        return fail("vise_core.dll did not reach VISE_CORE_ACTIVE within 5 seconds");
    }

    const auto expected_base = static_cast<uint64_t>(image.address());
    if (status.loaded_plugins != 1u ||
        status.failed_plugins != 1u ||
        status.matched_image_base != expected_base) {
        std::fprintf(stderr,
                     "unexpected status: loaded=%u failed=%u base=0x%016llX (expected 0x%016llX)\n",
                     static_cast<unsigned>(status.loaded_plugins),
                     static_cast<unsigned>(status.failed_plugins),
                     static_cast<unsigned long long>(status.matched_image_base),
                     static_cast<unsigned long long>(expected_base));
        return fail("vise_core.dll reported unexpected status counts or matched image base");
    }

    // Shut down core outside the OS loader lock before FreeLibrary on the proxy DLL,
    // so the core worker thread can unload plugins and exit without loader-lock contention.
    if (!core_shutdown.armed())
        return fail("vise_core.dll did not export vise_core_shutdown");
    core_shutdown.shutdown();

    vise_core_status_info_t stopped_status{};
    stopped_status.size = sizeof(stopped_status);
    if (get_status(&stopped_status) != 1 || stopped_status.state != VISE_CORE_STOPPED) {
        std::fprintf(stderr, "unexpected post-shutdown state: %d\n",
                     static_cast<int>(stopped_status.state));
        return fail("vise_core.dll did not transition to VISE_CORE_STOPPED after shutdown");
    }

    if (!proxy_lib.reset()) {
        std::fprintf(stderr, "FreeLibrary failed with Win32 error %lu\n",
                     static_cast<unsigned long>(GetLastError()));
        return fail("could not cleanly unload staged xinput1_4.dll");
    }

    std::string log_contents;
    if (!read_text_file(log_path, log_contents))
        return fail("could not read vise.log after proxy unload");

    if (!contains(log_contents, synthetic_build) ||
        !contains(log_contents, "hello-asi loaded") ||
        !contains(log_contents, "02-missing.asi") ||
        !contains(log_contents, "vise_plugin_init")) {
        std::fprintf(stderr, "vise.log contents:\n%s\n", log_contents.c_str());
        return fail("vise.log did not contain expected match, plugin load, and diagnostic entries");
    }

    std::printf(
        "VISE adapter boot tests passed (image=0x%016llX, xinput=%lu, loaded=%u, failed=%u)\n",
        static_cast<unsigned long long>(expected_base),
        static_cast<unsigned long>(xinput_result),
        static_cast<unsigned>(status.loaded_plugins),
        static_cast<unsigned>(status.failed_plugins));
    return 0;
}

} // namespace

int main()
{
    ScopedVirtualImage synthetic_image;
    if (!synthetic_image.create_synthetic_pe32plus()) {
        std::fprintf(stderr, "VirtualAlloc/VirtualProtect failed with Win32 error %lu\n",
                     static_cast<unsigned long>(GetLastError()));
        return fail("could not allocate synthetic PE32+ image");
    }

    if (const int status = test_process_scanner(synthetic_image); status != 0)
        return status;

    if (const int status = test_proxy_adapter_boot(synthetic_image); status != 0)
        return status;

    return 0;
}

#include "linux_inline_hook.hpp"
#include "linux_pdata_scanner.hpp"
#include "proc_maps_parser.hpp"

#include <vise/profile.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {

int g_failures = 0;

void expect(bool condition, const char* expr, int line)
{
    if (!condition) {
        std::fprintf(stderr, "[FAIL] line %d: %s\n", line, expr);
        ++g_failures;
    }
}

#define EXPECT(expr) expect(static_cast<bool>(expr), #expr, __LINE__)

template <typename T>
void write_le(std::vector<uint8_t>& buf, std::size_t offset, T value)
{
    EXPECT(offset + sizeof(T) <= buf.size());
    if (offset + sizeof(T) <= buf.size())
        std::memcpy(buf.data() + offset, &value, sizeof(T));
}

std::vector<uint8_t> build_synthetic_pe64(uint32_t image_size,
                                          uint32_t coff_timestamp,
                                          uint32_t pdata_rva,
                                          uint32_t pdata_size)
{
    std::vector<uint8_t> img(image_size, 0u);

    // DOS header ("MZ", e_lfanew = 0x80)
    write_le<uint16_t>(img, 0u, vise::linux_preload::pe_dos_signature);
    write_le<int32_t>(img, 60u, 0x80);

    // NT64 header at 0x80
    constexpr std::size_t nt_off = 0x80u;
    write_le<uint32_t>(img, nt_off, vise::linux_preload::pe_nt_signature);

    // COFF FileHeader at nt_off + 4
    constexpr std::size_t coff_off = nt_off + 4u;
    write_le<uint16_t>(img, coff_off + 0u, 0x8664u); // AMD64
    write_le<uint16_t>(img, coff_off + 2u, 3u);      // NumberOfSections
    write_le<uint32_t>(img, coff_off + 4u, coff_timestamp);
    write_le<uint16_t>(img, coff_off + 16u, 240u);   // SizeOfOptionalHeader (PE32+)

    // OptionalHeader64 at coff_off + 20
    constexpr std::size_t opt_off = coff_off + 20u;
    write_le<uint16_t>(img, opt_off + 0u, vise::linux_preload::pe_optional_hdr64_magic);
    write_le<uint32_t>(img, opt_off + 56u, image_size);
    write_le<uint32_t>(img, opt_off + 108u, 16u); // NumberOfRvaAndSizes

    // IMAGE_DIRECTORY_ENTRY_EXCEPTION (index 3) at opt_off + 112 + 3 * 8
    constexpr std::size_t exc_off = opt_off + 112u + 3u * 8u;
    write_le<uint32_t>(img, exc_off + 0u, pdata_rva);
    write_le<uint32_t>(img, exc_off + 4u, pdata_size);

    return img;
}

struct SyntheticMemorySpace {
    struct Region {
        uint64_t base = 0u;
        const uint8_t* data = nullptr;
        std::size_t size = 0u;
    };

    std::vector<Region> regions;

    static bool read(uint64_t address,
                     std::byte* out,
                     std::size_t length,
                     void* user) noexcept
    {
        if (!out || !user || length == 0u)
            return false;
        const auto* space = static_cast<const SyntheticMemorySpace*>(user);
        for (const auto& region : space->regions) {
            if (address >= region.base &&
                address < region.base + region.size &&
                length <= (region.base + region.size) - address) {
                const auto offset = static_cast<std::size_t>(address - region.base);
                std::memcpy(out, region.data + offset, length);
                return true;
            }
        }
        return false;
    }
};

void test_proc_maps_parsing()
{
    constexpr std::string_view fixture =
        "00400000-00450000 r-xp 00000000 103:02 123456 /usr/local/bin/xmem\n"
        "00650000-00660000 rw-p 00050000 103:02 123456 /usr/local/bin/xmem\n"
        "01000000-01020000 rw-p 00000000 00:00 0 [heap]\n"
        "140000000-140001000 r--p 00000000 00:00 0\n"
        "140001000-145000000 r-xp 00001000 00:00 0\n"
        "145000000-14b06b000 rw-p 00000000 00:00 0\n"
        "7f8a12340000-7f8a12380000 r-xp 00000000 fe:01 987654 /mnt/games/Vice City Test/game_scarlett_master.exe (deleted)\n"
        "7f8a20000000-7f8a20010000 rw-s 00000000 00:01 42 /memfd:xmem_ring\n"
        "7ffd12340000-7ffd12361000 rw-p 00000000 00:00 0 [stack]\n"
        "\n"
        "not-a-valid-line\n"
        "2000-1000 r-xp 00000000 00:00 0 /bad/inverted\n"
        "1000-2000 rwxz 00000000 00:00 0 /bad/perms\n";

    const auto maps = vise::linux_preload::parse_proc_maps(fixture);
    EXPECT(maps.size() == 9u);

    // Entry 0: file-backed executable
    EXPECT(maps[0].start == 0x00400000ULL);
    EXPECT(maps[0].end == 0x00450000ULL);
    EXPECT(maps[0].readable && !maps[0].writable && maps[0].executable && maps[0].is_private);
    EXPECT(maps[0].dev_major == 0x103u && maps[0].dev_minor == 0x02u);
    EXPECT(maps[0].inode == 123456u);
    EXPECT(maps[0].pathname == "/usr/local/bin/xmem");
    EXPECT(!maps[0].is_anonymous());

    // Entry 3-5: anonymous mmap layout matching xmem PE64 mapping
    EXPECT(maps[3].start == 0x140000000ULL);
    EXPECT(maps[3].end == 0x140001000ULL);
    EXPECT(maps[3].readable && !maps[3].writable && !maps[3].executable);
    EXPECT(maps[3].is_anonymous());

    EXPECT(maps[4].start == 0x140001000ULL);
    EXPECT(maps[4].end == 0x145000000ULL);
    EXPECT(maps[4].readable && !maps[4].writable && maps[4].executable);
    EXPECT(maps[4].is_anonymous());

    // Entry 6: pathname with spaces & (deleted)
    EXPECT(maps[6].start == 0x7f8a12340000ULL);
    EXPECT(maps[6].dev_major == 0xFEu && maps[6].dev_minor == 0x01u);
    EXPECT(maps[6].pathname == "/mnt/games/Vice City Test/game_scarlett_master.exe (deleted)");

    // Entry 7: shared mapping ('s')
    EXPECT(maps[7].readable && maps[7].writable && !maps[7].executable && !maps[7].is_private);
    EXPECT(maps[7].pathname == "/memfd:xmem_ring");

    // Range executability checks
    EXPECT(vise::linux_preload::is_range_executable(maps, 0x143DE2550ULL, 19u));
    EXPECT(!vise::linux_preload::is_range_executable(maps, 0x140000000ULL, 16u)); // r--p header
    EXPECT(!vise::linux_preload::is_range_executable(maps, 0x145000000ULL, 16u)); // rw-p data
    EXPECT(!vise::linux_preload::is_range_executable(maps, 0x01000000ULL, 16u));  // [heap] rw-p

    // Straddling adjacent r-xp VMAs
    std::vector<vise::linux_preload::ProcMapEntry> adjacent = {
        vise::linux_preload::ProcMapEntry{0x5000u, 0x6000u, true, false, true, true, 0u, 0u, 0u, 0u, ""},
        vise::linux_preload::ProcMapEntry{0x6000u, 0x7000u, true, false, true, true, 0u, 0u, 0u, 0u, ""},
    };
    EXPECT(vise::linux_preload::is_range_executable(adjacent, 0x5FF8u, 16u));
    adjacent[1].executable = false;
    EXPECT(!vise::linux_preload::is_range_executable(adjacent, 0x5FF8u, 16u));
}

void test_reject_rw_heap_and_match_executable_pe64()
{
    constexpr uint32_t test_image_size = 0x10000u; // 64 KiB synthetic PE
    constexpr uint32_t test_timestamp = 0x6AF783D4u;
    constexpr uint32_t test_script_rva = 0x2550u;
    const std::vector<uint8_t> script_prologue = {
        0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
        0x56u, 0x57u, 0x55u, 0x53u, 0x48u, 0x81u, 0xECu, 0xD8u,
        0x04u, 0x00u, 0x00u,
    };

    auto pe_bytes = build_synthetic_pe64(test_image_size, test_timestamp, 0x4000u, 24u);
    std::memcpy(pe_bytes.data() + test_script_rva, script_prologue.data(), script_prologue.size());

    vise::core::Profile profile{};
    profile.build = "1.0.2.1";
    profile.executable = "game_scarlett_master.exe";
    profile.pe_image_size = test_image_size;
    profile.coff_timestamp = test_timestamp;
    profile.script_tick = vise::core::ScriptTickHook{
        test_script_rva,
        script_prologue,
        static_cast<uint32_t>(script_prologue.size()),
    };

    // Case 1: Only a non-executable rw-p heap buffer exists containing the exact PE bytes.
    // Must be REJECTED (both with script_tick and without script_tick)!
    constexpr uint64_t heap_base = 0x7F0000100000ULL;
    const auto heap_only_maps = vise::linux_preload::parse_proc_maps(
        "7f0000100000-7f0000110000 rw-p 00000000 00:00 0 [heap]\n");

    SyntheticMemorySpace heap_space{};
    heap_space.regions.push_back({heap_base, pe_bytes.data(), pe_bytes.size()});

    const auto rejected_with_tick = vise::linux_preload::find_mapped_pe_in_maps(
        heap_only_maps, profile, &SyntheticMemorySpace::read, &heap_space);
    EXPECT(!rejected_with_tick.has_value());

    vise::core::Profile profile_no_tick = profile;
    profile_no_tick.script_tick.reset();
    const auto rejected_without_tick = vise::linux_preload::find_mapped_pe_in_maps(
        heap_only_maps, profile_no_tick, &SyntheticMemorySpace::read, &heap_space);
    EXPECT(!rejected_without_tick.has_value());

    // Case 2: Decoy rw-p heap buffer appears BEFORE the real anonymous mmap executable PE image.
    // Scanner must skip the rw-p decoy and match the real image at 0x140000000!
    constexpr uint64_t real_base = 0x140000000ULL;
    const auto combined_maps = vise::linux_preload::parse_proc_maps(
        "00007f0000100000-00007f0000110000 rw-p 00000000 00:00 0 [heap]\n"
        "0000000140000000-0000000140001000 r--p 00000000 00:00 0\n"
        "0000000140001000-0000000140008000 r-xp 00001000 00:00 0\n"
        "0000000140008000-0000000140010000 rw-p 00008000 00:00 0\n");

    SyntheticMemorySpace combined_space{};
    combined_space.regions.push_back({heap_base, pe_bytes.data(), pe_bytes.size()});
    combined_space.regions.push_back({real_base, pe_bytes.data(), pe_bytes.size()});

    const auto matched = vise::linux_preload::find_mapped_pe_in_maps(
        combined_maps, profile, &SyntheticMemorySpace::read, &combined_space);
    EXPECT(matched.has_value());
    if (matched.has_value()) {
        EXPECT(static_cast<uint64_t>(matched->base_address) == real_base);
        EXPECT(matched->identity.image_size == test_image_size);
        EXPECT(matched->identity.coff_timestamp == test_timestamp);
    }

    // Case 3: Prologue mismatch on executable region must be rejected.
    auto wrong_prologue_bytes = pe_bytes;
    wrong_prologue_bytes[test_script_rva] = 0xCCu;
    SyntheticMemorySpace wrong_prologue_space{};
    wrong_prologue_space.regions.push_back(
        {real_base, wrong_prologue_bytes.data(), wrong_prologue_bytes.size()});
    const auto rejected_prologue = vise::linux_preload::find_mapped_pe_in_maps(
        combined_maps, profile, &SyntheticMemorySpace::read, &wrong_prologue_space);
    EXPECT(!rejected_prologue.has_value());

    // Case 4: File-backed executable mapping matches cleanly.
    const auto file_backed_maps = vise::linux_preload::parse_proc_maps(
        "0000000140000000-0000000140010000 r-xp 00000000 103:02 555 /games/game_scarlett_master.exe\n");
    const auto matched_file = vise::linux_preload::find_mapped_pe_in_maps(
        file_backed_maps, profile, &SyntheticMemorySpace::read, &combined_space);
    EXPECT(matched_file.has_value());
    if (matched_file.has_value())
        EXPECT(static_cast<uint64_t>(matched_file->base_address) == real_base);
}

void test_pdata_scanner_and_hash_extraction()
{
    constexpr uint32_t image_size = 0x8000u;
    constexpr uint32_t pdata_rva = 0x1000u;
    constexpr std::size_t entry_count = 9u;
    constexpr uint32_t pdata_size =
        static_cast<uint32_t>(entry_count * sizeof(vise::linux_preload::PeRuntimeFunction));

    auto img = build_synthetic_pe64(image_size, 0x6AF783D4u, pdata_rva, pdata_size);

    const auto parsed_dir = vise::linux_preload::parse_pe64_pdata_directory(img);
    EXPECT(parsed_dir.has_value());
    if (parsed_dir.has_value()) {
        EXPECT(parsed_dir->exception_rva == pdata_rva);
        EXPECT(parsed_dir->exception_size == pdata_size);
        EXPECT(parsed_dir->image_size == image_size);
    }

    auto write_rf = [&](std::size_t idx, uint32_t begin_rva, uint32_t end_rva) {
        vise::linux_preload::PeRuntimeFunction rf{begin_rva, end_rva, 0x7000u};
        std::memcpy(img.data() + pdata_rva + idx * sizeof(rf), &rf, sizeof(rf));
    };

    // Native 0: `cmp dword [rcx+10h], 0; js short +0x10` -> `mov rcx, imm64` (48 B9)
    constexpr uint32_t rva0 = 0x2000u;
    constexpr uint64_t hash0 = 0x1122334455667788ULL;
    {
        const uint8_t stub[] = {0x83u, 0x79u, 0x10u, 0x00u, 0x78u, 0x10u, 0xC3u};
        std::memcpy(img.data() + rva0, stub, sizeof(stub));
        // Target = rva0 + 6 + 0x10 = rva0 + 0x16
        const std::size_t target = rva0 + 0x16u;
        img[target + 0u] = 0x48u;
        img[target + 1u] = 0xB9u; // mov rcx, imm64
        write_le<uint64_t>(img, target + 2u, hash0);
        write_rf(0u, rva0, rva0 + 0x30u);
    }

    // Native 1: `cmp dword [rcx+10h], 0; js near +0x0400` -> `mov r8, imm64` (49 B8)
    constexpr uint32_t rva1 = 0x2100u;
    constexpr uint64_t hash1 = 0xAABBCCDDEEFF0011ULL;
    {
        const uint8_t stub[] = {
            0x48u, 0x83u, 0xECu, 0x28u,             // sub rsp, 28h
            0x83u, 0x79u, 0x10u, 0x00u,             // cmp dword ptr [rcx+10h], 0
            0x0Fu, 0x88u, 0x00u, 0x04u, 0x00u, 0x00u // js near +0x400
        };
        std::memcpy(img.data() + rva1, stub, sizeof(stub));
        // Target = rva1 + 14 + 0x400
        const std::size_t target = rva1 + 14u + 0x400u;
        img[target + 0u] = 0x90u; // leading nop before mov r8, imm64
        img[target + 1u] = 0x49u;
        img[target + 2u] = 0xB8u; // mov r8, imm64
        write_le<uint64_t>(img, target + 3u, hash1);
        write_rf(1u, rva1, rva1 + 0x20u);
    }

    // Native 2: backward `js short` (negative rel8 = -0x20) -> `mov rdx, imm64` (48 BA)
    constexpr uint32_t rva2 = 0x2600u;
    constexpr uint64_t hash2 = 0xCAFEBABEDEADBEEFULL;
    {
        const uint8_t stub[] = {
            0x83u, 0x79u, 0x10u, 0x00u,
            0x78u, static_cast<uint8_t>(static_cast<int8_t>(-0x20)),
        };
        std::memcpy(img.data() + rva2, stub, sizeof(stub));
        // Target = rva2 + 6 - 0x20 = rva2 - 0x1A
        const std::size_t target = rva2 - 0x1Au;
        img[target + 0u] = 0x48u;
        img[target + 1u] = 0xBAu; // mov rdx, imm64
        write_le<uint64_t>(img, target + 2u, hash2);
        write_rf(2u, rva2, rva2 + 0x10u);
    }

    // Native 3: backward `js near` (negative rel32 = -0x0180) -> `mov rdi, imm64` (48 BF)
    constexpr uint32_t rva3 = 0x2A00u;
    constexpr uint64_t hash3 = 0x0F1E2D3C4B5A6978ULL;
    {
        const uint8_t stub[] = {
            0x83u, 0x79u, 0x10u, 0x00u,
            0x0Fu, 0x88u, 0x00u, 0x00u, 0x00u, 0x00u,
        };
        std::memcpy(img.data() + rva3, stub, sizeof(stub));
        write_le<int32_t>(img, rva3 + 6u, -0x0180);
        // Target = rva3 + 10 - 0x180
        const std::size_t target = rva3 + 10u - 0x0180u;
        img[target + 0u] = 0x48u;
        img[target + 1u] = 0xBFu; // mov rdi, imm64
        write_le<uint64_t>(img, target + 2u, hash3);
        write_rf(3u, rva3, rva3 + 0x10u);
    }

    // Entry 4: regular non-native function (must be skipped)
    constexpr uint32_t rva4 = 0x3000u;
    {
        const uint8_t fn[] = {0x48u, 0x83u, 0xECu, 0x28u, 0x33u, 0xC0u, 0x48u, 0x83u, 0xC4u, 0x28u, 0xC3u};
        std::memcpy(img.data() + rva4, fn, sizeof(fn));
        write_rf(4u, rva4, rva4 + 0x10u);
    }

    // Entry 5: out-of-bounds `js near` jumping past image_size (must be safely rejected)
    constexpr uint32_t rva5 = 0x3100u;
    {
        const uint8_t stub[] = {0x83u, 0x79u, 0x10u, 0x00u, 0x0Fu, 0x88u, 0x00u, 0x00u, 0x10u, 0x00u};
        std::memcpy(img.data() + rva5, stub, sizeof(stub));
        write_rf(5u, rva5, rva5 + 0x10u);
    }

    // Entry 6: begin_address == 0 (skipped)
    write_rf(6u, 0u, 0x10u);

    // Entry 7: begin_address >= image_size (skipped)
    write_rf(7u, image_size + 0x100u, image_size + 0x120u);

    // Entry 8: zero immediate hash (must be skipped)
    constexpr uint32_t rva8 = 0x3200u;
    {
        const uint8_t stub[] = {0x83u, 0x79u, 0x10u, 0x00u, 0x78u, 0x04u, 0xC3u, 0x90u, 0x90u, 0x90u};
        std::memcpy(img.data() + rva8, stub, sizeof(stub));
        const std::size_t target = rva8 + 10u;
        img[target + 0u] = 0x48u;
        img[target + 1u] = 0xB9u;
        write_le<uint64_t>(img, target + 2u, 0ULL);
        write_rf(8u, rva8, rva8 + 0x20u);
    }

    const auto discovered = vise::linux_preload::scan_pdata_natives(img);
    EXPECT(discovered.size() == 4u);
    if (discovered.size() == 4u) {
        EXPECT(discovered[0].rva == rva0 && discovered[0].hash == hash0);
        EXPECT(discovered[1].rva == rva1 && discovered[1].hash == hash1);
        EXPECT(discovered[2].rva == rva2 && discovered[2].hash == hash2);
        EXPECT(discovered[3].rva == rva3 && discovered[3].hash == hash3);
    }

    // Expected-hash verification mode
    uint64_t out = 0u;
    EXPECT(vise::linux_preload::extract_gta6_native_hash_from_stub(img, rva0, hash0, out));
    EXPECT(out == hash0);
    EXPECT(!vise::linux_preload::extract_gta6_native_hash_from_stub(img, rva0, hash1, out));
    EXPECT(vise::linux_preload::extract_gta6_native_hash_from_stub(img, rva1, hash1, out));
    EXPECT(out == hash1);

    // Invalid PE header rejection cases
    std::vector<uint8_t> truncated(32u, 0u);
    EXPECT(!vise::linux_preload::parse_pe64_pdata_directory(truncated).has_value());

    auto pe32_img = img;
    write_le<uint16_t>(pe32_img, 0x80u + 4u + 20u, 0x010Bu); // PE32 instead of PE32+
    EXPECT(!vise::linux_preload::parse_pe64_pdata_directory(pe32_img).has_value());

    auto bad_exc = img;
    write_le<uint32_t>(bad_exc, 0x80u + 4u + 20u + 112u + 3u * 8u, image_size);
    EXPECT(!vise::linux_preload::parse_pe64_pdata_directory(bad_exc).has_value());
}

void test_inline_hook_portable_helpers()
{
    // Forward rel32 jump
    std::array<uint8_t, 5> rel_fwd{};
    EXPECT(vise::linux_preload::encode_rel32_jmp(0x143DE2550ULL, 0x143DF2550ULL, rel_fwd));
    EXPECT(rel_fwd[0] == 0xE9u);
    int32_t disp_fwd = 0;
    std::memcpy(&disp_fwd, rel_fwd.data() + 1u, sizeof(disp_fwd));
    EXPECT(disp_fwd == 0x0000FFFB);

    // Backward rel32 jump
    std::array<uint8_t, 5> rel_back{};
    EXPECT(vise::linux_preload::encode_rel32_jmp(0x143DE2550ULL, 0x143DE2500ULL, rel_back));
    int32_t disp_back = 0;
    std::memcpy(&disp_back, rel_back.data() + 1u, sizeof(disp_back));
    EXPECT(disp_back == -0x55);

    // Out-of-range > 2 GiB jump must fail cleanly
    std::array<uint8_t, 5> rel_far{};
    EXPECT(!vise::linux_preload::encode_rel32_jmp(0x143DE2550ULL, 0x7F8A00000000ULL, rel_far));

    // Absolute 14-byte jump encoding
    std::array<uint8_t, 14> abs_jmp{};
    vise::linux_preload::encode_abs_jmp64(0x7F8A12345678ULL, abs_jmp);
    EXPECT(abs_jmp[0] == 0xFFu && abs_jmp[1] == 0x25u);
    EXPECT(abs_jmp[2] == 0u && abs_jmp[3] == 0u && abs_jmp[4] == 0u && abs_jmp[5] == 0u);
    uint64_t decoded_target = 0u;
    std::memcpy(&decoded_target, abs_jmp.data() + 6u, sizeof(decoded_target));
    EXPECT(decoded_target == 0x7F8A12345678ULL);

    // Near-RIP gap finder against synthetic /proc/self/maps layout
    const auto maps = vise::linux_preload::parse_proc_maps(
        "140000000-140001000 r--p 00000000 00:00 0\n"
        "140001000-14b06b000 r-xp 00001000 00:00 0\n"
        "7f8a12340000-7f8a12380000 r-xp 00000000 fe:01 100 /lib/libvise_core.so\n");

    constexpr uint64_t hook_target = 0x143DE2550ULL;
    const auto gap = vise::linux_preload::find_near_rip_gap(maps, hook_target, 4096u, 4096u);
    EXPECT(gap.has_value());
    if (gap.has_value()) {
        EXPECT((*gap % 4096u) == 0u);
        std::array<uint8_t, 5> check_rel{};
        EXPECT(vise::linux_preload::encode_rel32_jmp(hook_target, *gap, check_rel));
        // Must not overlap any mapped entry
        for (const auto& entry : maps)
            EXPECT(!entry.contains(*gap, 4096u));
    }

    // Completely full window must return std::nullopt
    const auto full_maps = vise::linux_preload::parse_proc_maps(
        "0000000000010000-0000000300000000 rw-p 00000000 00:00 0\n");
    const auto no_gap = vise::linux_preload::find_near_rip_gap(
        full_maps, hook_target, 4096u, 4096u, 0x10000000ULL);
    EXPECT(!no_gap.has_value());
}

} // namespace

int main()
{
    test_proc_maps_parsing();
    test_reject_rw_heap_and_match_executable_pe64();
    test_pdata_scanner_and_hash_extraction();
    test_inline_hook_portable_helpers();

    if (g_failures != 0) {
        std::fprintf(stderr, "vise_linux_portability_tests: %d failure(s)\n", g_failures);
        return 1;
    }

    std::printf("vise_linux_portability_tests: all checks passed\n");
    return 0;
}

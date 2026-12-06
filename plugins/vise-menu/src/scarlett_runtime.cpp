#include "scarlett_runtime.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <unordered_set>

namespace vise_menu::scarlett {

namespace {

// GTA VI Xbox Series 1.0.2.1 (game_scarlett_master.exe) PE64 fingerprint.
constexpr DWORD kScarlettImageSize = 0x0B06D000u;
constexpr DWORD kScarlettTimestamp = 0x6AF783D4u;

// Verified 1.0.2.1 RVAs.
constexpr uintptr_t kRvaEntityResolve        = 0x007BA630u;
constexpr uintptr_t kRvaVehicleResolve       = 0x00D35050u;
constexpr uintptr_t kRvaPedResolve           = 0x0526E340u;
constexpr uintptr_t kRvaEntityToGuid         = 0x002A6520u;
constexpr uintptr_t kRvaInventoryById        = 0x004DD470u;
constexpr uintptr_t kRvaLocalPlayerInventory = 0x02EDE700u;
constexpr uintptr_t kRvaItemDefLookup        = 0x03338D40u;
constexpr uintptr_t kRvaInventoryForEach     = 0x02EB7360u;
constexpr uintptr_t kRvaInventoryFindFirst   = 0x02EB7310u;
constexpr uintptr_t kRvaWeaponTxSubmit       = 0x02EE4C60u;
constexpr uintptr_t kRvaWeaponInvalidTx      = 0x0AB3CD80u;
constexpr uintptr_t kRvaVehicleCreateSubmit  = 0x04ABE250u;
constexpr uintptr_t kRvaVehiclePoolPtr       = 0x0ABBE8C8u;
constexpr uintptr_t kRvaPedPoolPtr           = 0x0ABB6918u;
constexpr uintptr_t kRvaVehicleLockRecord    = 0x000F7490u;
constexpr uintptr_t kRvaVisibilityComp       = 0x04FF0CE0u;
constexpr uintptr_t kRvaVehicleModComp       = 0x04E681D0u;
constexpr uintptr_t kRvaVehicleModCompC1E    = 0x04E68150u;
constexpr uintptr_t kRvaVehicleVisualC16     = 0x04EC8C40u;
constexpr uintptr_t kRvaGetPlateData         = 0x0037D880u;
constexpr uintptr_t kRvaSetPlateText         = 0x038A34C0u;
constexpr uintptr_t kRvaGetPlateText         = 0x012941F0u;
constexpr uintptr_t kRvaApplyPlateShader     = 0x03D3B2B0u;
constexpr uintptr_t kRvaVehicleModPartGet    = 0x01244DC0u;
constexpr uintptr_t kRvaWeatherCount         = 0x0AB45E80u;
constexpr uintptr_t kRvaWeatherTable         = 0x0AB45EB8u;
constexpr uintptr_t kRvaWeatherFrozen        = 0x0AB461D0u;
constexpr uintptr_t kRvaPlayerSwitchInProg   = 0x0A9515A0u;
constexpr uintptr_t kRvaItemDatabaseBase     = 0x0AB83EC0u;
constexpr uintptr_t kRvaModItemCatalog       = 0x0AB83EB8u;
constexpr uintptr_t kRvaModelSlotArray       = 0x076D5C98u;
constexpr uintptr_t kRvaModelSlotStride      = 0x076D5CA0u;
constexpr uintptr_t kRvaModelMaxSlots        = 0x076D5CA8u;
constexpr uintptr_t kRvaModelOccupiedBitmap  = 0x076D5CC0u;
constexpr uintptr_t kRvaOutfitItemCatCount   = 0x0AB566BCu;
constexpr uintptr_t kRvaOutfitItemCatPtr     = 0x0AB566C0u;
constexpr uintptr_t kRvaOutfitKitCatCount    = 0x0AB5672Cu;
constexpr uintptr_t kRvaOutfitKitCatPtr      = 0x0AB56730u;
constexpr uintptr_t kRvaPresetOutfitGrpCount = 0x0AB567B8u;
constexpr uintptr_t kRvaPresetOutfitGrpPtr   = 0x0AB567C0u;
constexpr uint32_t  kPedBodyType0Key         = 0xF6A70676u;

constexpr int64_t kMaxCashBalance = 999999999LL;

std::atomic<uintptr_t> g_cached_base{0};

bool is_readable_region(uintptr_t addr, size_t bytes) noexcept {
    if (addr == 0u || bytes == 0u) {
        return false;
    }
    if (addr > std::numeric_limits<uintptr_t>::max() - bytes) {
        return false;
    }
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi))) {
        return false;
    }
    if (mbi.State != MEM_COMMIT) {
        return false;
    }
    if ((mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0u) {
        return false;
    }
    const uintptr_t region_end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return (addr + bytes) <= region_end;
}

bool safe_read_bytes(uintptr_t addr, void* dst, size_t len) noexcept {
    if (!is_readable_region(addr, len)) {
        return false;
    }
#if defined(_MSC_VER)
    __try {
        std::memcpy(dst, reinterpret_cast<const void*>(addr), len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
#else
    std::memcpy(dst, reinterpret_cast<const void*>(addr), len);
    return true;
#endif
}

bool safe_write_bytes(uintptr_t addr, const void* src, size_t len) noexcept {
    if (!is_readable_region(addr, len)) {
        return false;
    }
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi))) {
        return false;
    }
    constexpr DWORD kWriteMask = PAGE_READWRITE | PAGE_WRITECOPY |
                                 PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if ((mbi.Protect & kWriteMask) == 0u) {
        return false;
    }
#if defined(_MSC_VER)
    __try {
        std::memcpy(reinterpret_cast<void*>(addr), src, len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
#else
    std::memcpy(reinterpret_cast<void*>(addr), src, len);
    return true;
#endif
}

template <typename T>
bool safe_read(uintptr_t addr, T& out) noexcept {
    return safe_read_bytes(addr, &out, sizeof(T));
}

template <typename T>
bool safe_write(uintptr_t addr, const T& value) noexcept {
    return safe_write_bytes(addr, &value, sizeof(T));
}

bool check_pe_matches_scarlett(uintptr_t base) noexcept {
    IMAGE_DOS_HEADER dos{};
    if (!safe_read(base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew < 0 || dos.e_lfanew > 0x1000) {
        return false;
    }
    IMAGE_NT_HEADERS64 nt{};
    if (!safe_read(base + static_cast<uintptr_t>(dos.e_lfanew), nt)) {
        return false;
    }
    return nt.Signature == IMAGE_NT_SIGNATURE &&
           nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
           nt.OptionalHeader.SizeOfImage == kScarlettImageSize &&
           nt.FileHeader.TimeDateStamp == kScarlettTimestamp;
}

// ---------------------------------------------------------------------------
// SEH-isolated raw engine thunks (strictly POD arguments, no C++ unwind)
// ---------------------------------------------------------------------------

struct InventoryItemLayout {
    uint8_t pad[0x18];
    int64_t quantity;
};
static_assert(offsetof(InventoryItemLayout, quantity) == 0x18);

struct alignas(16) InventoryFindCtx {
    InventoryItemLayout** out_item;
    uint32_t key_filter;
    uint32_t name_hash;
    uint8_t pad[0x40];
    bool (*callback)(InventoryFindCtx*, void*, uint32_t);
    uint64_t pad_tail;
};
static_assert(offsetof(InventoryFindCtx, out_item) == 0x00);
static_assert(offsetof(InventoryFindCtx, name_hash) == 0x0C);
static_assert(offsetof(InventoryFindCtx, callback) == 0x50);
static_assert(sizeof(InventoryFindCtx) == 0x60);

bool seh_find_cash_item(uintptr_t base, uint32_t pathset_hash, InventoryItemLayout** out_item) noexcept {
    *out_item = nullptr;
#if defined(_MSC_VER)
    __try {
#endif
        const auto get_local_inv = reinterpret_cast<void* (*)()>(base + kRvaLocalPlayerInventory);
        const auto get_item_def = reinterpret_cast<const void* (*)(uint32_t)>(base + kRvaItemDefLookup);
        const auto for_each = reinterpret_cast<void (*)(void*, const void*, InventoryFindCtx*)>(
            base + kRvaInventoryForEach);
        void* inv = get_local_inv();
        if (!inv) {
            return false;
        }
        const void* def = get_item_def(pathset_hash);
        if (!def) {
            return false;
        }
        InventoryFindCtx ctx{};
        ctx.out_item = out_item;
        ctx.name_hash = kCurrencyCashHash;
        ctx.callback = reinterpret_cast<decltype(ctx.callback)>(base + kRvaInventoryFindFirst);
        for_each(inv, def, &ctx);
        return (*out_item != nullptr);
#if defined(_MSC_VER)
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out_item = nullptr;
        return false;
    }
#endif
}

struct alignas(16) ScarlettVec3 {
    float x;
    float y;
    float z;
    float pad;
};
static_assert(sizeof(ScarlettVec3) == 16);

struct alignas(16) VehicleCreateRequest {
    uint64_t model;
    uint32_t random_type;
    uint32_t reserved0;
    void* variation;
    uint32_t variation_hash;
    int32_t region;
    ScarlettVec3 position;
    float heading;
    float ground_offset;
    uint8_t flags[0x18];
    float tuning;
    float placement_radius;
    uint64_t reserved1;
    uint32_t mod_capacity;
    uint32_t mod_count;
    uint32_t* mods;
    uint32_t inline_mods[9];
    uint32_t reserved2[3];
    ScarlettVec3 rotation;
    uint32_t script_hash;
    int32_t source_index;
    float extra_tuning;
    uint32_t reserved3;
};
static_assert(sizeof(VehicleCreateRequest) == 0xC0);
static_assert(offsetof(VehicleCreateRequest, position) == 0x20);
static_assert(offsetof(VehicleCreateRequest, mods) == 0x68);
static_assert(offsetof(VehicleCreateRequest, inline_mods) == 0x70);
static_assert(offsetof(VehicleCreateRequest, extra_tuning) == 0xB8);

struct RawVehiclePool {
    uintptr_t storage;
    uint32_t stride;
    uint32_t capacity;
    uint32_t used;
    uint32_t reserved;
    uintptr_t pages;
    uint64_t free_head;
    uintptr_t slots;
    uint32_t mask;
    uint32_t padding;
};
static_assert(sizeof(RawVehiclePool) == 0x38);
static_assert(offsetof(RawVehiclePool, slots) == 0x28);

uint32_t seh_submit_vehicle_create(uintptr_t base,
                                   VehicleCreateRequest* req,
                                   int* out_status) noexcept {
    alignas(16) uintptr_t empty_callbacks[12]{};
#if defined(_MSC_VER)
    __try {
#endif
        const auto submit_fn =
            reinterpret_cast<uint32_t (*)(VehicleCreateRequest*, const void*, int*)>(
                base + kRvaVehicleCreateSubmit);
        return submit_fn(req, empty_callbacks, out_status);
#if defined(_MSC_VER)
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out_status = -1;
        return 0xFFFFFFFFu;
    }
#endif
}

vise::NativeHandle seh_entity_to_guid(uintptr_t base, uintptr_t entity_ptr) noexcept {
    alignas(16) vise::NativeHandle out{};
#if defined(_MSC_VER)
    __try {
#endif
        const auto fn = reinterpret_cast<void (*)(void*, vise::NativeHandle*, int)>(
            base + kRvaEntityToGuid);
        fn(reinterpret_cast<void*>(entity_ptr), &out, 2);
        return out;
#if defined(_MSC_VER)
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return {};
    }
#endif
}

uintptr_t seh_resolve_entity(uintptr_t base, uintptr_t rva, vise::NativeHandle guid) noexcept {
    alignas(16) vise::NativeHandle copy = guid;
#if defined(_MSC_VER)
    __try {
#endif
        const auto fn = reinterpret_cast<uintptr_t (*)(const vise::NativeHandle*)>(base + rva);
        return fn(&copy);
#if defined(_MSC_VER)
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0u;
    }
#endif
}

uintptr_t seh_call_u32_to_ptr(uintptr_t base, uintptr_t rva, uint32_t id) noexcept {
#if defined(_MSC_VER)
    __try {
#endif
        const auto fn = reinterpret_cast<uintptr_t (*)(uint32_t)>(base + rva);
        return fn(id);
#if defined(_MSC_VER)
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0u;
    }
#endif
}

struct alignas(16) WeaponAcquireRequest {
    uint8_t reserved[0x28];
    uint64_t slot_override;
    uint8_t context[0x34];
    uint32_t weapon_key;
    uint32_t source_context;
    uint32_t source_inventory;
    uint32_t reason;
    uint32_t ammo_quantity;
    uint32_t slot_key;
    uint32_t reserved_after_slot;
    uint8_t flags[8];
    uint8_t pad_tail[8];
};
static_assert(offsetof(WeaponAcquireRequest, weapon_key) == 0x64);
static_assert(offsetof(WeaponAcquireRequest, reason) == 0x70);
static_assert(offsetof(WeaponAcquireRequest, flags) == 0x80);
static_assert(sizeof(WeaponAcquireRequest) == 0x90);

bool seh_submit_weapon_acquire(uintptr_t base,
                               vise::NativeHandle ped,
                               uint32_t weapon_key,
                               uint32_t ammo_quantity,
                               uint32_t invalid_tx) noexcept {
    alignas(16) vise::NativeHandle ped_copy = ped;
    WeaponAcquireRequest req{};
    req.slot_override = 0x100000001ULL;
    req.weapon_key = weapon_key;
    req.reason = 0xE5191663u;
    req.ammo_quantity = ammo_quantity;
    req.slot_key = 0xA1212100u;

    alignas(16) uint64_t empty_callback[13]{};
    uint32_t tx = invalid_tx;
#if defined(_MSC_VER)
    __try {
#endif
        const auto resolve_ped =
            reinterpret_cast<void* (*)(const vise::NativeHandle*)>(base + kRvaPedResolve);
        const auto get_inv = reinterpret_cast<void* (*)(uint32_t)>(base + kRvaInventoryById);
        const uintptr_t entity = reinterpret_cast<uintptr_t>(resolve_ped(&ped_copy));
        uint32_t entity_id = 0u;
        if (entity == 0u || !safe_read(entity + 0x9Cu, entity_id)) {
            return false;
        }
        const uintptr_t inv = reinterpret_cast<uintptr_t>(get_inv(entity_id));
        if (inv == 0u) {
            return false;
        }
        const auto submit =
            reinterpret_cast<void (*)(void*, uint32_t*, WeaponAcquireRequest*, void*)>(
                base + kRvaWeaponTxSubmit);
        submit(reinterpret_cast<void*>(inv + 0x190u), &tx, &req, empty_callback);
        return tx != invalid_tx;
#if defined(_MSC_VER)
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
#endif
}

bool seh_read_vehicle_mod_part(uintptr_t base,
                               uint32_t entity_id,
                               uint32_t category_hash,
                               uint32_t* out_part) noexcept {
    *out_part = 0u;
#if defined(_MSC_VER)
    __try {
#endif
        const auto fn = reinterpret_cast<void (*)(uint32_t*, uint32_t, uint32_t)>(
            base + kRvaVehicleModPartGet);
        fn(out_part, entity_id, category_hash);
        return true;
#if defined(_MSC_VER)
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out_part = 0u;
        return false;
    }
#endif
}

bool seh_read_vehicle_plate_text(uintptr_t base,
                                 vise::NativeHandle vehicle,
                                 char out_buf[9]) noexcept {
    std::memset(out_buf, 0, 9u);
    alignas(16) vise::NativeHandle veh_copy = vehicle;
#if defined(_MSC_VER)
    __try {
#endif
        const auto resolve_veh =
            reinterpret_cast<uintptr_t (*)(const vise::NativeHandle*)>(base + kRvaVehicleResolve);
        const auto get_c16 =
            reinterpret_cast<uintptr_t (*)(uint32_t)>(base + kRvaVehicleVisualC16);
        const auto get_plate_data =
            reinterpret_cast<uintptr_t (*)(void*)>(base + kRvaGetPlateData);
        const auto get_plate_text =
            reinterpret_cast<const char* (*)(void*)>(base + kRvaGetPlateText);

        const uintptr_t veh_ptr = resolve_veh(&veh_copy);
        uint32_t ecs_handle = 0u;
        if (veh_ptr == 0u || !safe_read(veh_ptr + 0x9Cu, ecs_handle) || ecs_handle == 0u) {
            return false;
        }
        const uintptr_t c16 = get_c16(ecs_handle);
        uintptr_t tagged_owner = 0u;
        if (c16 == 0u || !safe_read(c16 + 0x08u, tagged_owner) || tagged_owner == 0u) {
            return false;
        }
        const uintptr_t plate_data = get_plate_data(reinterpret_cast<void*>(tagged_owner));
        if (plate_data == 0u || !is_readable_region(plate_data, 0x90u)) {
            return false;
        }
        const char* decoded = get_plate_text(reinterpret_cast<void*>(plate_data));
        if (decoded == nullptr || !is_readable_region(reinterpret_cast<uintptr_t>(decoded), 8u)) {
            return false;
        }
        for (size_t i = 0u; i < kMaxPlateTextLen; ++i) {
            const char c = decoded[i];
            if (c == '\0') {
                break;
            }
            out_buf[i] = c;
        }
        out_buf[kMaxPlateTextLen] = '\0';
        return true;
#if defined(_MSC_VER)
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        std::memset(out_buf, 0, 9u);
        return false;
    }
#endif
}

bool seh_set_vehicle_plate_text(uintptr_t base,
                                vise::NativeHandle vehicle,
                                const char* sanitized_text,
                                char out_decoded[9]) noexcept {
    std::memset(out_decoded, 0, 9u);
    alignas(16) vise::NativeHandle veh_copy = vehicle;
#if defined(_MSC_VER)
    __try {
#endif
        const auto resolve_veh =
            reinterpret_cast<uintptr_t (*)(const vise::NativeHandle*)>(base + kRvaVehicleResolve);
        const auto get_c16 =
            reinterpret_cast<uintptr_t (*)(uint32_t)>(base + kRvaVehicleVisualC16);
        const auto get_plate_data =
            reinterpret_cast<uintptr_t (*)(void*)>(base + kRvaGetPlateData);
        const auto set_plate_text =
            reinterpret_cast<int (*)(void*, const char*, int, int)>(base + kRvaSetPlateText);
        const auto apply_plate_shader =
            reinterpret_cast<void (*)(void*, void*)>(base + kRvaApplyPlateShader);
        const auto get_mod_comp =
            reinterpret_cast<uintptr_t (*)(uint32_t)>(base + kRvaVehicleModCompC1E);
        const auto get_plate_text =
            reinterpret_cast<const char* (*)(void*)>(base + kRvaGetPlateText);

        const uintptr_t veh_ptr = resolve_veh(&veh_copy);
        uint32_t ecs_handle = 0u;
        if (veh_ptr == 0u || !safe_read(veh_ptr + 0x9Cu, ecs_handle) || ecs_handle == 0u) {
            return false;
        }
        const uintptr_t c16 = get_c16(ecs_handle);
        uintptr_t tagged_owner = 0u;
        if (c16 == 0u || !safe_read(c16 + 0x08u, tagged_owner) || tagged_owner == 0u) {
            return false;
        }
        const uintptr_t plate_data = get_plate_data(reinterpret_cast<void*>(tagged_owner));
        if (plate_data == 0u || !is_readable_region(plate_data, 0x90u)) {
            return false;
        }

        // Encode ASCII -> font glyphs (centered in 8 chars) and upload to vehicle plate shaders.
        (void)set_plate_text(reinterpret_cast<void*>(plate_data), sanitized_text, 0,
                             static_cast<int>(kMaxPlateTextLen));
        apply_plate_shader(reinterpret_cast<void*>(tagged_owner), reinterpret_cast<void*>(plate_data));

        // Decode back from CPlateData and mirror 8 bytes into CVehicleModComponent + 0x508.
        const char* decoded = get_plate_text(reinterpret_cast<void*>(plate_data));
        if (decoded != nullptr && is_readable_region(reinterpret_cast<uintptr_t>(decoded), 8u)) {
            std::memcpy(out_decoded, decoded, kMaxPlateTextLen);
            out_decoded[kMaxPlateTextLen] = '\0';
            const uintptr_t mod_comp = get_mod_comp(ecs_handle);
            if (mod_comp != 0u && safe_write_bytes(mod_comp + 0x508u, decoded, kMaxPlateTextLen)) {
                uint8_t dirty_flags = 0u;
                if (safe_read(mod_comp + 0x510u, dirty_flags)) {
                    (void)safe_write(mod_comp + 0x510u, static_cast<uint8_t>(dirty_flags | 1u));
                }
            }
        }
        return true;
#if defined(_MSC_VER)
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        std::memset(out_decoded, 0, 9u);
        return false;
    }
#endif
}

bool read_raw_vehicle_pool(uintptr_t base, RawVehiclePool& out) noexcept {
    uintptr_t pool_ptr = 0u;
    if (!safe_read(base + kRvaVehiclePoolPtr, pool_ptr) || pool_ptr == 0u) {
        return false;
    }
    if (!safe_read(pool_ptr, out)) {
        return false;
    }
    return out.storage != 0u && out.slots != 0u && out.stride == 0x100u &&
           out.capacity > 0u && out.capacity <= 16384u && out.mask == 0x1FFFFu;
}

bool read_raw_ped_pool(uintptr_t base, RawVehiclePool& out) noexcept {
    uintptr_t pool_ptr = 0u;
    if (!safe_read(base + kRvaPedPoolPtr, pool_ptr) || pool_ptr < 0x10000u) {
        return false;
    }
    if (!safe_read(pool_ptr, out)) {
        return false;
    }
    return out.storage >= 0x10000u && out.slots >= 0x10000u &&
           out.stride >= 0x40u && out.stride <= 0x4000u &&
           out.capacity > 0u && out.capacity <= 16384u && out.mask != 0u;
}

struct RawOutfitCatalog {
    uintptr_t vtable;         // +0x00
    uint32_t  capacity;       // +0x08
    uint32_t  count;          // +0x0C
    uintptr_t dense_array;    // +0x10
    uint32_t  swiss_groups_n; // +0x18
    uint32_t  pad1c;          // +0x1C
    uintptr_t swiss_groups;   // +0x20
    uint8_t   is_ready;       // +0x28
    uint8_t   pad29[7];       // +0x29
};
static_assert(sizeof(RawOutfitCatalog) == 0x30u);
static_assert(offsetof(RawOutfitCatalog, dense_array) == 0x10u);
static_assert(offsetof(RawOutfitCatalog, swiss_groups_n) == 0x18u);
static_assert(offsetof(RawOutfitCatalog, swiss_groups) == 0x20u);
static_assert(offsetof(RawOutfitCatalog, is_ready) == 0x28u);

bool finite_vec3(vise::Vec3 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

} // namespace

uintptr_t game_image_base() noexcept {
    const uintptr_t cached = g_cached_base.load(std::memory_order_acquire);
    if (cached != 0u && check_pe_matches_scarlett(cached)) {
        return cached;
    }

    uintptr_t cursor = 0x10000u;
    MEMORY_BASIC_INFORMATION mbi{};
    while (VirtualQuery(reinterpret_cast<const void*>(cursor), &mbi, sizeof(mbi)) != 0u) {
        const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t next = base + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT &&
            mbi.AllocationBase == mbi.BaseAddress &&
            (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0u &&
            mbi.RegionSize >= sizeof(IMAGE_DOS_HEADER)) {
            if (check_pe_matches_scarlett(base)) {
                g_cached_base.store(base, std::memory_order_release);
                return base;
            }
        }
        if (next <= cursor) {
            break;
        }
        cursor = next;
    }

    return 0u;
}

bool is_exec_rva(uintptr_t rva) noexcept {
    const uintptr_t base = game_image_base();
    if (base == 0u || rva >= kScarlettImageSize) {
        return false;
    }
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(base + rva), &mbi, sizeof(mbi))) {
        return false;
    }
    constexpr DWORD kExecMask =
        PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    return mbi.State == MEM_COMMIT &&
           mbi.AllocationBase == reinterpret_cast<void*>(base) &&
           (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0u &&
           (mbi.Protect & kExecMask) != 0u;
}

// ---------------------------------------------------------------------------
// Player Currency Buckets (Wallet / Bank / Stash)
// ---------------------------------------------------------------------------

bool read_cash_bucket(CashBucket bucket, int64_t& out_amount) noexcept {
    out_amount = 0;
    const uintptr_t base = game_image_base();
    if (base == 0u ||
        !is_exec_rva(kRvaLocalPlayerInventory) ||
        !is_exec_rva(kRvaItemDefLookup) ||
        !is_exec_rva(kRvaInventoryForEach) ||
        !is_exec_rva(kRvaInventoryFindFirst)) {
        return false;
    }
    InventoryItemLayout* item = nullptr;
    if (!seh_find_cash_item(base, cash_bucket_pathset_hash(bucket), &item) || item == nullptr) {
        return false;
    }
    const uintptr_t qty_addr =
        reinterpret_cast<uintptr_t>(item) + offsetof(InventoryItemLayout, quantity);
    return safe_read(qty_addr, out_amount);
}

bool read_cash_bucket_native(const natives::Invoker& inv,
                             vise::NativeHandle ped,
                             CashBucket bucket,
                             int64_t& out_amount) noexcept {
    out_amount = 0;
    if (!inv.ready() || !ped.valid()) {
        return false;
    }
    const int32_t inv_id = inv.call<int32_t>(natives::hash::INVENTORY_GET_INVENTORY_ID_FROM_PED, ped);
    if (inv_id == -1 || inv_id == 0) {
        return false;
    }
    vise::NativeCall nc{};
    nc.push_i32(inv_id);
    nc.push_u32(kCurrencyCashHash);
    nc.push_u32(cash_bucket_pathset_hash(bucket));
    if (!inv.call_raw(natives::hash::INVENTORY_GET_ITEM_QUANTITY_IN_PATHSET, nc)) {
        return false;
    }
    out_amount = static_cast<int64_t>(nc.return_u64());
    return true;
}

bool set_cash_bucket(CashBucket bucket, int64_t new_amount, int64_t& out_actual) noexcept {
    out_actual = 0;
    const uintptr_t base = game_image_base();
    if (base == 0u ||
        !is_exec_rva(kRvaLocalPlayerInventory) ||
        !is_exec_rva(kRvaItemDefLookup) ||
        !is_exec_rva(kRvaInventoryForEach) ||
        !is_exec_rva(kRvaInventoryFindFirst)) {
        return false;
    }
    InventoryItemLayout* item = nullptr;
    if (!seh_find_cash_item(base, cash_bucket_pathset_hash(bucket), &item) || item == nullptr) {
        return false;
    }
    const int64_t clamped = std::clamp<int64_t>(new_amount, 0, kMaxCashBalance);
    const uintptr_t qty_addr =
        reinterpret_cast<uintptr_t>(item) + offsetof(InventoryItemLayout, quantity);
    if (!safe_write(qty_addr, clamped)) {
        return false;
    }
    return safe_read(qty_addr, out_actual) && out_actual == clamped;
}

bool add_cash_bucket(CashBucket bucket, int64_t delta, int64_t& out_actual) noexcept {
    int64_t current = 0;
    if (!read_cash_bucket(bucket, current)) {
        return false;
    }
    const int64_t clamped_current = std::clamp<int64_t>(current, 0, kMaxCashBalance);
    int64_t target = 0;
    if (delta > 0 && clamped_current > kMaxCashBalance - delta) {
        target = kMaxCashBalance;
    } else if (delta < 0 && clamped_current < -delta) {
        target = 0;
    } else {
        target = std::clamp<int64_t>(clamped_current + delta, 0, kMaxCashBalance);
    }
    return set_cash_bucket(bucket, target, out_actual);
}

bool read_wallet_cash(int64_t& out_amount) noexcept {
    return read_cash_bucket(CashBucket::Wallet, out_amount);
}

bool set_wallet_cash(int64_t new_amount, int64_t& out_actual) noexcept {
    return set_cash_bucket(CashBucket::Wallet, new_amount, out_actual);
}

bool add_wallet_cash(int64_t delta, int64_t& out_actual) noexcept {
    return add_cash_bucket(CashBucket::Wallet, delta, out_actual);
}

// ---------------------------------------------------------------------------
// Vehicle Spawner
// ---------------------------------------------------------------------------

bool vehicle_spawner_ready() noexcept {
    const uintptr_t base = game_image_base();
    return base != 0u && is_exec_rva(kRvaVehicleCreateSubmit) && is_exec_rva(kRvaEntityToGuid);
}

bool snapshot_vehicle_pool(VehiclePoolSnapshot& out) noexcept {
    out = {};
    const uintptr_t base = game_image_base();
    RawVehiclePool raw{};
    if (base == 0u || !read_raw_vehicle_pool(base, raw)) {
        return false;
    }
    out.storage = raw.storage;
    out.stride = raw.stride;
    out.capacity = raw.capacity;
    out.slots = raw.slots;
    out.mask = raw.mask;
    out.states.resize(raw.capacity);
    return safe_read_bytes(raw.slots, out.states.data(),
                           out.states.size() * sizeof(uint32_t));
}

bool submit_vehicle_create(uint64_t model_hash,
                           vise::Vec3 pos,
                           float heading_rad,
                           uint32_t& out_request_id,
                           int& out_status) noexcept {
    out_request_id = 0xFFFFFFFFu;
    out_status = -1;
    const uintptr_t base = game_image_base();
    if (base == 0u || !is_exec_rva(kRvaVehicleCreateSubmit) || model_hash == 0u) {
        return false;
    }

    VehicleCreateRequest req{};
    req.model = model_hash;
    req.region = -1;
    req.position = {pos.x, pos.y, pos.z, 0.0f};
    req.heading = heading_rad;
    req.flags[0x3Au - 0x38u] = 1u;
    req.flags[0x45u - 0x38u] = 1u;
    req.placement_radius = 3.0f;
    req.mod_capacity = 9u;
    req.mods = req.inline_mods;
    req.source_index = -1;

    out_request_id = seh_submit_vehicle_create(base, &req, &out_status);
    return out_status == 5 && out_request_id != 0xFFFFFFFFu;
}

int find_spawned_vehicle(const natives::Invoker& inv,
                         const VehiclePoolSnapshot& before,
                         uint64_t model_hash,
                         vise::Vec3 target_pos,
                         vise::NativeHandle& out_vehicle) noexcept {
    out_vehicle = {};
    const uintptr_t base = game_image_base();
    RawVehiclePool raw{};
    if (base == 0u || !is_exec_rva(kRvaEntityToGuid) || !read_raw_vehicle_pool(base, raw)) {
        return -1;
    }
    if (raw.storage != before.storage || raw.slots != before.slots ||
        raw.capacity != before.capacity || before.states.size() != raw.capacity) {
        return -1;
    }

    std::vector<uint32_t> after(raw.capacity);
    if (!safe_read_bytes(raw.slots, after.data(), after.size() * sizeof(uint32_t))) {
        return -1;
    }

    int matches = 0;
    for (size_t i = 0; i < after.size(); ++i) {
        if (after[i] == before.states[i] || (after[i] & raw.mask) == raw.mask) {
            // Note: in Scarlett vehicle pool, active/allocated slot transitions change the slot word.
            // Check both occupied and newly-written slots matching type==2 and model_hash.
        }
        if (after[i] == before.states[i]) {
            continue;
        }
        const uintptr_t entity_addr = raw.storage + i * raw.stride;
        uint8_t ent_type = 0u;
        uintptr_t archetype = 0u;
        uint64_t ent_model = 0u;
        if (!safe_read(entity_addr + 0x30u, ent_type) || ent_type != 2u ||
            !safe_read(entity_addr + 0x20u, archetype) || archetype == 0u ||
            !safe_read(archetype + 0x60u, ent_model) || ent_model != model_hash) {
            continue;
        }

        const auto guid = seh_entity_to_guid(base, entity_addr);
        if (!guid.valid() || !inv.call<bool>(natives::hash::DOES_ENTITY_EXIST, guid)) {
            continue;
        }

        const auto pos = inv.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, guid, true);
        if (!finite_vec3(pos)) {
            continue;
        }
        const float dist = std::hypot(pos.x - target_pos.x,
                                      pos.y - target_pos.y,
                                      pos.z - target_pos.z);
        if (dist > 25.0f) {
            continue;
        }

        out_vehicle = guid;
        if (++matches > 1) {
            return 2;
        }
    }
    return matches;
}

bool find_nearest_empty_vehicle(const natives::Invoker& inv,
                                vise::Vec3 player_pos,
                                float max_distance,
                                vise::NativeHandle& out_vehicle) noexcept {
    out_vehicle = {};
    const uintptr_t base = game_image_base();
    RawVehiclePool raw{};
    if (base == 0u || !is_exec_rva(kRvaEntityToGuid) || !read_raw_vehicle_pool(base, raw)) {
        return false;
    }

    std::vector<uint32_t> states(raw.capacity);
    if (!safe_read_bytes(raw.slots, states.data(), states.size() * sizeof(uint32_t))) {
        return false;
    }

    float best_dist = max_distance;
    bool found = false;
    for (size_t i = 0; i < states.size(); ++i) {
        if ((states[i] & raw.mask) == raw.mask) {
            continue;
        }
        const uintptr_t entity_addr = raw.storage + i * raw.stride;
        uint8_t ent_type = 0u;
        if (!safe_read(entity_addr + 0x30u, ent_type) || ent_type != 2u) {
            continue;
        }

        const auto guid = seh_entity_to_guid(base, entity_addr);
        if (!guid.valid() || !inv.call<bool>(natives::hash::DOES_ENTITY_EXIST, guid)) {
            continue;
        }

        const auto pos = inv.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, guid, true);
        if (!finite_vec3(pos)) {
            continue;
        }
        const float dist = std::hypot(pos.x - player_pos.x,
                                      pos.y - player_pos.y,
                                      pos.z - player_pos.z);
        if (dist > best_dist) {
            continue;
        }

        uintptr_t archetype = 0u;
        uint64_t ent_model = 0u;
        if (!safe_read(entity_addr + 0x20u, archetype) || archetype == 0u ||
            !safe_read(archetype + 0x60u, ent_model) || ent_model == 0u ||
            !inv.call<bool>(natives::hash::IS_MODEL_VALID, ent_model) ||
            !inv.call<bool>(natives::hash::IS_MODEL_A_VEHICLE, ent_model)) {
            continue;
        }

        const auto driver = inv.call<vise::NativeHandle>(
            natives::hash::GET_PED_IN_VEHICLE_SEAT, guid, static_cast<int32_t>(-1));
        if (driver.valid()) {
            continue;
        }

        best_dist = dist;
        out_vehicle = guid;
        found = true;
    }
    return found;
}

void unlock_and_clear_hotwire(const natives::Invoker& inv,
                              vise::NativeHandle vehicle) noexcept {
    if (!inv.ready() || !vehicle.valid()) {
        return;
    }
    inv.call<void>(natives::hash::SET_VEHICLE_DOORS_LOCKED, vehicle, static_cast<int32_t>(1));
    inv.call<void>(natives::hash::SET_VEHICLE_HOTWIRE_A, vehicle, false);
    inv.call<void>(natives::hash::SET_VEHICLE_HOTWIRE_B, vehicle, false);
}

// ---------------------------------------------------------------------------
// Single-Weapon Acquisition
// ---------------------------------------------------------------------------

bool weapon_acquire_ready() noexcept {
    const uintptr_t base = game_image_base();
    return base != 0u &&
           is_exec_rva(kRvaPedResolve) &&
           is_exec_rva(kRvaInventoryById) &&
           is_exec_rva(kRvaWeaponTxSubmit);
}

bool submit_weapon_acquire(vise::NativeHandle ped,
                           uint32_t weapon_key,
                           uint32_t ammo_quantity) noexcept {
    const uintptr_t base = game_image_base();
    if (base == 0u || !ped.valid() || weapon_key == 0u || !weapon_acquire_ready()) {
        return false;
    }
    uint32_t invalid_tx = 0u;
    if (!safe_read(base + kRvaWeaponInvalidTx, invalid_tx)) {
        return false;
    }
    return seh_submit_weapon_acquire(base, ped, weapon_key, ammo_quantity, invalid_tx);
}

// ---------------------------------------------------------------------------
// Safe Entity Visibility (preserves neighboring component bit 0x02)
// ---------------------------------------------------------------------------

bool set_entity_visibility_safe(const natives::Invoker& inv,
                                vise::NativeHandle entity,
                                bool visible) noexcept {
    if (!inv.ready() || !entity.valid()) {
        return false;
    }
    if (!visible) {
        // Verified 1.0.2.1 free-roam invisibility (credited to joeplenty/menyoo-dx12):
        // SET_ENTITY_ALPHA(entity, 0, false) reliably hides both player peds and vehicles.
        inv.call<void>(natives::hash::SET_ENTITY_ALPHA, entity, static_cast<int32_t>(0), false);
    } else {
        inv.call<void>(natives::hash::RESET_ENTITY_ALPHA, entity);
        inv.call<void>(natives::hash::SET_ENTITY_VISIBLE_REAL, entity, true, true);
    }
    return true;
}

bool apply_player_reset_flags(vise::NativeHandle ped, uint8_t flag_mask) noexcept {
    if (!ped.valid() || flag_mask == 0u) {
        return false;
    }
    constexpr uintptr_t kRvaGetPlayerInfoByEntId = 0x00D01E10u; // callee of 0x020A0320
    const uintptr_t base = game_image_base();
    if (base == 0u || !is_exec_rva(kRvaEntityResolve) || !is_exec_rva(kRvaGetPlayerInfoByEntId)) {
        return false;
    }
    const uintptr_t ent_ptr = seh_resolve_entity(base, kRvaEntityResolve, ped);
    uint32_t entity_id = 0u;
    if (ent_ptr == 0u || !safe_read(ent_ptr + 0x9Cu, entity_id)) {
        return false;
    }
    const uintptr_t player_info = seh_call_u32_to_ptr(base, kRvaGetPlayerInfoByEntId, entity_id);
    if (player_info < 0x10000u) {
        return false;
    }
    uint8_t cur = 0u;
    if (!safe_read(player_info + 0x14u, cur)) {
        return false;
    }
    return safe_write(player_info + 0x14u, static_cast<uint8_t>(cur | flag_mask));
}

// ---------------------------------------------------------------------------
// Protagonist Switch In-Progress Flag (g_bPlayerSwitchInProgress @ 0x0A9515A0)
// ---------------------------------------------------------------------------

bool read_player_switch_in_progress(uint8_t& out_in_progress) noexcept {
    out_in_progress = 0u;
    const uintptr_t base = game_image_base();
    if (base == 0u) {
        return false;
    }
    return safe_read(base + kRvaPlayerSwitchInProg, out_in_progress);
}

// ---------------------------------------------------------------------------
// Vehicle Mod / Nitrous Part Query
// ---------------------------------------------------------------------------

bool read_vehicle_mod_part(vise::NativeHandle vehicle,
                           uint32_t category_hash,
                           uint32_t& out_part_hash) noexcept {
    out_part_hash = 0u;
    const uintptr_t base = game_image_base();
    if (base == 0u || !vehicle.valid() ||
        !is_exec_rva(kRvaEntityResolve) ||
        !is_exec_rva(kRvaVehicleModComp) ||
        !is_exec_rva(kRvaVehicleModPartGet)) {
        return false;
    }
    const uintptr_t ent_ptr = seh_resolve_entity(base, kRvaEntityResolve, vehicle);
    uint32_t entity_id = 0u;
    if (ent_ptr == 0u || !safe_read(ent_ptr + 0x9Cu, entity_id)) {
        return false;
    }
    if (seh_call_u32_to_ptr(base, kRvaVehicleModComp, entity_id) == 0u) {
        return false;
    }
    return seh_read_vehicle_mod_part(base, entity_id, category_hash, &out_part_hash);
}

// ---------------------------------------------------------------------------
// Verified 1.0.2.1 Vehicle Paints, Window Tints & Cosmetic Trait Enumerators
// ---------------------------------------------------------------------------

bool find_closest_paint_mod_item(const std::vector<PaintModItem>& items,
                                 uint8_t target_r,
                                 uint8_t target_g,
                                 uint8_t target_b,
                                 uint32_t preferred_slot_hash,
                                 uint32_t& out_mod_item_hash) noexcept {
    out_mod_item_hash = 0u;
    if (items.empty()) {
        return false;
    }

    auto search_pass = [&](bool require_slot) -> bool {
        uint64_t best_dist_sq = std::numeric_limits<uint64_t>::max();
        uint32_t best_hash = 0u;
        bool found = false;
        for (const auto& item : items) {
            if (item.mod_item_hash == 0u) {
                continue;
            }
            if (require_slot && preferred_slot_hash != 0u && item.slot_hash != preferred_slot_hash) {
                continue;
            }
            const int64_t dr = static_cast<int64_t>(item.r) - static_cast<int64_t>(target_r);
            const int64_t dg = static_cast<int64_t>(item.g) - static_cast<int64_t>(target_g);
            const int64_t db = static_cast<int64_t>(item.b) - static_cast<int64_t>(target_b);
            const uint64_t dist_sq = static_cast<uint64_t>(dr * dr + dg * dg + db * db);
            if (!found || dist_sq < best_dist_sq) {
                best_dist_sq = dist_sq;
                best_hash = item.mod_item_hash;
                found = true;
            }
        }
        if (found) {
            out_mod_item_hash = best_hash;
        }
        return found;
    };

    if (preferred_slot_hash != 0u && search_pass(true)) {
        return true;
    }
    return search_pass(false);
}

std::vector<uint32_t> enumerate_trait_mod_items(uint32_t trait_id) noexcept {
    std::vector<uint32_t> out;
    const uintptr_t base = game_image_base();
    if (base == 0u) {
        return out;
    }

    uintptr_t cat_ptr = 0u;
    uintptr_t db_base = 0u;
    if (!safe_read(base + kRvaModItemCatalog, cat_ptr) || cat_ptr < 0x10000u ||
        !safe_read(base + kRvaItemDatabaseBase, db_base) || db_base < 0x10000u) {
        return out;
    }

    uint32_t count = 0u;
    uintptr_t offsets_ptr = 0u;
    if (!safe_read(cat_ptr + 0x14u, count) || count == 0u || count > 32768u ||
        !safe_read(cat_ptr + 0x18u, offsets_ptr) || offsets_ptr < 0x10000u) {
        return out;
    }

    try {
        for (uint32_t i = 0u; i < count; ++i) {
            uint32_t rel_off = 0u;
            if (!safe_read(offsets_ptr + static_cast<uintptr_t>(i) * sizeof(uint32_t), rel_off) ||
                rel_off == 0u) {
                continue;
            }
            const uintptr_t item_ptr = db_base + static_cast<uintptr_t>(rel_off);
            uint8_t valid_flag = 0u;
            if (!safe_read(item_ptr + 0x19u, valid_flag) || valid_flag != 1u) {
                continue;
            }
            uint32_t total = 0u;
            uint8_t start = 0u;
            uint8_t id_off_units = 0u;
            uintptr_t trait_base = 0u;
            if (!safe_read(item_ptr + 0x2Cu, total) ||
                !safe_read(item_ptr + 0x70u, start) ||
                !safe_read(item_ptr + 0x71u, id_off_units) ||
                !safe_read(item_ptr + 0x50u, trait_base) ||
                trait_base < 0x10000u) {
                continue;
            }
            if (total <= start || (total - start) > 64u) {
                continue;
            }
            const uint32_t n = total - start;
            const uintptr_t trait_arr = trait_base + static_cast<uintptr_t>(id_off_units) * 4u;
            bool has_trait = false;
            for (uint32_t t = 0u; t < n; ++t) {
                uint32_t tid = 0u;
                if (!safe_read(trait_arr + static_cast<uintptr_t>(t) * sizeof(uint32_t), tid)) {
                    break;
                }
                if (tid == trait_id) {
                    has_trait = true;
                    break;
                }
            }
            if (!has_trait) {
                continue;
            }
            uint32_t mod_hash = 0u;
            if (safe_read(item_ptr + 0x20u, mod_hash) && mod_hash != 0u) {
                out.push_back(mod_hash);
            }
        }
    } catch (...) {
        out.clear();
    }
    return out;
}

std::vector<PaintModItem> enumerate_paint_mod_items(const natives::Invoker& inv) noexcept {
    std::vector<PaintModItem> out;
    if (!inv.ready()) {
        return out;
    }
    const std::vector<uint32_t> hashes = enumerate_trait_mod_items(kTraitPaint);
    try {
        out.reserve(hashes.size());
        for (uint32_t mod_hash : hashes) {
            int32_t r = 0;
            int32_t g = 0;
            int32_t b = 0;
            if (!inv.call<bool>(natives::hash::GET_PURCHASABLE_PAINT_RGB, mod_hash, &r, &g, &b)) {
                continue;
            }
            const uint32_t slot = inv.call<uint32_t>(natives::hash::GET_VEHICLE_MOD_ITEM_SLOT, mod_hash);
            PaintModItem item{};
            item.mod_item_hash = mod_hash;
            item.slot_hash = (slot == 0xFFFFFFFFu) ? 0u : slot;
            item.r = static_cast<uint8_t>(std::clamp(r, 0, 255));
            item.g = static_cast<uint8_t>(std::clamp(g, 0, 255));
            item.b = static_cast<uint8_t>(std::clamp(b, 0, 255));
            out.push_back(item);
        }
    } catch (...) {
        out.clear();
    }
    return out;
}

// ---------------------------------------------------------------------------
// Custom License Plate Text Pipeline (CPlateData, max 8 chars)
// ---------------------------------------------------------------------------

std::string sanitize_plate_text(std::string_view raw) {
    std::string filtered;
    filtered.reserve(std::min(raw.size(), kMaxPlateTextLen));

    for (unsigned char ch : raw) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<unsigned char>(ch - ('a' - 'A'));
        }
        const bool is_alpha = (ch >= 'A' && ch <= 'Z');
        const bool is_digit = (ch >= '0' && ch <= '9');
        const bool is_space = (ch == ' ');
        if (!is_alpha && !is_digit && !is_space) {
            continue;
        }
        if (is_space && filtered.empty()) {
            continue;
        }
        filtered.push_back(static_cast<char>(ch));
        if (filtered.size() >= kMaxPlateTextLen) {
            break;
        }
    }

    while (!filtered.empty() && filtered.back() == ' ') {
        filtered.pop_back();
    }
    return filtered;
}

bool plate_writer_ready() noexcept {
    const uintptr_t base = game_image_base();
    return base != 0u &&
           is_exec_rva(kRvaVehicleResolve) &&
           is_exec_rva(kRvaVehicleVisualC16) &&
           is_exec_rva(kRvaGetPlateData) &&
           is_exec_rva(kRvaSetPlateText) &&
           is_exec_rva(kRvaApplyPlateShader) &&
           is_exec_rva(kRvaVehicleModCompC1E) &&
           is_exec_rva(kRvaGetPlateText);
}

bool read_vehicle_plate_text(vise::NativeHandle vehicle, std::string& out_text) noexcept {
    out_text.clear();
    const uintptr_t base = game_image_base();
    if (base == 0u || !vehicle.valid() ||
        !is_exec_rva(kRvaVehicleResolve) ||
        !is_exec_rva(kRvaVehicleVisualC16) ||
        !is_exec_rva(kRvaGetPlateData) ||
        !is_exec_rva(kRvaGetPlateText)) {
        return false;
    }
    char raw_buf[9]{};
    if (!seh_read_vehicle_plate_text(base, vehicle, raw_buf)) {
        return false;
    }
    try {
        out_text = sanitize_plate_text(raw_buf);
    } catch (...) {
        out_text.clear();
        return false;
    }
    return !out_text.empty();
}

bool set_vehicle_plate_text(vise::NativeHandle vehicle,
                            std::string_view raw_text,
                            std::string* out_applied) noexcept {
    if (out_applied != nullptr) {
        out_applied->clear();
    }
    std::string sanitized;
    try {
        sanitized = sanitize_plate_text(raw_text);
    } catch (...) {
        return false;
    }
    if (sanitized.empty() || !vehicle.valid() || !plate_writer_ready()) {
        return false;
    }
    const uintptr_t base = game_image_base();
    if (base == 0u) {
        return false;
    }
    char decoded_buf[9]{};
    if (!seh_set_vehicle_plate_text(base, vehicle, sanitized.c_str(), decoded_buf)) {
        return false;
    }
    if (out_applied != nullptr) {
        try {
            std::string trimmed = sanitize_plate_text(decoded_buf);
            *out_applied = trimmed.empty() ? sanitized : std::move(trimmed);
        } catch (...) {
            out_applied->clear();
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Loaded Weather Table
// ---------------------------------------------------------------------------

std::vector<uint32_t> read_loaded_weather_hashes() noexcept {
    std::vector<uint32_t> out;
    const uintptr_t base = game_image_base();
    if (base == 0u) {
        return out;
    }
    uint32_t count = 0u;
    uintptr_t table = 0u;
    if (!safe_read(base + kRvaWeatherCount, count) || count == 0u || count > 512u ||
        !safe_read(base + kRvaWeatherTable, table) || table == 0u) {
        return out;
    }
    out.reserve(count);
    for (uint32_t i = 0u; i < count; ++i) {
        uint32_t h = 0u;
        if (!safe_read(table + static_cast<uintptr_t>(i) * 0x38u, h)) {
            break;
        }
        if (h != 0u && std::find(out.begin(), out.end(), h) == out.end()) {
            out.push_back(h);
        }
    }
    return out;
}

bool read_weather_frozen_flag(uint8_t& out_frozen) noexcept {
    out_frozen = 0u;
    const uintptr_t base = game_image_base();
    return base != 0u && safe_read(base + kRvaWeatherFrozen, out_frozen);
}

// ---------------------------------------------------------------------------
// Ped ModelInfo Lookup (binary-verified 1.0.2.1 CModelInfo 0x076D5C98..0x076D5CC0)
// ---------------------------------------------------------------------------

uint64_t pick_loaded_ped_model_hash64(size_t pick_index) noexcept {
    const uintptr_t base = game_image_base();
    if (base == 0u) {
        return 0u;
    }
    uintptr_t slot_base = 0u;
    uint32_t stride = 0u;
    uint32_t max_slots = 0u;
    uintptr_t bitmap = 0u;
    if (!safe_read(base + 0x076D5C98u, slot_base) ||
        !safe_read(base + 0x076D5CA0u, stride) ||
        !safe_read(base + 0x076D5CA8u, max_slots) ||
        !safe_read(base + 0x076D5CC0u, bitmap)) {
        return 0u;
    }
    if (slot_base == 0u || stride == 0u || bitmap == 0u || max_slots == 0u || max_slots > 0x3FFFFFu) {
        return 0u;
    }

    uint64_t first = 0u;
    size_t seen = 0u;
    for (uint32_t s = 0u; s < max_slots; ++s) {
        uint8_t byte_val = 0u;
        if (!safe_read(bitmap + static_cast<uintptr_t>(s >> 3u), byte_val)) {
            break;
        }
        if (((byte_val >> (s & 7u)) & 1u) == 0u) {
            continue;
        }
        uintptr_t info = 0u;
        if (!safe_read(slot_base + static_cast<uintptr_t>(s) * stride, info) || info == 0u) {
            continue;
        }
        uint8_t type_byte = 0u;
        if (!safe_read(info + 0x99u, type_byte) || (type_byte & 0x07u) != 6u) {
            continue;
        }
        uint64_t h = 0u;
        if (!safe_read(info + 0x60u, h) || h == 0u) {
            continue;
        }
        if (first == 0u) {
            first = h;
        }
        if (seen++ == pick_index) {
            return h;
        }
    }
    return first;
}

std::vector<LiveModelEntry> enumerate_loaded_ped_models(size_t max_entries) noexcept {
    std::vector<LiveModelEntry> out;
    if (max_entries == 0u) {
        return out;
    }
    const uintptr_t base = game_image_base();
    if (base == 0u) {
        return out;
    }
    uintptr_t slot_base = 0u;
    uint32_t stride = 0u;
    uint32_t max_slots = 0u;
    uintptr_t bitmap = 0u;
    if (!safe_read(base + kRvaModelSlotArray, slot_base) ||
        !safe_read(base + kRvaModelSlotStride, stride) ||
        !safe_read(base + kRvaModelMaxSlots, max_slots) ||
        !safe_read(base + kRvaModelOccupiedBitmap, bitmap)) {
        return out;
    }
    if (slot_base < 0x10000u || stride == 0u || stride > 0x1000u ||
        bitmap < 0x10000u || max_slots == 0u || max_slots > 0x3FFFFFu) {
        return out;
    }

    try {
        std::unordered_set<uint64_t> seen;
        seen.reserve(std::min<size_t>(max_entries, 1024u));
        for (uint32_t s = 0u; s < max_slots && out.size() < max_entries; ++s) {
            uint8_t byte_val = 0u;
            if (!safe_read(bitmap + static_cast<uintptr_t>(s >> 3u), byte_val)) {
                break;
            }
            if (((byte_val >> (s & 7u)) & 1u) == 0u) {
                continue;
            }
            uintptr_t info = 0u;
            if (!safe_read(slot_base + static_cast<uintptr_t>(s) * stride, info) || info < 0x10000u) {
                continue;
            }
            uint8_t type_byte = 0u;
            if (!safe_read(info + 0x99u, type_byte) || (type_byte & 0x07u) != 6u) {
                continue;
            }
            uint64_t h = 0u;
            if (!safe_read(info + 0x60u, h) || h == 0u) {
                continue;
            }
            if (!seen.insert(h).second) {
                continue;
            }
            const char* known = lookup_known_ped_name(h);
            LiveModelEntry entry{};
            entry.hash64 = h;
            entry.is_known = (known[0] != '\0');
            entry.label = entry.is_known ? std::string(known) : ("Ped " + format_hash64(h));
            out.push_back(std::move(entry));
        }
        std::sort(out.begin(), out.end(), [](const LiveModelEntry& a, const LiveModelEntry& b) {
            if (a.is_known != b.is_known) {
                return a.is_known > b.is_known;
            }
            return a.label < b.label;
        });
    } catch (...) {
        out.clear();
    }
    return out;
}

std::vector<LiveModelEntry> enumerate_loaded_object_models(size_t max_entries) noexcept {
    std::vector<LiveModelEntry> out;
    if (max_entries == 0u) {
        return out;
    }
    const uintptr_t base = game_image_base();
    if (base == 0u) {
        return out;
    }
    uintptr_t slot_base = 0u;
    uint32_t stride = 0u;
    uint32_t max_slots = 0u;
    uintptr_t bitmap = 0u;
    if (!safe_read(base + kRvaModelSlotArray, slot_base) ||
        !safe_read(base + kRvaModelSlotStride, stride) ||
        !safe_read(base + kRvaModelMaxSlots, max_slots) ||
        !safe_read(base + kRvaModelOccupiedBitmap, bitmap)) {
        return out;
    }
    if (slot_base < 0x10000u || stride == 0u || stride > 0x1000u ||
        bitmap < 0x10000u || max_slots == 0u || max_slots > 0x3FFFFFu) {
        return out;
    }

    try {
        std::unordered_set<uint64_t> seen;
        seen.reserve(std::min<size_t>(max_entries, 1024u));
        for (uint32_t s = 0u; s < max_slots && out.size() < max_entries; ++s) {
            uint8_t byte_val = 0u;
            if (!safe_read(bitmap + static_cast<uintptr_t>(s >> 3u), byte_val)) {
                break;
            }
            if (((byte_val >> (s & 7u)) & 1u) == 0u) {
                continue;
            }
            uintptr_t info = 0u;
            if (!safe_read(slot_base + static_cast<uintptr_t>(s) * stride, info) || info < 0x10000u) {
                continue;
            }
            // Binary-verified 1.0.2.1 _IS_THIS_MODEL_AN_OBJECT (0x04482590):
            // checks (info+0x52 & 2) != 0, excluding vehicles (type==5) and peds (type==6).
            uint8_t flags52 = 0u;
            uint8_t type_byte = 0u;
            if (!safe_read(info + 0x52u, flags52) || (flags52 & 0x02u) == 0u ||
                !safe_read(info + 0x99u, type_byte)) {
                continue;
            }
            const uint8_t mi_type = static_cast<uint8_t>(type_byte & 0x07u);
            if (mi_type == 5u || mi_type == 6u) {
                continue;
            }
            uint64_t h = 0u;
            if (!safe_read(info + 0x60u, h) || h == 0u) {
                continue;
            }
            if (!seen.insert(h).second) {
                continue;
            }
            const char* known = lookup_known_prop_name(h);
            LiveModelEntry entry{};
            entry.hash64 = h;
            entry.is_known = (known[0] != '\0');
            entry.label = entry.is_known ? std::string(known) : ("Prop " + format_hash64(h));
            out.push_back(std::move(entry));
        }
        std::sort(out.begin(), out.end(), [](const LiveModelEntry& a, const LiveModelEntry& b) {
            if (a.is_known != b.is_known) {
                return a.is_known > b.is_known;
            }
            return a.label < b.label;
        });
    } catch (...) {
        out.clear();
    }
    return out;
}

bool snapshot_ped_pool(PedPoolSnapshot& out) noexcept {
    out = {};
    const uintptr_t base = game_image_base();
    RawVehiclePool raw{};
    if (base == 0u || !read_raw_ped_pool(base, raw)) {
        return false;
    }
    try {
        out.storage = raw.storage;
        out.stride = raw.stride;
        out.capacity = raw.capacity;
        out.slots = raw.slots;
        out.mask = raw.mask;
        out.states.resize(raw.capacity);
        return safe_read_bytes(raw.slots, out.states.data(),
                               out.states.size() * sizeof(uint32_t));
    } catch (...) {
        out = {};
        return false;
    }
}

int find_spawned_ped(const natives::Invoker& inv,
                     const PedPoolSnapshot& before,
                     uint64_t model_hash,
                     vise::Vec3 target_pos,
                     vise::NativeHandle& out_ped) noexcept {
    out_ped = {};
    const uintptr_t base = game_image_base();
    RawVehiclePool raw{};
    if (base == 0u || !is_exec_rva(kRvaEntityToGuid) || !read_raw_ped_pool(base, raw)) {
        return -1;
    }
    if (raw.storage != before.storage || raw.slots != before.slots ||
        raw.capacity != before.capacity || before.states.size() != raw.capacity) {
        return -1;
    }

    std::vector<uint32_t> after;
    try {
        after.resize(raw.capacity);
    } catch (...) {
        return -1;
    }
    if (!safe_read_bytes(raw.slots, after.data(), after.size() * sizeof(uint32_t))) {
        return -1;
    }

    int matches = 0;
    float best_dist = 30.0f;
    for (size_t i = 0u; i < after.size(); ++i) {
        if (after[i] == before.states[i]) {
            continue;
        }
        if ((after[i] & raw.mask) != raw.mask) {
            continue;
        }
        const uintptr_t ped_addr = raw.storage + i * raw.stride;
        uintptr_t archetype = 0u;
        uint64_t ent_model = 0u;
        if (!safe_read(ped_addr + 0x20u, archetype) || archetype < 0x10000u ||
            !safe_read(archetype + 0x60u, ent_model) || ent_model == 0u) {
            continue;
        }
        if (model_hash != 0u && ent_model != model_hash) {
            continue;
        }
        const auto guid = seh_entity_to_guid(base, ped_addr);
        if (!guid.valid() || !inv.call<bool>(natives::hash::DOES_ENTITY_EXIST, guid)) {
            continue;
        }
        const auto pos = inv.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, guid, true);
        if (!finite_vec3(pos)) {
            continue;
        }
        const float dist = std::hypot(pos.x - target_pos.x,
                                      pos.y - target_pos.y,
                                      pos.z - target_pos.z);
        if (dist > 30.0f) {
            continue;
        }
        if (matches == 0 || dist < best_dist) {
            best_dist = dist;
            out_ped = guid;
        }
        ++matches;
    }
    return (matches > 0) ? 1 : 0;
}

std::vector<NearbyPedEntry> find_nearby_peds(const natives::Invoker& inv,
                                             vise::NativeHandle player_ped,
                                             vise::Vec3 player_pos,
                                             float max_distance,
                                             size_t max_results) noexcept {
    std::vector<NearbyPedEntry> out;
    if (!inv.ready() || max_results == 0u || !finite_vec3(player_pos)) {
        return out;
    }
    const uintptr_t base = game_image_base();
    RawVehiclePool raw{};
    if (base == 0u || !is_exec_rva(kRvaEntityToGuid) || !read_raw_ped_pool(base, raw)) {
        return out;
    }

    try {
        std::vector<uint32_t> states(raw.capacity);
        if (!safe_read_bytes(raw.slots, states.data(), states.size() * sizeof(uint32_t))) {
            return out;
        }
        const float safe_max = (std::isfinite(max_distance) && max_distance > 1.0f) ? max_distance : 120.0f;

        for (size_t i = 0u; i < states.size(); ++i) {
            if ((states[i] & raw.mask) != raw.mask) {
                continue;
            }
            const uintptr_t ped_addr = raw.storage + i * raw.stride;
            const auto guid = seh_entity_to_guid(base, ped_addr);
            if (!guid.valid()) {
                continue;
            }
            if (guid.lo == player_ped.lo && guid.hi == player_ped.hi) {
                continue;
            }
            if (!inv.call<bool>(natives::hash::DOES_ENTITY_EXIST, guid)) {
                continue;
            }
            const auto pos = inv.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, guid, true);
            if (!finite_vec3(pos)) {
                continue;
            }
            const float dist = std::hypot(pos.x - player_pos.x,
                                          pos.y - player_pos.y,
                                          pos.z - player_pos.z);
            if (!std::isfinite(dist) || dist > safe_max) {
                continue;
            }

            uint64_t model64 = 0u;
            uintptr_t archetype = 0u;
            if (safe_read(ped_addr + 0x20u, archetype) && archetype >= 0x10000u) {
                (void)safe_read(archetype + 0x60u, model64);
            }
            if (model64 == 0u) {
                model64 = inv.call<uint64_t>(natives::hash::GET_ENTITY_MODEL, guid);
            }
            if (model64 == 0u) {
                continue;
            }

            const char* known = lookup_known_ped_name(model64);
            NearbyPedEntry entry{};
            entry.handle = guid;
            entry.model_hash64 = model64;
            entry.distance_m = dist;
            entry.label = (known[0] != '\0') ? std::string(known) : ("NPC " + format_hash64(model64));
            out.push_back(std::move(entry));
        }

        std::sort(out.begin(), out.end(), [](const NearbyPedEntry& a, const NearbyPedEntry& b) {
            return a.distance_m < b.distance_m;
        });
        if (out.size() > max_results) {
            out.resize(max_results);
        }
    } catch (...) {
        out.clear();
    }
    return out;
}

bool read_ped_body_type(vise::NativeHandle ped, uint32_t& out_body_type) noexcept {
    out_body_type = 0u;
    const uintptr_t base = game_image_base();
    if (base == 0u || !ped.valid() || !is_exec_rva(kRvaPedResolve)) {
        return false;
    }
    const uintptr_t cped = seh_resolve_entity(base, kRvaPedResolve, ped);
    uintptr_t mi = 0u;
    uint32_t body_key = 0u;
    if (cped < 0x10000u ||
        !safe_read(cped + 0x20u, mi) || mi < 0x10000u ||
        !safe_read(mi + 0x264u, body_key)) {
        return false;
    }
    out_body_type = (body_key == kPedBodyType0Key) ? 0u : 1u;
    return true;
}

std::vector<LiveOutfitPresetEntry> enumerate_loaded_outfit_presets(size_t max_entries) noexcept {
    std::vector<LiveOutfitPresetEntry> out;
    if (max_entries == 0u) {
        return out;
    }
    const uintptr_t base = game_image_base();
    if (base == 0u) {
        return out;
    }
    uint32_t group_count = 0u;
    uintptr_t groups_ptr = 0u;
    if (!safe_read(base + kRvaPresetOutfitGrpCount, group_count) ||
        group_count == 0u || group_count > 65536u ||
        !safe_read(base + kRvaPresetOutfitGrpPtr, groups_ptr) ||
        groups_ptr < 0x10000u) {
        return out;
    }

    try {
        std::unordered_set<uint32_t> seen;
        seen.reserve(std::min<size_t>(max_entries, 512u));
        for (uint32_t g = 0u; g < group_count && out.size() < max_entries; ++g) {
            const uintptr_t grp = groups_ptr + static_cast<uintptr_t>(g) * 0x210u;
            uint8_t ctrl[16]{};
            if (!safe_read_bytes(grp, ctrl, sizeof(ctrl))) {
                break;
            }
            for (size_t s = 0u; s < 16u && out.size() < max_entries; ++s) {
                if (ctrl[s] >= 0x80u) {
                    continue;
                }
                uint32_t preset_hash = 0u;
                if (!safe_read(grp + 0x10u + s * 0x20u, preset_hash) || preset_hash == 0u) {
                    continue;
                }
                if (!seen.insert(preset_hash).second) {
                    continue;
                }
                LiveOutfitPresetEntry entry{};
                entry.preset_hash = preset_hash;
                entry.label = "Preset " + format_hash32(preset_hash);
                out.push_back(std::move(entry));
            }
        }
        std::sort(out.begin(), out.end(), [](const LiveOutfitPresetEntry& a, const LiveOutfitPresetEntry& b) {
            return a.preset_hash < b.preset_hash;
        });
    } catch (...) {
        out.clear();
    }
    return out;
}

std::vector<LiveWardrobeItemEntry> enumerate_loaded_outfit_items(uint32_t body_type,
                                                                 bool include_kits,
                                                                 size_t max_entries) noexcept {
    std::vector<LiveWardrobeItemEntry> out;
    if (max_entries == 0u || body_type > 1u) {
        return out;
    }
    const uintptr_t base = game_image_base();
    if (base == 0u) {
        return out;
    }

    try {
        std::unordered_set<uint32_t> seen;
        seen.reserve(std::min<size_t>(max_entries, 1024u));

        // 1. Outfit Kits first (each kit recursively expands into a full multi-piece outfit!)
        if (include_kits) {
            uint32_t kit_cat_count = 0u;
            uintptr_t kit_cats_ptr = 0u;
            if (safe_read(base + kRvaOutfitKitCatCount, kit_cat_count) &&
                body_type < kit_cat_count && kit_cat_count <= 4u &&
                safe_read(base + kRvaOutfitKitCatPtr, kit_cats_ptr) &&
                kit_cats_ptr >= 0x10000u) {
                RawOutfitCatalog kcat{};
                if (safe_read(kit_cats_ptr + static_cast<uintptr_t>(body_type) * sizeof(RawOutfitCatalog), kcat) &&
                    kcat.is_ready == 1u &&
                    kcat.swiss_groups >= 0x10000u &&
                    kcat.swiss_groups_n > 0u && kcat.swiss_groups_n <= 65536u &&
                    kcat.dense_array >= 0x10000u && kcat.count > 0u) {
                    const size_t kit_cap = std::min<size_t>(max_entries / 2u + 32u, max_entries);
                    for (uint32_t g = 0u; g < kcat.swiss_groups_n && out.size() < kit_cap; ++g) {
                        const uintptr_t grp = kcat.swiss_groups + static_cast<uintptr_t>(g) * 0xD0u;
                        uint8_t ctrl[16]{};
                        if (!safe_read_bytes(grp, ctrl, sizeof(ctrl))) {
                            break;
                        }
                        for (size_t s = 0u; s < 16u && out.size() < kit_cap; ++s) {
                            if (ctrl[s] >= 0x80u) {
                                continue;
                            }
                            uint32_t slot_pair[2]{};
                            if (!safe_read_bytes(grp + 0x10u + s * 12u, slot_pair, sizeof(slot_pair))) {
                                continue;
                            }
                            const uint32_t kit_hash = slot_pair[0];
                            const uint32_t dense_idx = slot_pair[1];
                            if (kit_hash == 0u || dense_idx >= kcat.count) {
                                continue;
                            }
                            if (!seen.insert(kit_hash).second) {
                                continue;
                            }
                            uint32_t piece_count = 0u;
                            const uintptr_t kit_ptr = kcat.dense_array + static_cast<uintptr_t>(dense_idx) * 0x50u;
                            (void)safe_read(kit_ptr + 0x3Cu, piece_count);

                            LiveWardrobeItemEntry entry{};
                            entry.item_hash = kit_hash;
                            entry.default_variant_hash = 0u;
                            entry.slot_or_tag_hash = 0u;
                            entry.variant_count = static_cast<int32_t>(std::min<uint32_t>(piece_count, 256u));
                            entry.is_kit = true;
                            entry.label = "Kit " + format_hash32(kit_hash) +
                                          (piece_count > 0u ? (" (" + std::to_string(piece_count) + " pcs)") : "");
                            out.push_back(std::move(entry));
                        }
                    }
                }
            }
        }

        // 2. Individual Clothing Items + default variants
        uint32_t item_cat_count = 0u;
        uintptr_t item_cats_ptr = 0u;
        if (safe_read(base + kRvaOutfitItemCatCount, item_cat_count) &&
            body_type < item_cat_count && item_cat_count <= 4u &&
            safe_read(base + kRvaOutfitItemCatPtr, item_cats_ptr) &&
            item_cats_ptr >= 0x10000u) {
            RawOutfitCatalog icat{};
            if (safe_read(item_cats_ptr + static_cast<uintptr_t>(body_type) * sizeof(RawOutfitCatalog), icat) &&
                icat.is_ready == 1u &&
                icat.swiss_groups >= 0x10000u &&
                icat.swiss_groups_n > 0u && icat.swiss_groups_n <= 65536u &&
                icat.dense_array >= 0x10000u && icat.count > 0u) {
                for (uint32_t g = 0u; g < icat.swiss_groups_n && out.size() < max_entries; ++g) {
                    const uintptr_t grp = icat.swiss_groups + static_cast<uintptr_t>(g) * 0xD0u;
                    uint8_t ctrl[16]{};
                    if (!safe_read_bytes(grp, ctrl, sizeof(ctrl))) {
                        break;
                    }
                    for (size_t s = 0u; s < 16u && out.size() < max_entries; ++s) {
                        if (ctrl[s] >= 0x80u) {
                            continue;
                        }
                        uint32_t slot_pair[2]{};
                        if (!safe_read_bytes(grp + 0x10u + s * 12u, slot_pair, sizeof(slot_pair))) {
                            continue;
                        }
                        const uint32_t item_hash = slot_pair[0];
                        const uint32_t dense_idx = slot_pair[1];
                        if (item_hash == 0u || dense_idx >= icat.count) {
                            continue;
                        }
                        if (!seen.insert(item_hash).second) {
                            continue;
                        }
                        const uintptr_t item_ptr = icat.dense_array + static_cast<uintptr_t>(dense_idx) * 0x58u;
                        int32_t var_count = 0;
                        uintptr_t vars_ptr = 0u;
                        uint32_t slot_tag = 0u;
                        (void)safe_read(item_ptr + 0x0Cu, var_count);
                        (void)safe_read(item_ptr + 0x10u, vars_ptr);
                        (void)safe_read(item_ptr + 0x18u, slot_tag);

                        uint32_t default_var = 0u;
                        if (var_count > 0 && var_count <= 256 && vars_ptr >= 0x10000u) {
                            (void)safe_read(vars_ptr, default_var);
                        }

                        LiveWardrobeItemEntry entry{};
                        entry.item_hash = item_hash;
                        entry.default_variant_hash = default_var;
                        entry.slot_or_tag_hash = slot_tag;
                        entry.variant_count = std::max<int32_t>(0, var_count);
                        entry.is_kit = false;
                        entry.label = "Item " + format_hash32(item_hash);
                        out.push_back(std::move(entry));
                    }
                }
            }
        }
    } catch (...) {
        out.clear();
    }
    return out;
}

} // namespace vise_menu::scarlett

#pragma once

#include "natives.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace vise_menu::scarlett {

// Locates the mapped GTA VI Xbox Series 1.0.2.1 (game_scarlett_master.exe) image
// in the current process address space by validating its PE64 signature, image
// size (0x0B06D000), and COFF timestamp (0x6AF783D4). Returns 0 if not loaded.
[[nodiscard]] uintptr_t game_image_base() noexcept;

// Checks whether (game_image_base() + rva) lies in committed executable memory
// belonging to the mapped game image.
[[nodiscard]] bool is_exec_rva(uintptr_t rva) noexcept;

// ---------------------------------------------------------------------------
// Player Wallet Cash (GTA VI 1.0.2.1 local player inventory currency item)
// ---------------------------------------------------------------------------
[[nodiscard]] bool read_wallet_cash(int64_t& out_amount) noexcept;
[[nodiscard]] bool set_wallet_cash(int64_t new_amount, int64_t& out_actual) noexcept;
[[nodiscard]] bool add_wallet_cash(int64_t delta, int64_t& out_actual) noexcept;

// ---------------------------------------------------------------------------
// Vehicle Spawner & Pool Inspection (GTA VI 1.0.2.1 async Scarlett spawner)
// ---------------------------------------------------------------------------
struct VehiclePoolSnapshot {
    uintptr_t storage = 0;
    uint32_t stride = 0;
    uint32_t capacity = 0;
    uintptr_t slots = 0;
    uint32_t mask = 0;
    std::vector<uint32_t> states;
};

[[nodiscard]] bool vehicle_spawner_ready() noexcept;
[[nodiscard]] bool snapshot_vehicle_pool(VehiclePoolSnapshot& out) noexcept;

// Submits a Scarlett 0xC0-byte vehicle creation request (heading in radians).
// Returns true if the game accepted the request (out_status == 5).
[[nodiscard]] bool submit_vehicle_create(uint64_t model_hash,
                                         vise::Vec3 pos,
                                         float heading_rad,
                                         uint32_t& out_request_id,
                                         int& out_status) noexcept;

// Compares current vehicle pool against `before` and returns:
//   -1 if pool moved/invalid, 0 if still pending, 1 if unique match found, 2 if ambiguous.
[[nodiscard]] int find_spawned_vehicle(const natives::Invoker& inv,
                                       const VehiclePoolSnapshot& before,
                                       uint64_t model_hash,
                                       vise::Vec3 target_pos,
                                       vise::NativeHandle& out_vehicle) noexcept;

// Finds the closest empty vehicle within max_distance meters of player_pos.
[[nodiscard]] bool find_nearest_empty_vehicle(const natives::Invoker& inv,
                                              vise::Vec3 player_pos,
                                              float max_distance,
                                              vise::NativeHandle& out_vehicle) noexcept;

// Unlocks doors (lock state = 1) and clears hotwire state flags on a vehicle.
void unlock_and_clear_hotwire(const natives::Invoker& inv,
                              vise::NativeHandle vehicle) noexcept;

// ---------------------------------------------------------------------------
// Single-Weapon Inventory Acquisition (GTA VI 1.0.2.1 inventory transaction)
// ---------------------------------------------------------------------------
[[nodiscard]] bool weapon_acquire_ready() noexcept;
[[nodiscard]] bool submit_weapon_acquire(vise::NativeHandle ped,
                                         uint32_t weapon_key,
                                         uint32_t ammo_quantity) noexcept;

// ---------------------------------------------------------------------------
// Entity Visibility (preserves neighboring visibility component bit 0x02)
// ---------------------------------------------------------------------------
[[nodiscard]] bool set_entity_visibility_safe(const natives::Invoker& inv,
                                              vise::NativeHandle entity,
                                              bool visible) noexcept;

// ---------------------------------------------------------------------------
// Vehicle Mod / Nitrous Part Query (category 0xCF237743, nitrous 0x587B20F4)
// ---------------------------------------------------------------------------
inline constexpr uint32_t kNitrousCategoryHash = 0xCF237743u;
inline constexpr uint32_t kNitrousPartHash     = 0x587B20F4u;

[[nodiscard]] bool read_vehicle_mod_part(vise::NativeHandle vehicle,
                                         uint32_t category_hash,
                                         uint32_t& out_part_hash) noexcept;

// ---------------------------------------------------------------------------
// Loaded Weather Table (reads currently loaded 1.0.2.1 weather hash table)
// ---------------------------------------------------------------------------
[[nodiscard]] std::vector<uint32_t> read_loaded_weather_hashes() noexcept;
[[nodiscard]] bool read_weather_frozen_flag(uint8_t& out_frozen) noexcept;

} // namespace vise_menu::scarlett

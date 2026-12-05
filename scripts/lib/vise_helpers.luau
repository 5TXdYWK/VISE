-- VISE Luau SDK Helper Library (`scripts/lib/vise_helpers.luau`)
-- Reusable, binary-verified helpers for GTA VI 1.0.2.1 Luau mods (VISE C ABI 1.1).
--
-- Threading & Sandbox Contract:
--   * Native-calling helpers (player_ped, current_vehicle, entity_coords, entity_heading,
--     teleport_entity, set_weather, set_clock, get_clock) MUST only be called inside
--     vise.on_tick (never at top-level script init or inside vise.ui.* callbacks).
--   * Because vise-luau sandboxes each watched .luau file independently without require()
--     or filesystem I/O, copy the helpers you need into your mod (or bundle with a build
--     step). This file also returns the ViseHelpers table for luau-lsp and module tooling,
--     and loads cleanly in vise-offline-demo.exe when natives are unavailable.
--
-- ============================================================================
-- GTA VI 1.0.2.1 Hashing Reference: vise.joaat() vs. model_hash64()
-- ============================================================================
-- GTA VI uses TWO distinct hash families in 1.0.2.1:
--
--   1. 32-bit Jenkins One-At-A-Time (`vise.joaat(name)` -> u32 number)
--      Used for weather keys ("EXTRASUNNY", "RAIN", "THUNDER"), camera names
--      ("DEFAULT_SCRIPTED_CAMERA"), and weapon spec keys. Pass with "u32" slots.
--
--   2. 64-bit Model Hash (`ViseHelpers.model_hash64(name)` -> "0x%016X" string)
--      GTA VI's CModelInfo::GetBaseModelInfoFromHashKey hashes vehicle, ped, and
--      object model names with case-insensitive ASCII MurmurHash3_x64_128
--      (seed = 0, returning the low 64 bits h1).
--
--      Why a hex string instead of a Lua number?
--      Luau numbers are IEEE-754 doubles (exact integers only up to 2^53 - 1).
--      A 64-bit model hash loses its lowest 11 bits if stored as a Lua number.
--      VISE ABI 1.1 "u64" native slots therefore accept lossless "0x%016llX"
--      strings directly, e.g.:
--
--        local hash64 = ViseHelpers.model_hash64("banshee") -- "0x4892BE1F9E76DE37"
--        pcall(vise.native.call, "STREAMING::REQUEST_MODEL", "u64->", hash64)
--        local ok, loaded = pcall(vise.native.call, "STREAMING::HAS_MODEL_LOADED", "u64->b", hash64)
--
--      Reference C++ implementation: plugins/vise-menu/src/natives.hpp (`model_hash64`).
--      Verified 1.0.2.1 examples are also pre-listed in `ViseHelpers.KNOWN_MODEL_HASHES`.

local ViseHelpers = {}

-- Verified GTA VI 1.0.2.1 64-bit model hashes (MurmurHash3_x64_128, seed 0, low 64 bits).
ViseHelpers.KNOWN_MODEL_HASHES = {
    -- Vehicles
    banshee = "0x4892BE1F9E76DE37",
    cheetah2 = "0xA7F6AF9F0637077C",
    rhino = "0x833F7939ECB6A4E3",
    akane = "0x81C17FD1616D25F4",
    airgator = "0x10880FEC5B245C35",
    hydra = "0xE056CAF6ED883052",
    sandking_4dr = "0x5414B212485DF7C9",
    trailergooseneck = "0x524EE43F28963650",
    -- Peds & Wildlife
    player_zero = "0xC2EF4E3028B7EF11",
    player_one = "0x0D55AC9A19F4487A",
    a_c_alligator_01 = "0xE16499EB1B7A6734",
    a_c_sharktiger = "0xD5F0871D393437EF",
    a_m_y_skater_01 = "0x4BEC7AD8E68C98D3",
}

-- Clamps `v` into the inclusive range [lo, hi].
function ViseHelpers.clamp(v: number, lo: number, hi: number): number
    if v < lo then
        return lo
    end
    if v > hi then
        return hi
    end
    return v
end

-- Normalizes a tick delta-time into a safe positive step for simulation math.
function ViseHelpers.safe_dt(dt: number, max_dt: number?): number
    local ceiling = max_dt or 0.1
    local raw = if dt > 0.0 then dt else (1.0 / 60.0)
    return ViseHelpers.clamp(raw, 0.001, ceiling)
end

-- Creates an independent rising-edge hotkey detector backed by vise.input.is_key_down.
-- Usage:
--   local key_pressed = ViseHelpers.make_key_edge()
--   if key_pressed(0x75) then ... end -- fires once per key press
function ViseHelpers.make_key_edge(): (number) -> boolean
    local prev_down: { [number]: boolean } = {}
    return function(vk: number): boolean
        local down = vise.input.is_key_down(vk)
        local was_down = prev_down[vk] == true
        prev_down[vk] = down
        return down and not was_down
    end
end

-- ============================================================================
-- Exact 64-bit Model Hash (MurmurHash3_x64_128, seed 0, low 64 bits)
-- ============================================================================

local function u64_add(ah: number, al: number, bh: number, bl: number): (number, number)
    local lo = al + bl
    local carry = if lo >= 4294967296 then 1 else 0
    return bit32.band(ah + bh + carry, 0xFFFFFFFF), bit32.band(lo, 0xFFFFFFFF)
end

local function u64_xor(ah: number, al: number, bh: number, bl: number): (number, number)
    return bit32.bxor(ah, bh), bit32.bxor(al, bl)
end

local function u64_rotl(h: number, l: number, r: number): (number, number)
    if r >= 32 then
        local s = r - 32
        if s == 0 then
            return l, h
        end
        return bit32.bor(bit32.lshift(l, s), bit32.rshift(h, 32 - s)),
            bit32.bor(bit32.lshift(h, s), bit32.rshift(l, 32 - s))
    end
    return bit32.bor(bit32.lshift(h, r), bit32.rshift(l, 32 - r)),
        bit32.bor(bit32.lshift(l, r), bit32.rshift(h, 32 - r))
end

local function u64_mul(ah: number, al: number, bh: number, bl: number): (number, number)
    local a0 = bit32.band(al, 0xFFFF)
    local a1 = bit32.rshift(al, 16)
    local a2 = bit32.band(ah, 0xFFFF)
    local a3 = bit32.rshift(ah, 16)

    local b0 = bit32.band(bl, 0xFFFF)
    local b1 = bit32.rshift(bl, 16)
    local b2 = bit32.band(bh, 0xFFFF)
    local b3 = bit32.rshift(bh, 16)

    local p0 = a0 * b0
    local r0 = p0 % 65536
    local c0 = math.floor(p0 / 65536)

    local p1 = a0 * b1 + a1 * b0 + c0
    local r1 = p1 % 65536
    local c1 = math.floor(p1 / 65536)

    local p2 = a0 * b2 + a1 * b1 + a2 * b0 + c1
    local r2 = p2 % 65536
    local c2 = math.floor(p2 / 65536)

    local p3 = a0 * b3 + a1 * b2 + a2 * b1 + a3 * b0 + c2
    local r3 = p3 % 65536

    return r3 * 65536 + r2, r1 * 65536 + r0
end

local function u64_fmix64(h: number, l: number): (number, number)
    h, l = u64_xor(h, l, 0, bit32.rshift(h, 1))
    h, l = u64_mul(h, l, 0xFF51AFD7, 0xED558CCD)
    h, l = u64_xor(h, l, 0, bit32.rshift(h, 1))
    h, l = u64_mul(h, l, 0xC4CEB9FE, 0x1A85EC53)
    h, l = u64_xor(h, l, 0, bit32.rshift(h, 1))
    return h, l
end

-- Computes GTA VI's 64-bit model hash (case-insensitive ASCII MurmurHash3_x64_128,
-- seed 0, low 64 bits) and returns an uppercase "0x%016X" string for ABI 1.1 "u64" slots.
function ViseHelpers.model_hash64(name: string): string
    local C1H, C1L = 0x87C37B91, 0x114253D5
    local C2H, C2L = 0x4CF5AD43, 0x2745937F

    local lower = string.lower(name)
    local len = #lower
    local nblocks = math.floor(len / 16)
    local h1h, h1l = 0, 0
    local h2h, h2l = 0, 0

    for i = 0, nblocks - 1 do
        local base = i * 16 + 1
        local b0, b1, b2, b3, b4, b5, b6, b7 = string.byte(lower, base, base + 7)
        local b8, b9, b10, b11, b12, b13, b14, b15 = string.byte(lower, base + 8, base + 15)

        local k1l = b0 + b1 * 256 + b2 * 65536 + b3 * 16777216
        local k1h = b4 + b5 * 256 + b6 * 65536 + b7 * 16777216
        local k2l = b8 + b9 * 256 + b10 * 65536 + b11 * 16777216
        local k2h = b12 + b13 * 256 + b14 * 65536 + b15 * 16777216

        k1h, k1l = u64_mul(k1h, k1l, C1H, C1L)
        k1h, k1l = u64_rotl(k1h, k1l, 31)
        k1h, k1l = u64_mul(k1h, k1l, C2H, C2L)
        h1h, h1l = u64_xor(h1h, h1l, k1h, k1l)
        h1h, h1l = u64_rotl(h1h, h1l, 27)
        h1h, h1l = u64_add(h1h, h1l, h2h, h2l)
        h1h, h1l = u64_mul(h1h, h1l, 0, 5)
        h1h, h1l = u64_add(h1h, h1l, 0, 0x52DCE729)

        k2h, k2l = u64_mul(k2h, k2l, C2H, C2L)
        k2h, k2l = u64_rotl(k2h, k2l, 33)
        k2h, k2l = u64_mul(k2h, k2l, C1H, C1L)
        h2h, h2l = u64_xor(h2h, h2l, k2h, k2l)
        h2h, h2l = u64_rotl(h2h, h2l, 31)
        h2h, h2l = u64_add(h2h, h2l, h1h, h1l)
        h2h, h2l = u64_mul(h2h, h2l, 0, 5)
        h2h, h2l = u64_add(h2h, h2l, 0, 0x38495AB5)
    end

    local tail_start = nblocks * 16 + 1
    local rem = len % 16
    local k1h, k1l = 0, 0
    local k2h, k2l = 0, 0

    for j = 0, rem - 1 do
        local byte_val = string.byte(lower, tail_start + j)
        if j < 4 then
            k1l = bit32.bxor(k1l, bit32.lshift(byte_val, j * 8))
        elseif j < 8 then
            k1h = bit32.bxor(k1h, bit32.lshift(byte_val, (j - 4) * 8))
        elseif j < 12 then
            k2l = bit32.bxor(k2l, bit32.lshift(byte_val, (j - 8) * 8))
        else
            k2h = bit32.bxor(k2h, bit32.lshift(byte_val, (j - 12) * 8))
        end
    end

    if rem > 8 then
        k2h, k2l = u64_mul(k2h, k2l, C2H, C2L)
        k2h, k2l = u64_rotl(k2h, k2l, 33)
        k2h, k2l = u64_mul(k2h, k2l, C1H, C1L)
        h2h, h2l = u64_xor(h2h, h2l, k2h, k2l)
    end
    if rem > 0 then
        k1h, k1l = u64_mul(k1h, k1l, C1H, C1L)
        k1h, k1l = u64_rotl(k1h, k1l, 31)
        k1h, k1l = u64_mul(k1h, k1l, C2H, C2L)
        h1h, h1l = u64_xor(h1h, h1l, k1h, k1l)
    end

    h1h, h1l = u64_xor(h1h, h1l, 0, len)
    h2h, h2l = u64_xor(h2h, h2l, 0, len)
    h1h, h1l = u64_add(h1h, h1l, h2h, h2l)
    h2h, h2l = u64_add(h2h, h2l, h1h, h1l)
    h1h, h1l = u64_fmix64(h1h, h1l)
    h2h, h2l = u64_fmix64(h2h, h2l)
    h1h, h1l = u64_add(h1h, h1l, h2h, h2l)

    return string.format("0x%08X%08X", h1h, h1l)
end

-- ============================================================================
-- Safe GTA VI 1.0.2.1 Native Wrappers (call only inside vise.on_tick)
-- ============================================================================

-- Returns true if handle is a valid 16-byte handle and the entity exists in the world.
function ViseHelpers.entity_exists(handle: any): boolean
    if not vise.native.available() or not vise.native.handle_valid(handle) then
        return false
    end
    local ok, exists = pcall(vise.native.call, "ENTITY::DOES_ENTITY_EXIST", "h->b", handle)
    return ok and exists == true
end

-- Returns the local player's 16-byte Ped handle, or nil when unavailable/invalid.
function ViseHelpers.player_ped(): string?
    if not vise.native.available() then
        return nil
    end
    local ok, ped = pcall(vise.native.call, "PLAYER::PLAYER_PED_ID", "->h")
    if not ok or not vise.native.handle_valid(ped) then
        return nil
    end
    return ped
end

-- Returns the player's (or specified ped's) active vehicle handle if it exists, else nil.
function ViseHelpers.current_vehicle(ped: string?): string?
    if not vise.native.available() then
        return nil
    end
    local target_ped = ped or ViseHelpers.player_ped()
    if not target_ped then
        return nil
    end
    local ok_v, veh = pcall(vise.native.call, "PED::GET_VEHICLE_PED_IS_USING", "h,b->h", target_ped, false)
    if not ok_v or not vise.native.handle_valid(veh) then
        return nil
    end
    local ok_ex, exists = pcall(vise.native.call, "ENTITY::DOES_ENTITY_EXIST", "h->b", veh)
    if not ok_ex or not exists then
        return nil
    end
    return veh
end

-- Safely queries an entity's world coordinates -> (ok, x, y, z).
function ViseHelpers.entity_coords(entity: string, alive: boolean?): (boolean, number, number, number)
    if not vise.native.available() or not vise.native.handle_valid(entity) then
        return false, 0.0, 0.0, 0.0
    end
    local flag = if alive == nil then true else alive
    local ok, x, y, z = pcall(vise.native.call, "ENTITY::GET_ENTITY_COORDS", "h,b->v3", entity, flag)
    if not ok then
        return false, 0.0, 0.0, 0.0
    end
    return true, x, y, z
end

-- Safely queries an entity's heading in radians (GTA VI 1.0.2.1 ABI) -> (ok, heading_rad).
function ViseHelpers.entity_heading(entity: string): (boolean, number)
    if not vise.native.available() or not vise.native.handle_valid(entity) then
        return false, 0.0
    end
    local ok, heading = pcall(vise.native.call, "ENTITY::GET_ENTITY_HEADING", "h->f32", entity)
    if not ok then
        return false, 0.0
    end
    return true, heading
end

-- Requests collision and safely teleports an entity (optionally applying a new heading).
function ViseHelpers.teleport_entity(
    entity: string,
    x: number,
    y: number,
    z: number,
    heading: number?
): boolean
    if not vise.native.available() or not vise.native.handle_valid(entity) then
        return false
    end
    pcall(vise.native.call, "STREAMING::REQUEST_COLLISION_AT_COORD", "v3->", x, y, z)
    local ok = pcall(
        vise.native.call,
        "ENTITY::SET_ENTITY_COORDS_NO_OFFSET",
        "h,v3,b,b,b,f32->",
        entity,
        x,
        y,
        z,
        false,
        false,
        false,
        0.0
    )
    if ok and heading ~= nil then
        pcall(vise.native.call, "ENTITY::SET_ENTITY_HEADING", "h,f32->", entity, heading)
    end
    return ok
end

-- Transitions to a named weather preset (e.g. "EXTRASUNNY", "CLEAR", "RAIN", "THUNDER",
-- "FOGGY", "BLIZZARD"), or clears overrides back to dynamic weather when weather_name is nil/"".
function ViseHelpers.set_weather(weather_name: string?, transition_sec: number?): boolean
    if not vise.native.available() then
        return false
    end
    if weather_name == nil or weather_name == "" then
        local ok1 = pcall(vise.native.call, "MISC::CLEAR_OVERRIDE_WEATHER", "->")
        local ok2 = pcall(vise.native.call, "MISC::CLEAR_WEATHER_TYPE_PERSIST", "->")
        local ok3 = pcall(vise.native.call, "MISC::_SET_WEATHER_TYPE_FROZEN", "b->", false)
        return ok1 and ok2 and ok3
    end
    local hash = vise.joaat(weather_name)
    local blend = ViseHelpers.clamp(transition_sec or 2.0, 0.0, 60.0)
    local ok = pcall(
        vise.native.call,
        "MISC::SET_WEATHER_TYPE",
        "u32,b,b,b,f32,b,b->",
        hash,
        true,
        true,
        true,
        blend,
        false,
        false
    )
    return ok
end

-- Sets the world clock safely (hour wraps 0..23, minute/second wrap 0..59).
function ViseHelpers.set_clock(hour: number, minute: number?, second: number?): boolean
    if not vise.native.available() then
        return false
    end
    local h = math.floor(hour) % 24
    local m = math.floor(minute or 0) % 60
    local s = math.floor(second or 0) % 60
    local ok = pcall(vise.native.call, "CLOCK::SET_CLOCK_TIME", "i32,i32,i32,b->", h, m, s, false)
    return ok
end

-- Reads the current game clock -> (ok, hours, minutes).
function ViseHelpers.get_clock(): (boolean, number, number)
    if not vise.native.available() then
        return false, 0, 0
    end
    local ok_h, hours = pcall(vise.native.call, "CLOCK::GET_CLOCK_HOURS", "->i32")
    local ok_m, minutes = pcall(vise.native.call, "CLOCK::GET_CLOCK_MINUTES", "->i32")
    if not ok_h or not ok_m then
        return false, 0, 0
    end
    return true, hours, minutes
end

-- Queries an entity's velocity in m/s (GTA VI 1.0.2.1 requires bone_idx = -1 for root velocity).
function ViseHelpers.entity_velocity(entity: string, bone_idx: number?): (boolean, number, number, number)
    if not vise.native.available() or not vise.native.handle_valid(entity) then
        return false, 0.0, 0.0, 0.0
    end
    local bone = if bone_idx == nil then -1 else math.floor(bone_idx)
    local ok, vx, vy, vz = pcall(vise.native.call, "ENTITY::GET_ENTITY_VELOCITY", "h,i32->v3", entity, bone)
    if not ok then
        return false, 0.0, 0.0, 0.0
    end
    return true, vx, vy, vz
end

-- Sets an entity's health using the exact 7-cell 1.0.2.1 ABI (note: NO-OP on Vehicles).
function ViseHelpers.set_entity_health(
    entity: string,
    health: number,
    respect_invincible: boolean?,
    p4: boolean?
): boolean
    if not vise.native.available() or not vise.native.handle_valid(entity) then
        return false
    end
    local hp = math.max(0, math.floor(health))
    local ok = pcall(
        vise.native.call,
        "ENTITY::SET_ENTITY_HEALTH",
        "h,i32,u64,u64,b,b->",
        entity,
        hp,
        "0x0000000000000000",
        "0x0000000000000000",
        respect_invincible == true,
        p4 == true
    )
    return ok
end

-- Sets wanted level immediately (0..6 stars) using a 16-byte Ped handle (NOT a player index).
function ViseHelpers.set_wanted_level(ped: string, level: number): boolean
    if not vise.native.available() or not vise.native.handle_valid(ped) then
        return false
    end
    local clamped = math.floor(ViseHelpers.clamp(level, 0, 6))
    local ok = pcall(vise.native.call, "PLAYER::SET_PLAYER_WANTED_LEVEL", "h,i32->", ped, clamped)
    return ok
end

-- Reads a ped's wanted level (0..6 stars) using a 16-byte Ped handle.
function ViseHelpers.get_wanted_level(ped: string): (boolean, number)
    if not vise.native.available() or not vise.native.handle_valid(ped) then
        return false, 0
    end
    local ok, level = pcall(vise.native.call, "PLAYER::GET_PLAYER_WANTED_LEVEL", "h->i32", ped)
    if not ok then
        return false, 0
    end
    return true, level
end

-- Clears a ped's wanted level and all active incident slots using a 16-byte Ped handle.
function ViseHelpers.clear_wanted_level(ped: string): boolean
    if not vise.native.available() or not vise.native.handle_valid(ped) then
        return false
    end
    local ok = pcall(vise.native.call, "PLAYER::CLEAR_PLAYER_WANTED_LEVEL", "h->", ped)
    return ok
end

-- Sets armour on one of the 6 body-part zones (0..5) via PED::_FORCE_SET_PED_ARMOUR_ON_BODY_PART.
-- Never uses PED::SET_PED_ARMOUR (repurposed CPedECS_C3E timer native in 1.0.2.1).
function ViseHelpers.set_ped_armour_zone(
    ped: string,
    zone: number,
    value: number,
    apply_as_damage: boolean?
): boolean
    if not vise.native.available() or not vise.native.handle_valid(ped) then
        return false
    end
    local z = math.floor(zone)
    if z < 0 or z > 5 then
        return false
    end
    local ok = pcall(
        vise.native.call,
        "PED::_FORCE_SET_PED_ARMOUR_ON_BODY_PART",
        "h,f32,i32,b->",
        ped,
        math.max(0.0, value),
        z,
        apply_as_damage == true
    )
    return ok
end

-- Sets armour across all 6 body-part zones (0..5) on a ped.
function ViseHelpers.set_ped_armour_all_zones(ped: string, per_zone_value: number): boolean
    if not vise.native.available() or not vise.native.handle_valid(ped) then
        return false
    end
    local all_ok = true
    for zone = 0, 5 do
        if not ViseHelpers.set_ped_armour_zone(ped, zone, per_zone_value, false) then
            all_ok = false
        end
    end
    return all_ok
end

-- Reads summed armour across all 6 body zones as float via PED::_GET_PED_TOTAL_ARMOUR.
function ViseHelpers.get_ped_total_armour(ped: string): (boolean, number)
    if not vise.native.available() or not vise.native.handle_valid(ped) then
        return false, 0.0
    end
    local ok, total = pcall(vise.native.call, "PED::_GET_PED_TOTAL_ARMOUR", "h->f32", ped)
    if not ok then
        return false, 0.0
    end
    return true, total
end

-- Clears ped tasks immediately using the exact 4-cell 1.0.2.1 ABI (`h,b,b->`).
function ViseHelpers.clear_ped_tasks_immediately(
    ped: string,
    clear_secondary: boolean?,
    reset_motion_state: boolean?
): boolean
    if not vise.native.available() or not vise.native.handle_valid(ped) then
        return false
    end
    local ok = pcall(
        vise.native.call,
        "TASK::CLEAR_PED_TASKS_IMMEDIATELY",
        "h,b,b->",
        ped,
        clear_secondary == true,
        reset_motion_state == true
    )
    return ok
end

-- Sets script time scale clamped to [0.01, 1.0] to avoid the 0.0 g_TimeScaleLocked trap.
function ViseHelpers.set_time_scale(scale: number): boolean
    if not vise.native.available() then
        return false
    end
    local safe_scale = ViseHelpers.clamp(scale, 0.01, 1.0)
    local ok = pcall(vise.native.call, "MISC::SET_TIME_SCALE", "f32->", safe_scale)
    return ok
end

-- Lightweight init check when loaded standalone in offline demo/watch hosts.
if vise and vise.log then
    if not vise.native.available() then
        vise.log("vise_helpers: loaded in offline mode (model_hash64('banshee')=" .. ViseHelpers.model_hash64("banshee") .. ")")
    else
        vise.log("vise_helpers: SDK helper library ready")
    end
end

return ViseHelpers

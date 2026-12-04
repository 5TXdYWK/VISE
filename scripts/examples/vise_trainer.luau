-- VISE GTA VI showcase trainer using ABI 1.1 native bindings and edge-triggered hotkeys.
-- Safe in offline hosts: logs a single notice and stays idle when natives are unavailable.

local VK_F4 = 0x73
local VK_F5 = 0x74
local VK_F6 = 0x75
local VK_F7 = 0x76
local VK_F8 = 0x77
local VK_F9 = 0x78

if not vise.native.available() then
    vise.log("vise_trainer: natives capability unavailable; trainer idle")
    return
end

local initialized = false
local invincible = false
local never_wanted = false
local key_down: { [number]: boolean } = {}

local function key_pressed(vk: number): boolean
    local down = vise.input.is_key_down(vk)
    local was_down = key_down[vk] == true
    key_down[vk] = down
    return down and not was_down
end

local function get_player_ped(): (string?, string?)
    local ok, ped = pcall(vise.native.call, "PLAYER::PLAYER_PED_ID", "->h")
    if not ok then
        return nil, tostring(ped)
    end
    if not vise.native.handle_valid(ped) then
        return nil, "invalid player ped handle"
    end
    return ped, nil
end

local function log_status()
    local clock_text = "n/a"
    local ok_h, hours = pcall(vise.native.call, "WORLD::GET_CLOCK_HOURS", "->i32")
    local ok_m, minutes = pcall(vise.native.call, "WORLD::GET_CLOCK_MINUTES", "->i32")
    if ok_h and ok_m then
        clock_text = string.format("%02d:%02d", hours, minutes)
    end

    local pos_text = "n/a"
    local ped, ped_err = get_player_ped()
    if ped then
        local ok_pos, x, y, z = pcall(vise.native.call, "ENTITY::GET_ENTITY_COORDS", "h,b->v3", ped, true)
        if ok_pos then
            pos_text = string.format("(%.2f, %.2f, %.2f)", x, y, z)
        else
            pos_text = "err(" .. tostring(x) .. ")"
        end
    else
        pos_text = "err(" .. tostring(ped_err) .. ")"
    end

    vise.log("vise_trainer: clock=" .. clock_text .. " | pos=" .. pos_text)
end

local function toggle_invincibility()
    local ped, err = get_player_ped()
    if not ped then
        vise.log("vise_trainer: invincibility skipped (" .. tostring(err) .. ")")
        return
    end
    local next_state = not invincible
    local ok, call_err = pcall(vise.native.call, "ENTITY::SET_ENTITY_INVINCIBLE", "h,b->", ped, next_state)
    if ok then
        invincible = next_state
        vise.log("vise_trainer: invincibility=" .. (invincible and "ON" or "OFF"))
    else
        vise.log("vise_trainer: invincibility failed (" .. tostring(call_err) .. ")")
    end
end

local function toggle_never_wanted()
    local next_state = not never_wanted
    local max_level = if next_state then 0 else 5
    local ok, call_err = pcall(vise.native.call, "PLAYER::SET_MAX_WANTED_LEVEL", "i32->", max_level)
    if ok then
        never_wanted = next_state
        vise.log("vise_trainer: never_wanted=" .. (never_wanted and "ON (max=0)" or "OFF (max=5)"))
    else
        vise.log("vise_trainer: never_wanted failed (" .. tostring(call_err) .. ")")
    end
end

local function repair_vehicle()
    local ped, err = get_player_ped()
    if not ped then
        vise.log("vise_trainer: vehicle repair skipped (" .. tostring(err) .. ")")
        return
    end
    local ok_veh, veh = pcall(vise.native.call, "PED::GET_VEHICLE_PED_IS_IN", "h,b->h", ped, false)
    if not ok_veh then
        vise.log("vise_trainer: vehicle lookup failed (" .. tostring(veh) .. ")")
        return
    end
    if not vise.native.handle_valid(veh) then
        vise.log("vise_trainer: player is not in a vehicle")
        return
    end
    local ok_fix, fix_err = pcall(vise.native.call, "VEHICLE::SET_VEHICLE_FIXED", "h->", veh)
    if ok_fix then
        vise.log("vise_trainer: vehicle repaired")
    else
        vise.log("vise_trainer: vehicle repair failed (" .. tostring(fix_err) .. ")")
    end
end

local function advance_clock()
    local ok_h, hours = pcall(vise.native.call, "WORLD::GET_CLOCK_HOURS", "->i32")
    if not ok_h then
        vise.log("vise_trainer: clock read failed (" .. tostring(hours) .. ")")
        return
    end
    local ok_m, minutes = pcall(vise.native.call, "WORLD::GET_CLOCK_MINUTES", "->i32")
    local next_hour = (hours + 2) % 24
    local minute = if ok_m then minutes else 0
    local ok_set, set_err = pcall(vise.native.call, "WORLD::SET_CLOCK_TIME", "i32,i32,i32,b->", next_hour, minute, 0, false)
    if ok_set then
        vise.log(string.format("vise_trainer: clock -> %02d:%02d", next_hour, minute))
    else
        vise.log("vise_trainer: clock update failed (" .. tostring(set_err) .. ")")
    end
end

local function nudge_player_up()
    local ped, err = get_player_ped()
    if not ped then
        vise.log("vise_trainer: nudge skipped (" .. tostring(err) .. ")")
        return
    end
    local ok_pos, x, y, z = pcall(vise.native.call, "ENTITY::GET_ENTITY_COORDS", "h,b->v3", ped, true)
    if not ok_pos then
        vise.log("vise_trainer: coords read failed (" .. tostring(x) .. ")")
        return
    end
    local target_z = z + 3.0
    local ok_set, set_err = pcall(
        vise.native.call,
        "ENTITY::SET_ENTITY_COORDS",
        "h,v3,b,b,b,f32->",
        ped,
        x,
        y,
        target_z,
        false,
        false,
        false,
        0.0
    )
    if ok_set then
        vise.log(string.format("vise_trainer: nudged to (%.2f, %.2f, %.2f)", x, y, target_z))
    else
        vise.log("vise_trainer: nudge failed (" .. tostring(set_err) .. ")")
    end
end

vise.on_tick(function()
    if not initialized then
        initialized = true
        log_status()
    elseif key_pressed(VK_F4) then
        log_status()
    end

    if key_pressed(VK_F5) then
        toggle_invincibility()
    end
    if key_pressed(VK_F6) then
        toggle_never_wanted()
    end
    if key_pressed(VK_F7) then
        repair_vehicle()
    end
    if key_pressed(VK_F8) then
        advance_clock()
    end
    if key_pressed(VK_F9) then
        nudge_player_up()
    end
end)

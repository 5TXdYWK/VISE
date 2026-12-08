--!strict
-- GameUI demo: try every surface the framework knows about.
--
-- Open VISE Menu (F4) -> Extensions & Custom Menus -> GameUI Demo, or press F7
-- for a quick capability report.  Every action logs PASS / SKIP / FAIL and the
-- reason; native-only surfaces say "native bridge not installed" until the
-- native GameUI bridge is in the build.  Nothing is faked.
--
-- Assets used by the image/sound actions:
--   scripts/examples/game_ui_demo/icon.png
--   scripts/examples/game_ui_demo/click.wav

local GameUI = require("game_ui")
local okBridge, MenuBridge = pcall(require, "menu_bridge")

local function log(message: string)
    vise.log("game_ui_demo: " .. message)
end

local function result(name: string, ok: any, err: any)
    local state = if ok == true or (type(ok) == "number" and ok > 0) then "PASS" else "SKIP/FAIL"
    local suffix = if err ~= nil then " - " .. tostring(err) else ""
    log(string.format("%-18s %s%s", name, state, suffix))
end

local function capability(name: string): string
    local value = GameUI.capabilities[name]
    return if value == nil or value == false then "false" else tostring(value)
end

local function report_capabilities()
    local keys = {
        "hint", "notice", "prompt", "group", "menu", "ask", "page", "movie", "hud",
        "phone", "pause", "settings", "radio", "blip", "label", "image", "sound",
        "notice_kinds", "phone_apps", "phone_reminders", "phone_messages", "phone_feed",
        "phone_wallpaper", "phone_pictures", "pause_rows", "settings_rows", "radio_stations",
    }
    for _, key in ipairs(keys) do
        log(string.format("capability %-16s %s", key, capability(key)))
    end
end

local function player_ped(): string?
    if not vise.native.available() then
        return nil
    end
    local ok, ped = pcall(vise.native.call, "PLAYER::PLAYER_PED_ID", "->h")
    if ok and vise.native.handle_valid(ped) then
        return ped
    end
    return nil
end

local function player_pos(): (number?, number?, number?)
    local ped = player_ped()
    if ped == nil then
        return nil, nil, nil
    end
    local ok, x, y, z = pcall(vise.native.call, "ENTITY::GET_ENTITY_COORDS", "h,b->v3", ped, true)
    if ok then
        return x, y, z
    end
    return nil, nil, nil
end

local active_prompt: any = nil
local label_set = false
local image_until = 0.0

local function close_prompt()
    if active_prompt ~= nil then
        pcall(active_prompt.remove, active_prompt)
        active_prompt = nil
    end
end

local function close_all()
    close_prompt()
    GameUI.close_all()
    if label_set then
        GameUI.clear_label("INTERACT_OPEN")
        label_set = false
    end
    image_until = 0.0
end

local function demo_hint()
    local id, err = GameUI.hint("GAMEUI DEMO", "This is the title's own hint box.")
    result("hint", id, err)
end

local function demo_notice(kind: string)
    local opts: any = nil
    if kind == "card" then
        opts = { seconds = 5, picture = "examples/game_ui_demo/icon.png" }
    elseif kind == "choice" then
        opts = { seconds = 8, answers = { "Option A", "Option B", { text = "Locked", enabled = false } } }
    end
    local id, err = GameUI.notice(kind, "GAMEUI " .. string.upper(kind), "Posted by the GameUI demo.", opts)
    result("notice " .. kind, id, err)
end

local function demo_prompt()
    close_prompt()
    local ped = player_ped()
    local handle, err
    if ped ~= nil then
        handle, err = GameUI.prompt_on(ped, "GAMEUI DEMO", { 0, 0, 1 }, function()
            result("prompt press", true)
            GameUI.hint("GAMEUI DEMO", "The interaction prompt was pressed.")
        end)
    else
        local x, y, z = player_pos()
        if x == nil or y == nil or z == nil then
            result("prompt", false, "player position unavailable")
            return
        end
        handle, err = GameUI.prompt_at(x, y, z + 1, "GAMEUI DEMO", function()
            result("prompt press", true)
            GameUI.hint("GAMEUI DEMO", "The interaction prompt was pressed.")
        end)
    end
    active_prompt = handle
    result("prompt", handle ~= nil, err)
end

local function demo_ask()
    local ok, err = GameUI.ask({
        title = "GAMEUI DEMO",
        body = "Pick a row. The list is the title's own.",
        options = { "First", "Second", { text = "Greyed", enabled = false }, "Leave" },
        on_select = function(index: number, label: any)
            result("ask select", index > 0, "row " .. tostring(index) .. " = " .. tostring(label))
            GameUI.hint("GAMEUI DEMO", "You picked row " .. tostring(index) .. ".")
        end,
        on_cancel = function()
            result("ask cancel", true)
        end,
    })
    result("ask", ok, err)
end

local function demo_group()
    local ped = player_ped()
    local opts: any = {
        heading = "GAMEUI DEMO",
        options = {
            { text = "Say hello", on_select = function() result("group select", true) end },
            { text = "Locked", enabled = false },
        },
        on_cancel = function() result("group cancel", true) end,
    }
    if ped ~= nil then
        opts.entity = ped
    else
        local x, y, z = player_pos()
        if x == nil then
            result("group", false, "player position unavailable")
            return
        end
        opts.at = { x, y, z }
    end
    local handle, err = GameUI.group(opts)
    result("group", handle ~= nil, err)
end

local function demo_page()
    local id, err = GameUI.page({ id = "game_ui_demo", title = "GAMEUI DEMO", body = "A page of ours." })
    result("page", id, err)
end

local function demo_movie()
    local id, err = GameUI.movie({ name = "game_ui_demo", x = 0.1, y = 0.1, w = 0.8, h = 0.8 })
    result("movie", id, err)
end

local function demo_hud()
    local id, err = GameUI.hud.show("toast", "GAMEUI HUD", "A HUD message type.")
    result("hud toast", id, err)
end

local function demo_phone_app()
    local id, err = GameUI.phone.app({ id = "game_ui_demo", label = "GameUI Demo", icon = "examples/game_ui_demo/icon.png" })
    result("phone app", id, err)
end

local function demo_phone_reminder()
    local id, err = GameUI.phone.reminder({ title = "GameUI Demo", body = "A reminder from the demo." })
    result("phone reminder", id, err)
end

local function demo_phone_message()
    local id, err = GameUI.phone.message({ conversation = "GameUI", sender = "Demo", body = "A WhatUp message." })
    result("phone message", id, err)
end

local function demo_phone_post()
    local id, err = GameUI.phone.post({ author = "GameUI Demo", body = "A social post.", picture = "examples/game_ui_demo/icon.png" })
    result("phone post", id, err)
end

local function demo_phone_wallpaper()
    local ok, err = GameUI.phone.wallpaper({ path = "examples/game_ui_demo/icon.png" })
    result("phone wallpaper", ok, err)
end

local function demo_phone_picture()
    local id, err = GameUI.phone.picture({ path = "examples/game_ui_demo/icon.png", name = "GameUI Demo" })
    result("phone picture", id, err)
end

local function demo_pause_row()
    local id, err = GameUI.pause.row({ text = "GameUI Demo", on_select = function() result("pause select", true) end })
    result("pause row", id, err)
end

local settings_section_id: number? = nil
local function demo_settings()
    if settings_section_id == nil then
        local section, section_err = GameUI.settings.section({ title = "GameUI Demo" })
        result("settings section", section, section_err)
        if type(section) ~= "number" then
            return
        end
        settings_section_id = section
    end
    local id, err = GameUI.settings.row({
        section = settings_section_id,
        label = "GameUI Demo",
        kind = "toggle",
        value = false,
        on_change = function(value: boolean) result("settings change", true, tostring(value)) end,
    })
    result("settings row", id, err)
end

local function demo_radio_add()
    local id, err = GameUI.radio.add_station({ name = "GameUI Demo", genre = 0, icon = "examples/game_ui_demo/icon.png" })
    result("radio station", id, err)
    if type(id) == "number" then
        local ok, tile_err = GameUI.radio.set_tile(id, { picture = "examples/game_ui_demo/icon.png", label = "GameUI Demo" })
        result("radio tile", ok, tile_err)
    end
end

local function demo_blip()
    local x, y, z = player_pos()
    if x == nil then
        result("blip", false, "player position unavailable")
        return
    end
    local id, err = GameUI.blip({ coords = { x, y, z }, color = vise.joaat("COLOR_YELLOW") })
    result("blip", id, err)
end

local function demo_label()
    local ok, err = GameUI.set_label("INTERACT_OPEN", "GAMEUI OPEN")
    label_set = ok == true
    result("label", ok, err)
end

local function demo_image()
    image_until = 5.0
    log("image: drawing examples/game_ui_demo/icon.png for 5 s")
    if type(vise.timer) == "table" and type(vise.timer.after) == "function" then
        vise.timer.after(5000, function()
            image_until = 0.0
        end)
    end
end

local function demo_sound()
    local ok = GameUI.sound("examples/game_ui_demo/click.wav")
    result("sound", ok)
end

local function demo_radio_read()
    local station, station_err = GameUI.radio.station()
    local genre, genre_err = GameUI.radio.genre()
    result("radio station read", station, station_err)
    result("radio genre read", genre, genre_err)
end

local function self_test()
    report_capabilities()
    demo_hint()
    demo_prompt()
    demo_blip()
    demo_label()
    demo_radio_read()
    demo_sound()
    demo_image()
end

local function close_everything()
    close_all()
    result("close all", true)
end

-- VISE menu page -------------------------------------------------------------
local bridge: any = nil
if okBridge then
    bridge = MenuBridge.new()
    local page = bridge:add_menu("game_ui_demo", "GameUI Demo", "Try every GameUI surface. Results go to vise.log.")
    page:add_action("caps", "Log capabilities", "Write every surface state to vise.log.", report_capabilities)
    page:add_action("selftest", "Run self-test", "Hint, prompt, blip, label, radio read, sound and image.", self_test)
    page:add_action("hint", "Hint box", "The title's own hint box.", demo_hint)
    page:add_action("ask", "List page / ask", "The title's list menu with a hint.", demo_ask)
    page:add_action("prompt", "Prompt on player", "An interaction prompt with a press callback.", demo_prompt)
    page:add_action("notice_tip", "Notice: tip", "HUD message type 4.", function() demo_notice("tip") end)
    page:add_action("notice_toast", "Notice: toast", "HUD message type 11.", function() demo_notice("toast") end)
    page:add_action("notice_banner", "Notice: banner", "HUD message type 0.", function() demo_notice("banner") end)
    page:add_action("notice_big", "Notice: big", "HUD message type 1.", function() demo_notice("big") end)
    page:add_action("notice_card", "Notice: card", "HUD message type 12 with a picture.", function() demo_notice("card") end)
    page:add_action("notice_choice", "Notice: choice", "HUD message type 7 with answers.", function() demo_notice("choice") end)
    page:add_action("hud", "HUD message", "The HUD message manager's toast.", demo_hud)
    page:add_action("group", "Interaction group", "The title's interaction menu.", demo_group)
    page:add_action("page", "Own page", "A page in the title UI.", demo_page)
    page:add_action("movie", "Own movie", "A Scaleform movie page.", demo_movie)
    page:add_action("phone_app", "Phone: app", "Add an app to the phone grid.", demo_phone_app)
    page:add_action("phone_reminder", "Phone: reminder", "Add a reminder.", demo_phone_reminder)
    page:add_action("phone_message", "Phone: message", "Send a WhatUp message.", demo_phone_message)
    page:add_action("phone_post", "Phone: post", "Add a social feed post.", demo_phone_post)
    page:add_action("phone_wallpaper", "Phone: wallpaper", "Set the wallpaper.", demo_phone_wallpaper)
    page:add_action("phone_picture", "Phone: picture", "Add a phone picture.", demo_phone_picture)
    page:add_action("pause", "Pause row", "Add a row to the pause menu.", demo_pause_row)
    page:add_action("settings", "Settings row", "Add a Settings section and toggle.", demo_settings)
    page:add_action("radio_add", "Radio: station", "Add a station and wheel tile.", demo_radio_add)
    page:add_action("radio_read", "Radio: read", "Read the current station/genre.", demo_radio_read)
    page:add_action("blip", "Minimap blip", "Add a blip at the player.", demo_blip)
    page:add_action("label", "Text label", "Set INTERACT_OPEN to GAMEUI OPEN.", demo_label)
    page:add_action("image", "Overlay image", "Draw the demo icon for 5 s.", demo_image)
    page:add_action("sound", "Sound", "Play the demo click.", demo_sound)
    page:add_action("close", "Close everything", "Remove the demo's prompts, menu, blips and label.", close_everything)
    bridge:sync(true)
else
    log("menu_bridge unavailable; use F7 for the capability report")
end

if type(vise.on_unload) == "function" then
    vise.on_unload(function()
        close_all()
    end)
end

vise.on_tick(function(_dt: number)
    if bridge ~= nil then
        bridge:poll()
    end
    GameUI.update()
    if image_until > 0.0 then
        image_until = math.max(0.0, image_until - _dt)
    end
    if vise.input.just_pressed("F7") then
        report_capabilities()
        demo_hint()
    end
end)

vise.ui.on_hud(function()
    if image_until > 0.0 then
        GameUI.image("examples/game_ui_demo/icon.png", 80, 80, 128, 128, 1, 1, 1, 1)
    end
end)

log("loaded; F7 = capability report, VISE Menu -> Extensions -> GameUI Demo")

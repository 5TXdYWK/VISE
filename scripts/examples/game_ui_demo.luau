--!strict
-- GameUI demo: try every surface the framework knows about.
--
-- Press F7 for the demo list (the title's own list menu).  Every action logs
-- PASS / SKIP / FAIL and the reason; native-only surfaces say "native bridge
-- not installed" until the native GameUI bridge is in the build.  Nothing is
-- faked.
--
-- Assets used by the image/sound actions:
--   scripts/examples/game_ui_demo/icon.png
--   scripts/examples/game_ui_demo/click.wav

local GameUI = require("game_ui")

local function log(message: string)
    vise.log("game_ui_demo: " .. message)
end

local function result(name: string, ok: any, err: any)
    local state = if ok == true or (type(ok) == "number" and ok > 0) then "PASS" else "SKIP/FAIL"
    local suffix = if err ~= nil then " - " .. tostring(err)
        elseif state == "SKIP/FAIL" then " - (no reason)"
        else ""
    log(string.format("%-18s %s%s", name, state, suffix))
end

local function capability(name: string): string
    local value = GameUI.capabilities[name]
    return if value == nil or value == false then "false" else tostring(value)
end

local function report_capabilities()
    local keys = {
        "hint", "notice", "prompt", "group", "menu", "ask", "page", "movie", "hud",
        "phone", "pause", "settings", "radio", "blip", "map", "label", "image", "sound",
        "notice_kinds", "phone_apps", "phone_reminders", "phone_messages", "phone_feed",
        "phone_wallpaper", "phone_pictures", "pause_rows", "settings_rows", "radio_stations",
    }
    -- The log allows 16 lines and 256 bytes each per tick, so report in chunks
    -- instead of one line per surface.
    local line: { string } = {}
    for _, key in ipairs(keys) do
        line[#line + 1] = string.format("%s=%s", key, capability(key))
        if #line == 7 then
            log("capability " .. table.concat(line, " "))
            line = {}
        end
    end
    if #line > 0 then
        log("capability " .. table.concat(line, " "))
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
local map_until = 0.0
local map_ids: { number } = {}

local function close_prompt()
    if active_prompt ~= nil then
        pcall(active_prompt.remove, active_prompt)
        active_prompt = nil
    end
end

local function clear_demo_pois()
    for _, id in ipairs(map_ids) do
        GameUI.map.remove_poi(id)
    end
    map_ids = {}
    map_until = 0.0
end

local function close_all()
    close_prompt()
    GameUI.close_all()
    clear_demo_pois()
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
    local id, err = GameUI.page({
        id = "game_ui_demo",
        title = "GAMEUI DEMO",
        body = "A page of ours on the title's alert screen.",
        buttons = { "Continue", "Close" },
        background = 6,
        on_button = function(slot: number)
            result("page button", true, "slot " .. tostring(slot))
        end,
    })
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
    -- Load under the stock wallpaper asset name so the asset override answers
    -- the phone's own wallpaper lookup. The blurred copy is loaded too.
    if type(vise.gameui) == "table" and type(vise.gameui.picture_load) == "function" then
        vise.gameui.picture_load("examples/game_ui_demo/wallpaper.png",
            "phone_home_background_01_blurred")
    end
    local ok, err = GameUI.phone.wallpaper({
        path = "examples/game_ui_demo/wallpaper.png",
        name = "phone_home_background_01",
    })
    result("phone wallpaper", ok, err)
end

local function demo_phone_picture()
    local id, err = GameUI.phone.picture({ path = "examples/game_ui_demo/icon.png", name = "GameUI Demo" })
    result("phone picture", id, err)
end

-- Log every phone call at the native table, plus the reported capabilities and
-- the core status line, so a failing surface says why.
local function demo_phone_probe()
    local engine = if type(vise.gameui) == "table" then vise.gameui else nil
    local available = engine ~= nil and type(engine.available) == "function" and engine.available()
    log("phone probe: available=" .. tostring(available))
    if engine ~= nil and type(engine.status) == "function" then
        log("phone probe status: " .. tostring(engine.status()))
    end
    log(string.format(
        "phone probe caps: phone=%s apps=%s reminders=%s messages=%s feed=%s wallpaper=%s pictures=%s",
        capability("phone"), capability("phone_apps"), capability("phone_reminders"),
        capability("phone_messages"), capability("phone_feed"), capability("phone_wallpaper"),
        capability("phone_pictures")))
    local phone = if engine ~= nil then engine.phone else nil
    if type(phone) ~= "table" then
        log("phone probe: vise.gameui.phone missing")
        return
    end
    local function probe(name: string, f: any, ...)
        if type(f) ~= "function" then
            log("phone probe " .. name .. ": missing")
            return
        end
        local ok, a, b = pcall(f, ...)
        log(string.format("phone probe %s: ok=%s a=%s (%s) b=%s (%s)",
            name, tostring(ok), tostring(a), type(a), tostring(b), type(b)))
    end
    probe("app_add", phone.app_add, "game_ui_demo", "GameUI Demo", nil)
    probe("reminder_add", phone.reminder_add, "GameUI Demo", "A reminder from the demo.")
    probe("message_send", phone.message_send, "GameUI", "A WhatUp message.")
    probe("feed_post", phone.feed_post, "GameUI Demo", "A social post.", nil)
    probe("wallpaper_set", phone.wallpaper_set, "0x1")
    probe("picture_set", phone.picture_set, "0x1")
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
    if type(id) ~= "number" or id <= 0 then
        -- Separate the facade/adapter from the core: call the native directly.
        if type(vise.gameui) == "table" and type(vise.gameui.radio) == "table" then
            local raw, why = vise.gameui.radio.station_add("GameUI Demo", nil)
            log(string.format("radio probe: raw=%s type=%s why=%s",
                tostring(raw), type(raw), tostring(why)))
            log("radio probe status: " .. tostring(vise.gameui.status()))
        end
        return
    end
    GameUI.hint("GAMEUI DEMO", "Radio station added. Open the radio wheel and cycle to the end.")
    -- The registry slot keeps the stock WKTT key; relabel that hash so the
    -- station shows our name instead of WKTT.
    local label_ok, label_err = GameUI.set_label(0x8AA15692, "GameUI Demo")
    result("radio label", label_ok, label_err)
    local ok, tile_err = GameUI.radio.set_tile(id, { picture = "examples/game_ui_demo/icon.png", label = "GameUI Demo" })
    result("radio tile", ok, tile_err)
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

-- Every blip style hash this demo knows or can name. The game draws only the
-- styles present in its metadata table; the rest create a handle with no icon.
-- The first two are the observed-visible waypoint styles.
local BLIP_STYLE_TOUR = {
    "BLIP_STYLE_WAYPOINT",
    "BLIP_STYLE_PLAYER_WAYPOINT",
    "BLIP_STYLE_NORTH",
    "BLIP_STYLE_DEBUG_PINK",
    "BLIP_STYLE_PLAYER",
    "BLIP_STYLE_COMPANION",
    "BLIP_STYLE_SHOP",
    "BLIP_STYLE_SERVICE",
    "BLIP_STYLE_ACTIVITY",
    "BLIP_STYLE_COLLECTIBLE",
    "BLIP_STYLE_MISSION",
    "BLIP_STYLE_OBJECTIVE",
    "BLIP_STYLE_POI",
    "BLIP_STYLE_AMBIENT",
    "BLIP_STYLE_CUSTOM",
    "BLIP_STYLE_DEFAULT",
    "BLIP_STYLE_PROPERTY",
    "BLIP_STYLE_VEHICLE",
    "BLIP_STYLE_HIDEOUT",
    "BLIP_STYLE_BOUNTY",
    "BLIP_STYLE_EVENT",
    "BLIP_STYLE_RADIUS",
}

-- One blip per known style in a line through the player, 25 m apart.
local function demo_map()
    local x, y, z = player_pos()
    if x == nil then
        result("map styles", false, "player position unavailable")
        return
    end
    clear_demo_pois()
    local count = #BLIP_STYLE_TOUR
    for i, style_name in ipairs(BLIP_STYLE_TOUR) do
        local style = vise.joaat(style_name)
        local category = string.lower(style_name)
        local ok, category_err = GameUI.map.category(category, { style = style })
        if not ok then
            log("map style " .. style_name .. ": " .. tostring(category_err))
            continue
        end
        local offset = (i - (count + 1) / 2) * 25
        local id, err = GameUI.map.poi(style_name, { x = x + offset, y = y, z = z },
            category, { persist = false })
        if id == nil then
            log("map style " .. style_name .. ": " .. tostring(err))
        else
            map_ids[#map_ids + 1] = id
        end
    end
    local open_ok, open_err = GameUI.map.open()
    log(string.format("map tour: %d styles, %d POIs, 25 m apart; open: %s",
        count, #map_ids, tostring(open_ok)))
    log("map open: " .. tostring(open_err))
    if #map_ids == 0 then
        GameUI.hud.show("toast", "GAMEUI MAP", "Map blips are not available in this build.")
        return
    end
    map_until = 45.0
    GameUI.hud.show("toast", "GAMEUI MAP", string.format(
        "%d blip styles in a line, 25 m apart, for 45 s.", #map_ids))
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

-- Game list demo menus -------------------------------------------------------
-- The title has one list; each pick closes it and the callback may open the
-- next page. No menu_bridge page, so this does not replace another mod's
-- custom VISE-menu page.
local open_main: any = nil

local function open_list(title: string, rows: { any }, on_select: (number) -> ())
    local ok, err = GameUI.menu(rows, {
        on_select = function(index: number, _label: any)
            on_select(index)
        end,
    })
    if not ok then
        result("menu " .. title, false, err)
    end
end

local function open_basics()
    open_list("Basics", {
        "Hint box", "Ask / list page", "Prompt on player", "Minimap blip",
        "Text label", "Radio read", "Overlay image", "Sound", "Back",
    }, function(index: number)
        if index == 1 then demo_hint()
        elseif index == 2 then demo_ask()
        elseif index == 3 then demo_prompt()
        elseif index == 4 then demo_blip()
        elseif index == 5 then demo_label()
        elseif index == 6 then demo_radio_read()
        elseif index == 7 then demo_image()
        elseif index == 8 then demo_sound()
        elseif index == 9 then open_main()
        end
    end)
end

local function open_notices()
    open_list("Notice kinds", {
        "Tip", "Toast", "Banner", "Big", "Card", "Choice", "Back",
    }, function(index: number)
        local kinds = { "tip", "toast", "banner", "big", "card", "choice" }
        if index >= 1 and index <= #kinds then
            demo_notice(kinds[index])
        elseif index == 7 then
            open_main()
        end
    end)
end

local function open_native_ui()
    open_list("HUD / group / page", {
        "HUD toast", "Interaction group", "Own page", "Own movie", "Back",
    }, function(index: number)
        if index == 1 then demo_hud()
        elseif index == 2 then demo_group()
        elseif index == 3 then demo_page()
        elseif index == 4 then demo_movie()
        elseif index == 5 then open_main()
        end
    end)
end

local function open_phone()
    open_list("Phone", {
        "App", "Reminder", "WhatUp message", "Feed post", "Wallpaper", "Picture",
        "Probe (log every phone call)", "Back",
    }, function(index: number)
        if index == 1 then demo_phone_app()
        elseif index == 2 then demo_phone_reminder()
        elseif index == 3 then demo_phone_message()
        elseif index == 4 then demo_phone_post()
        elseif index == 5 then demo_phone_wallpaper()
        elseif index == 6 then demo_phone_picture()
        elseif index == 7 then demo_phone_probe()
        elseif index == 8 then open_main()
        end
    end)
end

local function open_world_ui()
    open_list("Pause / Settings / radio", {
        "Add radio station", "Radio read (current station)", "Pause row",
        "Settings section + row", "Back",
    }, function(index: number)
        if index == 1 then demo_radio_add()
        elseif index == 2 then demo_radio_read()
        elseif index == 3 then demo_pause_row()
        elseif index == 4 then demo_settings()
        elseif index == 5 then open_main()
        end
    end)
end

open_main = function()
    open_list("GameUI Demo", {
        "Capabilities", "Basics", "Notice kinds", "HUD / group / page",
        "Phone", "Pause / Settings / radio", "Add radio station", "Map blips",
        "Run self-test", "Close everything",
    }, function(index: number)
        if index == 1 then report_capabilities()
        elseif index == 2 then open_basics()
        elseif index == 3 then open_notices()
        elseif index == 4 then open_native_ui()
        elseif index == 5 then open_phone()
        elseif index == 6 then open_world_ui()
        elseif index == 7 then demo_radio_add()
        elseif index == 8 then demo_map()
        elseif index == 9 then self_test()
        elseif index == 10 then close_everything()
        end
    end)
end

if type(vise.on_unload) == "function" then
    vise.on_unload(function()
        close_all()
    end)
end

local boot_probed = false
vise.on_tick(function(_dt: number)
    if not boot_probed then
        boot_probed = true
        if type(vise.gameui) == "table" and type(vise.gameui.radio) == "table" then
            local raw, why = vise.gameui.radio.station_add("GameUI Demo", nil)
            log(string.format("radio boot probe: raw=%s type=%s why=%s",
                tostring(raw), type(raw), tostring(why)))
        else
            log("radio boot probe: vise.gameui.radio missing")
        end
    end
    GameUI.update()
    if image_until > 0.0 then
        image_until = math.max(0.0, image_until - _dt)
    end
    if map_until > 0.0 then
        map_until = math.max(0.0, map_until - _dt)
        if map_until == 0.0 then
            clear_demo_pois()
            log("map blips cleared")
        end
    end
    if vise.input.just_pressed("F7") then
        if GameUI.is_menu_open() then
            GameUI.close_menu()
        else
            open_main()
        end
    end
end)

vise.ui.on_hud(function()
    if image_until > 0.0 then
        GameUI.image("examples/game_ui_demo/icon.png", 80, 80, 128, 128, 1, 1, 1, 1)
    end
end)

log("loaded; press F7 for the GameUI demo list")

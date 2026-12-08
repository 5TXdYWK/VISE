--!strict
-- The game's own list menu (the vertical list a fridge or a cupboard opens)
-- with your own rows, using scripts/lib/list_menu_helpers.luau.
--
-- Numpad+ : open a three-row list; A picks a row and closes it
-- Numpad- : open the same list, but it stays open after each pick
-- In the list: up / down on the d-pad move the highlight, B closes it.
-- The script logs every pick. Rows 1 and 2 are your own words; row 3 is a
-- game text label (INTERACT_OPEN) shown with the game's own word.
--
-- See list_menu_helpers.luau for the natives underneath.

local ListMenu = require("list_menu_helpers")

local ROWS: { string | number } ={ "Say hello", "Wave goodbye", vise.joaat("INTERACT_OPEN") }
local NAMES = { "Say hello", "Wave goodbye", "the game's INTERACT_OPEN" }

local function log(message: string)
    vise.log("list_menu: " .. message)
end

if not vise.native.available() then
    log("natives are not available here (offline host); nothing to do")
    return
end

local picks = 0

local function open(stay_open: boolean)
    -- Open on the row that was highlighted last time.
    local ok, why = ListMenu.open(ROWS, { highlight = ListMenu.highlighted(), stay_open = stay_open })
    if not ok then
        log("no list: " .. tostring(why))
    elseif stay_open then
        log("list open; it stays open after a pick, B closes it")
    else
        log("list open; A picks a row, B closes it")
    end
end

log("loaded; Numpad+ = a list that closes on a pick, Numpad- = one that stays open")

vise.on_tick(function(_dt: number)
    if vise.input.just_pressed("ADD") then
        open(false)
    elseif vise.input.just_pressed("SUBTRACT") then
        open(true)
    end
    local event, row = ListMenu.update()
    if event == "picked" and row ~= nil then
        picks += 1
        log(string.format("picked row %d (%s); %d pick(s) so far", row, NAMES[row], picks))
    elseif event == "back" then
        log("closed with B")
    end
end)

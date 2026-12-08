--!strict
-- A text message in the game's phone: one of the game's own messages, added
-- to the end of the thread it belongs to, with your own words if you like.
--
-- Numpad6 : add the message below to its thread, reading "Meet me at the pier."
--           Open the phone's Messages app (or the thread again) to see it.
--
-- The message is one of the "Lucia" thread on Jason's phone. A message of a
-- thread the player has no messages in yet starts that thread: it shows as a
-- new conversation at the top of the Messages list.
--
-- Underneath: VISE::_ADD_TEXT_MESSAGE, offered when the game's profile has
-- hooks.text_messages (profiles/1.0.2.1.json does), and VISE::_SET_TEXT_LABEL
-- for the words. The message is delivered for good: it goes into the game's
-- saved messages too, so from the game's next save on it is in the thread
-- whenever that save is loaded, with the game's own words once the label is
-- cleared. Try it on a copy of your save.

local MESSAGE = 0xF26D2F0F -- a message's hash in the game's text message tables
local WORDS = "Meet me at the pier."

local function log(message: string)
    vise.log("text_message: " .. message)
end

if not vise.native.available() then
    log("natives are not available here (offline host); nothing to do")
    return
end

local function add_message()
    -- The words first, so the message never shows with the game's. For most
    -- messages the text label is the message's own hash.
    local labelled, shown = pcall(vise.native.call, "VISE::_SET_TEXT_LABEL", "u32,str->b", MESSAGE, WORDS)
    if not labelled or not shown then
        log("the message keeps the game's words")
    end

    local ok, added = pcall(vise.native.call, "VISE::_ADD_TEXT_MESSAGE", "u32->b", MESSAGE)
    if not ok then
        log("this VISE can't add text messages: " .. tostring(added))
    elseif added then
        log("added; open the thread to see it")
    else
        log("not added: no such message, no messages in its thread yet, or it is there already")
    end
end

log("loaded; Numpad6 = add the message")

vise.on_tick(function(_dt: number)
    if vise.input.just_pressed("NUMPAD6") then
        add_message()
    end
end)

-- The label's words outlive the script unless cleared.
vise.on_unload(function(_reason: string)
    pcall(vise.native.call, "VISE::_CLEAR_TEXT_LABEL", "u32->b", MESSAGE)
end)

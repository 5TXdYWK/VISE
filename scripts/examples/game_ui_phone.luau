--!strict
-- Native Game UI phone example (vise.gameui.phone.*).
--
-- The phone surfaces are exposed but answer NOT_SUPPORTED in this phase: the
-- home grid, reminders, WhatUp, feed and wallpaper are script-heap objects
-- owned by the phone's script. The calls and their argument checks are in
-- place so the API is ready when that object layer lands. The offline path and
-- a host without the bridge both return clear reasons.

local started = false

vise.on_tick(function(_dt)
    if started then
        return
    end
    started = true

    if type(vise.gameui) ~= "table" then
        vise.log("vise.gameui is not available in this host")
        return
    end
    if not vise.gameui.available() then
        vise.log("game ui: " .. tostring(vise.gameui.status()))
        return
    end

    local app, app_err = vise.gameui.phone.app_add("vise_demo", "VISE", nil)
    vise.log("phone app: " .. tostring(app) .. " / " .. tostring(app_err))
    local reminder, reminder_err = vise.gameui.phone.reminder_add("VISE", "Reminder body")
    vise.log("phone reminder: " .. tostring(reminder) .. " / " .. tostring(reminder_err))
    local message, message_err = vise.gameui.phone.message_send("vise_thread", "Hello")
    vise.log("phone message: " .. tostring(message) .. " / " .. tostring(message_err))
    local post, post_err = vise.gameui.phone.feed_post("VISE post", "Feed body")
    vise.log("phone feed: " .. tostring(post) .. " / " .. tostring(post_err))
    local wall, wall_err = vise.gameui.phone.wallpaper_set("0x1")
    vise.log("phone wallpaper: " .. tostring(wall) .. " / " .. tostring(wall_err))
    local pic, pic_err = vise.gameui.phone.picture_set("0x1")
    vise.log("phone picture: " .. tostring(pic) .. " / " .. tostring(pic_err))
end)

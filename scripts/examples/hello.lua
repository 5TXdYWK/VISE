-- Minimal VISE script. Drop a file like this in scripts/ once the
-- Luau plugin is running; it is the intended surface, not a stub API.

vise.log("info", "hello from luau")

vise.on_tick(function(dt)
    -- dt is seconds since the last tick delivered to this script.
end)

-- Yield this script's fiber. The game thread keeps running.
vise.wait(1000)
vise.log("info", "one second later")

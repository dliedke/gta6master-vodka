assert(gta6master == gta6trainer, "scripts written for the old name gta6master must keep working")
local trainer = gta6trainer.trainer

local names = trainer.list()
assert(type(names) == "table" and #names > 0, "trainer.list returned no options")
local seen = {}
for _, name in ipairs(names) do
    assert(type(name) == "string" and not seen[name], "duplicate trainer option " .. tostring(name))
    seen[name] = true
    assert(type(trainer.available(name)) == "boolean")
    local enabled = trainer.enabled(name)
    assert(type(enabled) == "boolean")
    -- Reasserting the current state never queues anything and always succeeds.
    assert(trainer.set(name, enabled) == true)
    if not enabled and not trainer.available(name) then
        local ok, err = trainer.set(name, true)
        assert(ok == nil and err:find("unavailable"), name .. ": " .. tostring(err))
    end
end
assert(seen.invincibility and seen.no_collision and seen.never_wanted and seen.noclip)

for _, call in ipairs({ trainer.available, trainer.enabled }) do
    local value, err = call("no_such_option")
    assert(value == nil and err:find("unknown"))
end
local ok, err = trainer.set("no_such_option", true)
assert(ok == nil and err:find("unknown"))
ok, err = trainer.set("no_collision", 1)
assert(ok == nil and err:find("boolean"))

assert(seen.hold_clock and seen.hold_weather and seen.infinite_focus)
ok, err = trainer.set("no_collision", true, 5)
assert(ok == nil and (err:find("no values") or err:find("unavailable")), tostring(err))

-- The test host has no game, so tracker removal is unavailable and refused.
assert(trainer.tracker_pending() == false)
ok, err = trainer.remove_tracker()
assert(ok == nil and err:find("unavailable"), tostring(err))

-- Actions: every name is listed once, describes its arguments and reports availability.
local actions = trainer.actions()
assert(type(actions) == "table" and #actions > 90, "trainer.actions returned " .. #actions)
local action_seen = {}
for _, name in ipairs(actions) do
    assert(not action_seen[name], "duplicate trainer action " .. name)
    action_seen[name] = true
    assert(type(trainer.action_args(name)) == "string")
    local available = trainer.action_available(name)
    assert(type(available) == "boolean")
    if not available then
        ok, err = trainer.run(name)
        assert(ok == nil and err:find("unavailable"), name .. ": " .. tostring(err))
    end
end
assert(action_seen.teleport_to_waypoint and action_seen.spawn_vehicle and action_seen.remove_tracker)
for _, call in ipairs({ trainer.action_args, trainer.action_available, trainer.run }) do
    local value, message = call("no_such_action")
    assert(value == nil and message:find("unknown"))
end
-- Always-available actions validate their arguments before doing anything.
ok, err = trainer.run("set_move_rate", 500)
assert(ok == nil and err:find("multiplier must be a number from"), tostring(err))
ok, err = trainer.run("set_move_rate", "fast")
assert(ok == nil and err:find("multiplier"), tostring(err))
ok, err = trainer.run("set_noclip_speed", 50)
assert(ok == nil and err:find("factor must be a number from"), tostring(err))
ok, err = trainer.run("set_body_shape", "lucia", 50, 500)
assert(ok == nil and err:find("muscle"), tostring(err))
ok, err = trainer.run("set_body_shape", "nobody", 50, 0)
assert(ok == nil, "set_body_shape accepted an unknown character")
assert(trainer.run("set_body_shape", "jason", -20, 30))

-- Catalogues: the built-in weapon list is always there; unknown kinds are refused.
local weapons = trainer.catalog("weapons")
assert(type(weapons) == "table" and #weapons > 0)
for _, kind in ipairs({ "ammo_types", "weapon_collections", "vehicles", "locations", "weather" }) do
    assert(type(trainer.catalog(kind)) == "table", kind)
end
ok, err = trainer.catalog("cars")
assert(ok == nil and err:find("catalog expects"))

gta6trainer.log("Trainer API smoke passed")

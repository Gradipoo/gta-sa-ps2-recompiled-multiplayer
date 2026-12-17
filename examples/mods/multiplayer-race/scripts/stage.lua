-- The world of a race: its car, the checkpoints, the dots on the map. The player's own car and place, the ground and the sounds: modes/lib/own.lua.
local track, T = require("track"), require("words").text
local M = require("lib/own")

-- ---- the race's car ----
-- One of cars.lua, the same for everybody; near the colour the player has on the map (the numbers are those of the game's car colours)
local PAINT = { 1, 86, 5, 65, 93, 6, 3, 79 }
function M.race_car(model, number) M.model, M.paint, M.fresh = model, PAINT[number], true end

-- Puts this player at a place in the race's car, a new one where the last is wrecked or left, and waits until the street there is loaded. Called
-- from a thread. hold: the car stays held where it is, until M.let_go().
function M.place(x, y, z, h, hold)
  player.setControl(false)
  local car = M.car
  if not car or M.fresh or player.vehicle() ~= car or vehicle.isDead(car) then
    M.get_out()
    if car then M.drop(car) end
    car = nil
  end
  game.native("LOAD_SCENE", x, y, z)
  game.native("REQUEST_COLLISION", x, y)
  if car then
    vehicle.freeze(car, true)
    vehicle.setPosition(car, x, y, z + 1.5)
  else
    player.teleport(x, y, z + 1)
  end
  z = (M.ground(x, y, z, not car) or z) + 1
  if not car then
    local why
    car, why = world.spawnVehicle(M.model, x, y, z, h)
    if not car then player.setControl(true) log("no car: " .. tostring(why)) hud.toast(T"No race: there is no car for you") return false end
    M.car, M.made, M.fresh = car, M.model, nil
    if M.paint then vehicle.setColours(car, M.paint, M.paint) else M.paint = vehicle.colours(car) end
    vehicle.enter(car)
  else
    vehicle.setPosition(car, x, y, z)
    vehicle.setHeading(car, h)
    vehicle.repair(car)
    vehicle.setHealth(car, 1000)
  end
  vehicle.freeze(car, false)
  wait(400) -- onto its wheels
  M.held = nil
  if hold then
    vehicle.freeze(car, true)
    M.held = car
  end
  M.look_ahead()
  if not hold then player.setControl(true) end
  return true
end
function M.let_go()
  if M.held then vehicle.freeze(M.held, false) M.held = nil end
  player.setControl(true)
end

-- the next checkpoint of a race, and the one after it as a small dot
local shown = {}
function M.hide()
  local old = shown
  shown = {}
  if old.ring then world.removeCheckpoint(old.ring) end
  if old.dot then map.removeBlip(old.dot) end
  if old.after then map.removeBlip(old.after) end
end
function M.show(t, n)
  M.hide()
  local p, q = track.point(t, n), track.point(t, n + 1)
  if not p then return end
  shown.ring = q and world.addCheckpoint(p.x, p.y, p.z, 6, q.x, q.y, q.z) or not q and world.addCheckpoint(p.x, p.y, p.z, 6) or nil
  shown.dot = map.addBlip(p.x, p.y, p.z, 0xFFC040, 4)
  if q then shown.after = map.addBlip(q.x, q.y, q.z, 0xA0A0A0, 2) end
end

return M

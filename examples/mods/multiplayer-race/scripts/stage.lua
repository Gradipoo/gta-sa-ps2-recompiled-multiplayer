-- Everything that touches the world: getting a car to its place, the checkpoints, the dots on the map, the sounds.
local track, words = require("track"), require("words")
local T, K = words.text, words.key
local M = {}

M.CARS = { "Sultan", "Infernus", "Elegy", "Banshee", "Comet", "Buffalo", "Sanchez", "NRG-500" } -- as in mod.ini
local CARS = { Sultan = 560, Infernus = 411, Elegy = 562, Banshee = 429, Comet = 480, Buffalo = 402, Sanchez = 468, ["NRG-500"] = 522 }
-- no good for a race on a road: boats, aircraft, trains, trailers, toy cars
local NOT = {}
for id in ("417 425 430 435 441 446 447 449 450 452 453 454 460 464 465 469 472 473 476 484 487 488 493 497 501 511 512 513 519 520 537 538 539 548 553 563 564 569 570 577 584 590 591 592 593 594 595 606 607 608 610 611"):gmatch("%d+") do
  NOT[tonumber(id)] = true
end

local TICK, PASS, GO = 1056, 1058, 1057 -- the game's own race sounds
M.TICK, M.PASS, M.GO = TICK, PASS, GO
function M.sound(id)
  local x, y, z = player.position()
  if x then game.native("REPORT_MISSION_AUDIO_EVENT_AT_POSITION", x, y, z, id) end
end

-- the car this player drives, if it can race
local function own_car()
  local car = player.vehicle()
  if not car or vehicle.isDead(car) or NOT[vehicle.model(car)] then return nil end
  local p = multiplayer.active() and multiplayer.player(multiplayer.id())
  if p and p.inVehicle and p.seat ~= 0 then return nil end -- a passenger in a friend's car
  return car
end

-- why this player cannot be brought to a race now, or nil
function M.busy()
  if not player.isPlaying() or player.health() == 0 then return K"not now" end
  if player.interior() ~= 0 then return K"leave the building first" end
  if player.onMission() then return K"finish your mission first" end
end

-- Puts this player at a place, in their own car or a new one, and waits until the street there is loaded. Called from a thread.
-- hold: the car stays held where it is, until M.let_go(). suits: what somebody without a car gets on this track.
function M.place(x, y, z, h, hold, suits)
  player.setControl(false)
  local car = own_car()
  if not car and player.vehicle() then
    local px, py, pz = player.position()
    game.native("WARP_CHAR_FROM_CAR_TO_COORD", player.ped(), px + 3, py, pz)
    wait(100)
  end
  game.native("LOAD_SCENE", x, y, z)
  game.native("REQUEST_COLLISION", x, y)
  if car then
    M.model, M.paint = vehicle.model(car), { vehicle.colours(car) }
    vehicle.freeze(car, true)
    vehicle.setPosition(car, x, y, z + 1.5)
  else
    player.teleport(x, y, z + 1)
  end
  local ground
  for _ = 1, 50 do -- 5 s: the ground is there when the game finds one near the height we know
    local g = world.groundZ(x, y, z + 4)
    if g and g ~= 0 and math.abs(g - z) < 6 then ground = g break end
    game.native("REQUEST_COLLISION", x, y)
    if not car then player.teleport(x, y, z + 1) end -- on foot nothing holds us up
    wait(100)
  end
  z = (ground or z) + 1
  if not car then
    local why
    car, why = world.spawnVehicle(M.model or CARS[suits or settings.get("car")] or 560, x, y, z, h)
    if not car then player.setControl(true) log("no car: " .. tostring(why)) hud.toast(T"No race: there is no car for you") return false end
    if M.model and M.paint[1] then vehicle.setColours(car, M.paint[1], M.paint[2]) end
    vehicle.enter(car)
    world.releaseVehicle(car) -- the game may take it away once nobody needs it
  else
    vehicle.setPosition(car, x, y, z)
    vehicle.setHeading(car, h)
    vehicle.repair(car)
    vehicle.setHealth(car, 1000)
  end
  M.model, M.paint = vehicle.model(car), { vehicle.colours(car) }
  vehicle.freeze(car, false)
  wait(400) -- onto its wheels
  M.held = nil
  if hold then
    vehicle.freeze(car, true)
    M.held = car
  end
  game.native("SET_CAMERA_BEHIND_PLAYER")
  game.native("RESTORE_CAMERA_JUMPCUT") -- at once, it does not fly here from where we were
  if not hold then player.setControl(true) end
  return true
end
function M.let_go()
  if M.held then vehicle.freeze(M.held, false) M.held = nil end
  player.setControl(true)
end
function M.forget_car() M.model, M.paint = nil, nil end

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

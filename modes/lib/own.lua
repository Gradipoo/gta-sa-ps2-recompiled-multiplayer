-- What a player had before a game, and gets back after it: the place and the car. Also what every game needs to bring a player somewhere: why not now,
-- the ground, the sounds. M.car is a car that the game gives the player (stage.lua of the races); it goes away again.
local words = require("lib/words")
local T, K = words.text, words.key
local M = {}

local TICK, PASS, GO = 1056, 1058, 1057 -- the game's own race sounds
M.TICK, M.PASS, M.GO = TICK, PASS, GO
function M.sound(id)
  local x, y, z = player.position()
  if x then game.native("REPORT_MISSION_AUDIO_EVENT_AT_POSITION", x, y, z, id) end
end

-- why this player cannot be brought to a game now, or nil
function M.busy()
  if M.returning or not player.isPlaying() or player.health() == 0 then return K"not now" end
  if player.interior() ~= 0 then return K"leave the building first" end
  if player.onMission() then return K"finish your mission first" end
end

-- The height of the ground at a place once it is loaded, or nil after 5 s: it is there when the game finds one near the height we know.
-- on_foot: this player waits there, and nothing holds them up.
function M.ground(x, y, z, on_foot)
  for _ = 1, 50 do
    local g = world.groundZ(x, y, z + 4)
    if g and g ~= 0 and math.abs(g - z) < 6 then return g end
    game.native("REQUEST_COLLISION", x, y)
    if on_foot then player.teleport(x, y, z + 1) end
    wait(100)
  end
end
function M.get_out()
  if not player.vehicle() then return end
  local x, y, z = player.position()
  game.native("WARP_CHAR_FROM_CAR_TO_COORD", player.ped(), x + 3, y, z)
  wait(100)
end
function M.look_ahead() -- at once, the camera does not fly here from where we were
  game.native("SET_CAMERA_BEHIND_PLAYER")
  game.native("RESTORE_CAMERA_JUMPCUT")
end

-- ---- the player's own car and place ----
-- During a race they wait: the car high above its place, held and not drawn. It is the same car afterwards, with all that was done to it, and
-- meanwhile it stands in nobody's way. (A car so far up is not shown to the others either.)
local UP, NEAR = 900, 60 -- metres
local BOAT, TRAIN = {}, {}
for id in ("430 446 452 453 454 472 473 484 493 539 595"):gmatch("%d+") do BOAT[tonumber(id)] = true end
for id in ("449 537 538 569 570 590"):gmatch("%d+") do TRAIN[tonumber(id)] = true end
local had, last, again = nil, nil, 0 -- what waits; the car this player drove last; when to look again

local function drives() -- the car this player sits at the wheel of
  local car = player.vehicle()
  local p = car and multiplayer.active() and multiplayer.player(multiplayer.id())
  if p and p.inVehicle and p.seat ~= 0 then return nil end -- a passenger in a friend's car
  return car
end
function M.note(now) -- while there is no race
  if now < again then return end
  again = now + 1000
  last = drives() or last
  game._ownCar(last) -- for a mode that is loaded later
end
-- what makes a car this player's: after a visit to the hospital the game has cleared all cars away, and a new one has to be like it
local function look_at(car)
  local l = { health = vehicle.health(car), paint = { vehicle.colours(car) }, job = game.native("GET_CURRENT_VEHICLE_PAINTJOB", car), parts = {} }
  for slot = 0, 16 do
    local part = game.native("GET_CURRENT_CAR_MOD", car, slot)
    if part and part > 0 then l.parts[#l.parts + 1] = part end
  end
  return l
end
local function dress(car, l)
  for _, part in ipairs(l.parts) do
    game.native("REQUEST_VEHICLE_MOD", part)
    for _ = 1, 30 do if game.native("HAS_VEHICLE_MOD_LOADED", part) then break end wait(50) end
    if game.native("HAS_VEHICLE_MOD_LOADED", part) then game.native("ADD_VEHICLE_MOD", car, part) end
    game.native("MARK_VEHICLE_MOD_AS_NO_LONGER_NEEDED", part)
  end
  if l.job and l.job >= 0 then game.native("GIVE_VEHICLE_PAINTJOB", car, l.job) end
  if l.paint[1] then vehicle.setColours(car, l.paint[1], l.paint[2]) end
  vehicle.setHealth(car, math.max(300, l.health or 1000))
end
local function beside() -- the car they got out of a moment ago: it would stand in the way, or be gone when they come back
  last = last or game._ownCar()
  if not last or not vehicle.model(last) or vehicle.isDead(last) then return nil end
  for _, p in ipairs(multiplayer.players()) do if p.vehicle == last then return nil end end
  local x, y, z = player.position()
  local d = vehicle.distanceTo(last, x, y, z)
  return d and d < NEAR and last or nil
end

function M.kept() return had ~= nil end
function M.forget() had, M.car = nil, nil end
function M.keep() -- before a race; once, also for several races in a row
  if had then return end
  player.setControl(false)
  local h = { h = player.heading() }
  h.x, h.y, h.z = player.position()
  had = h
  local driven = drives()
  if not driven and player.vehicle() then h.x = h.x + 3 end -- beside the friend's car
  local car = driven or beside()
  local model = car and vehicle.model(car)
  if not model or vehicle.isDead(car) or TRAIN[model] then return M.get_out() end
  h.car, h.model, h.look, h.driven, h.ch, h.boat = car, model, look_at(car), driven ~= nil, vehicle.heading(car), BOAT[model]
  h.cx, h.cy, h.cz = vehicle.position(car)
  h.air = not h.boat and vehicle.isInAir(car)
  if not driven then
    M.get_out()
    vehicle.enter(car)
  end
  game.native("STORE_CAR_CHAR_IS_IN", player.ped()) -- the game keeps it from now on
  game._track("h", car) -- and puts it beside the player should this script end before give_back()
  M.get_out()
  if (vehicle.health(car) or 0) < 300 then vehicle.setHealth(car, 300) end -- or it would burn up there
  vehicle.freeze(car, true)
  game.native("SET_CAR_VISIBLE", car, 0)
  vehicle.setPosition(car, h.cx, h.cy, h.cz + UP)
end
function M.world_gone() -- neither the race's car nor the own one is there: another game was loaded
  return M.car ~= nil and vehicle.model(M.car) ~= M.made and (not had or not had.car or vehicle.model(had.car) ~= had.model)
end

function M.drop(car) -- the car of the game goes
  if car and vehicle.model(car) == M.made then world.deleteVehicle(car) end
  if car then game._track("v", car, false) end
  M.car = nil
end
local function free_place(h, z) -- where the car was, or a little in front of it or behind it when something stands there
  local a = math.rad(h.ch)
  for _, d in ipairs{ 0, -8, 8, -16, 16 } do
    local x, y = h.cx - math.sin(a) * d, h.cy + math.cos(a) * d
    if not game.native("IS_AREA_OCCUPIED", x - 2, y - 2, z, x + 2, y + 2, z + 2, 0, 1, 0, 0, 0) then return x, y end
  end
  return h.cx, h.cy
end
local function let_down(h, x, y, z)
  local car = h.car
  if vehicle.model(car) == h.model and not vehicle.isDead(car) then
    vehicle.setPosition(car, x, y, z)
    vehicle.setHeading(car, h.ch)
    vehicle.freeze(car, false)
    game.native("SET_CAR_VISIBLE", car, 1)
  else -- it is lost: one like it
    car = world.spawnVehicle(h.model, x, y, z, h.ch)
    if not car then return log("the own car is lost") end
    dress(car, h.look)
  end
  game._track("h", h.car, false)
  last = car
  return car
end
function M.give_back() -- after it: exactly once, called from a thread
  local h = had
  if not h then return end
  M.returning = true
  for _ = 1, 80 do if multiplayer.watching() == nil then break end wait(100) end -- the view is still on its way back from somebody else
  if not player.isPlaying() or player.health() == 0 then -- first the hospital
    repeat wait(500) until player.isPlaying() and player.health() > 0
    wait(1500)
  end
  if player.onMission() or player.interior() ~= 0 then -- they went on to something else after the connection ended: not out of that
    if h.car then
      local car = let_down(h, h.cx, h.cy, h.cz + 0.5)
      if car then world.releaseVehicle(car) end
    end
    if M.car then world.releaseVehicle(M.car) end
    had, M.car, M.returning = nil, nil, nil
    player.setControl(true)
    return
  end
  player.setControl(false)
  if M.car then vehicle.freeze(M.car, false) end
  M.held = nil
  M.get_out()
  M.drop(M.car)
  game.native("LOAD_SCENE", h.x, h.y, h.z)
  player.teleport(h.x, h.y, h.z)
  local ground = M.ground(h.x, h.y, h.z - 1, not h.boat)
  local car
  if h.car then
    local z = h.cz
    if h.air then z = (world.groundZ(h.cx, h.cy, h.cz) or z) + 1.5 elseif not h.boat then z = (M.ground(h.cx, h.cy, h.cz - 0.8) or z - 0.8) + 1 end
    local x, y = h.cx, h.cy
    if not h.boat then x, y = free_place(h, z) end
    car = let_down(h, x, y, z)
  end
  if car and (h.driven or car ~= h.car) then
    vehicle.enter(car)
    if not h.driven then -- a new one: driven for a moment, it counts as the player's, and the next race does not clear it off the street
      wait(200)
      M.get_out()
    end
  end
  if not h.driven or not car then
    player.teleport(h.x, h.y, (ground or h.z - 1) + 1)
    player.setHeading(h.h)
  end
  if car then world.releaseVehicle(car) end -- as any other car again
  M.look_ahead()
  had, M.returning = nil, nil
  player.setControl(true)
end

return M

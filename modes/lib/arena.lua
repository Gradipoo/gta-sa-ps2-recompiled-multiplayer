-- Weapons and places: what this player carried before, the weapons of a game, where to stand up again. Everything here is called from a thread.
-- `fight` is the game: id, place, x, y, z, arms, others() (the fights' fight.lua, or round.lua).
local way, stage, K = require("lib/way"), require("lib/own"), require("lib/words").key
local M = {}

M.PLACES = {} -- the ready places of the game that uses this: { name =, x, y, z } each

-- type and bullets; the first one is in the hand
local ARMS = {
  { { 24, 140 }, { 22, 340 } },                                   -- Desert Eagle, 9mm
  { { 31, 300 }, { 25, 60 }, { 29, 300 }, { 24, 70 }, { 16, 3 } }, -- M4, shotgun, MP5, Desert Eagle, grenades
  { { 31, 500 }, { 27, 120 }, { 35, 8 }, { 16, 8 } },              -- M4, combat shotgun, rockets, grenades
  {},
}
local SLOTS = 13

-- ---- what they had ---- (their place and their car: stage.keep())
local had -- from keep() to give_back()
function M.keep()
  if had then return end
  local me = player.ped()
  had = { money = player.money(), weapon = player.weapon(), weapons = {} }
  for slot = 1, SLOTS do
    local kind, ammo = game.native("GET_CHAR_WEAPON_IN_SLOT", me, slot)
    if kind and kind > 0 and (ammo > 0 or kind < 16) then had.weapons[#had.weapons + 1] = { kind, math.max(1, ammo) } end
  end
end
function M.kept() return had ~= nil end
function M.forget() had = nil end -- no fight came of it, or another game was loaded

local function give(list, in_hand)
  game.native("REMOVE_ALL_CHAR_WEAPONS", player.ped())
  for _, w in ipairs(list) do player.giveWeapon(w[1], w[2]) end
  game.native("SET_CURRENT_CHAR_WEAPON", player.ped(), in_hand or 0)
end
function M.arm(kind) -- nil: the fight has ended meanwhile
  local l = ARMS[kind]
  if l then give(l, l[1] and l[1][1]) end
end

local function stand(x, y, z, h)
  if player.vehicle() then
    local px, py, pz = player.position()
    game.native("WARP_CHAR_FROM_CAR_TO_COORD", player.ped(), px + 2, py, pz)
  end
  game.native("CLEAR_CHAR_TASKS_IMMEDIATELY", player.ped())
  game.native("REQUEST_COLLISION", x, y)
  player.teleport(x, y, z + 1)
  player.teleport(x, y, (stage.ground(x, y, z, true) or z) + 1)
  player.setHeading(h)
  game.native("SET_CAMERA_BEHIND_PLAYER")
  game.native("RESTORE_CAMERA_JUMPCUT")
end

function M.give_back() -- exactly once: everything as it was before keep()
  local h = had
  if not h then return end
  if multiplayer.fallen() then multiplayer.revive(0) end
  multiplayer.fight() -- health and armour
  if not player.vehicle() then game.native("CLEAR_CHAR_TASKS_IMMEDIATELY", player.ped()) end -- they may lie there
  give(h.weapons, h.weapon)
  local more = h.money - player.money()
  if more ~= 0 then player.addMoney(more) end
  stage.give_back() -- the place and the car, as after a race
  had = nil
end

-- ---- where they stand up ----
local spots, spots_of = nil, nil
function M.centre(fight)
  local p = M.PLACES[fight.place]
  if p then return p[1], p[2], p[3] end
  return fight.x, fight.y, fight.z
end
function M.spots(fight) -- on the streets around the place, apart from each other; the same list in every game
  if spots_of == fight.id then return spots end
  local cx, cy, cz = M.centre(fight)
  local l = {}
  local function take(x, y, z)
    if not x or math.abs(z - cz) > 12 or way.flat({ x = x, y = y }, { x = cx, y = cy }) > 95 then return end
    for _, p in ipairs(l) do if way.flat(p, { x = x, y = y }) < 10 then return end end
    l[#l + 1] = { x = x, y = y, z = z }
  end
  for ring, far in ipairs{ 10, 25, 40, 55, 75 } do
    for k = 0, 9 do
      local angle = math.rad(k * 36 + ring * 15)
      take(map.road(cx + far * math.cos(angle), cy + far * math.sin(angle), cz))
    end
  end
  for k = 0, 7 do -- far from every street: a ring around the place
    if #l >= 8 then break end
    l[#l + 1] = { x = cx + 7 * math.cos(math.rad(k * 45)), y = cy + 7 * math.sin(math.rad(k * 45)), z = cz }
  end
  table.sort(l, function(a, b) return math.atan(a.y - cy, a.x - cx) < math.atan(b.y - cy, b.x - cx) end) -- around the place
  spots, spots_of = l, fight.id
  return l
end

-- How far apart they begin: the arena is as large as the fight
local FISTS = 4
local function apart(fight, all)
  if fight.arms == FISTS then return 15, 25 end
  if all <= 3 then return 40, 60 end
  return 60, 90
end
local function off(d, low, high) return d < low and (low - d) * 2 or d > high and d - high or 0 end -- too near is worse than too far
function M.first(fight, slot, all) -- the place of number `slot` of `all` at the start; every game works out the same
  local l = M.spots(fight)
  if all > 5 and fight.arms ~= FISTS then return l[(slot - 1) * #l // all + 1] end -- spread around
  local low, high = apart(fight, all)
  local best, least
  for i = 1, #l do -- from each spot: always the next one that fits best to those taken; the best of all these groups
    local group, taken, sum = { l[i] }, { [i] = true }, 0
    for _ = 2, math.min(all, #l) do
      local next_, worst
      for k, p in ipairs(l) do if not taken[k] then
        local w = 0
        for _, o in ipairs(group) do w = w + off(way.flat(p, o), low, high) end
        if not worst or w < worst - 0.01 then next_, worst = k, w end
      end end
      group[#group + 1], taken[next_], sum = l[next_], true, sum + worst
    end
    if not least or sum < least - 0.01 then best, least = group, sum end
  end
  return best[(slot - 1) % #best + 1]
end
-- Where somebody stands up again: near enough to be back in the fight, never beside an opponent, out of their sight if there is such a place; which
-- of these is chance, so that nobody waits there.
function M.away(fight)
  local low, high, least, close = 35, 60, 25, 47
  if fight.arms == FISTS then low, high, least, close = 15, 25, 12, 20 end
  local l, others = { table.unpack(M.spots(fight)) }, {}
  for _, n in ipairs(fight.others()) do
    local p = multiplayer.player(n)
    if p and p.x and not p.dead then others[#others + 1] = p end
  end
  if #others == 0 then return l[math.random(#l)] end
  for _, o in ipairs(others) do -- they may have gone away from the arena
    local turn = math.random() * 2 * math.pi
    for k = 0, 7 do
      local x, y, z = map.road(o.x + close * math.cos(turn + k * math.pi / 4), o.y + close * math.sin(turn + k * math.pi / 4), o.z)
      if x and math.abs(z - o.z) < 12 then l[#l + 1] = { x = x, y = y, z = z } end
    end
  end
  local good, other, wrong = {}, nil, nil
  for _, p in ipairs(l) do
    local near = 10000
    for _, o in ipairs(others) do near = math.min(near, way.flat(p, o)) end
    if near >= low and near <= high then
      table.insert(good, math.random(#good + 1), p)
    else
      local w = off(near, low, high) + (near < least and 1000 or 0)
      if not wrong or w < wrong then other, wrong = p, w end
    end
  end
  for i = 1, math.min(10, #good) do
    local seen = false
    for _, o in ipairs(others) do
      seen = seen or way.flat(good[i], o) < 150 and game.native("IS_LINE_OF_SIGHT_CLEAR", o.x, o.y, o.z + 0.7, good[i].x, good[i].y, good[i].z + 1.5, 1, 0, 0, 0, 0)
    end
    if not seen then return good[i] end
  end
  return good[1] or other
end

function M.go(fight, p) -- this player to a place, held there, looking to the middle
  local cx, cy = M.centre(fight) -- first: a game command lets the fight end meanwhile
  player.setControl(false)
  stand(p.x, p.y, p.z, way.heading(p, { x = cx, y = cy }))
end
function M.lie_down()
  player.setControl(false)
  if player.vehicle() then
    local x, y, z = player.position()
    game.native("WARP_CHAR_FROM_CAR_TO_COORD", player.ped(), x + 2, y, z)
  end
  game.native("CLEAR_CHAR_TASKS_IMMEDIATELY", player.ped())
  game.native("TASK_PLAY_ANIM", player.ped(), "KO_shot_front", "PED", 8.0, 0, 1, 1, 1, -1) -- stays down at the end
end

return M

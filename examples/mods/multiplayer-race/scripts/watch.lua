-- Who has finished (or is out) while the others still race: a ghost that nobody can touch, and the view goes to somebody who still races. Both are
-- the game's (multiplayer.ghost, multiplayer.watch); this file only decides when, and whom. Only M.tick may run game commands.
local race, T = require("race"), require("words").text
local M = { on = false }
local BIG = 3000 -- ms: the list of results after the finish, then the others
local since, want, mode, seen, again, held -- mode: "car": on in one's own car, "watch"

local function me() return multiplayer.id() or 1 end
local function where(n)
  local p = multiplayer.player(n)
  if p then return p.x, p.y end
end
function M.racers() -- the ones who still race and can be seen, the best first
  local l = {}
  for place, e in ipairs(race.standing(where)) do
    local p = e.id ~= me() and not e.p.time and not e.p.out and multiplayer.player(e.id)
    if p and p.x and not p.watching then l[#l + 1] = { id = e.id, place = place } end
  end
  return l
end
function M.list(now) return not M.on or now < since + BIG and mode == nil end -- whether the big list is up
function M.who() -- the player watched now, and their place; nil: the own car
  local n = M.on and multiplayer.watching()
  if not n or n == 0 then return nil end
  for _, r in ipairs(M.racers()) do if r.id == n then return n, r.place end end
  return n
end
function M.next()
  if not M.on or mode ~= "watch" then return end
  local l = M.racers()
  local at = 0
  for i, r in ipairs(l) do if r.id == want then at = i end end
  if #l > 0 then want, again = l[at % #l + 1].id, 0 end
end
function M.switch() -- one's own car, or the others
  if not M.on then return end
  mode, again = mode == "watch" and "car" or "watch", 0
end
function M.skip() if M.on and mode == nil then mode, again = "watch", 0 end end -- the list is read

local function no_car() -- wrecked or lost: nothing to drive along with
  local car = player.vehicle()
  if not car then return "lost" end
  return (vehicle.isDead(car) or vehicle.health(car) < 250) and "wreck"
end
local function pressed(what, down)
  local new = down and held[what] == false
  held[what] = down and true or false
  return new
end

local RACING = { placing = true, ready = true, countdown = true, racing = true }
local empty, tell = false, 0
local function streets(now) -- free for everybody in the race until it is over for all; said again now and then: loading a game takes it back
  local on = multiplayer.active() and (RACING[race.phase] or race.phase == "finished" and not race.over) or false
  if on == empty and (not on or now < tell) then return end
  empty, tell = on, now + 1000
  multiplayer.emptyStreets(on)
end

function M.tick(now)
  streets(now)
  local on = race.phase == "finished" and not race.over and multiplayer.active()
  if on ~= M.on then
    M.on = on
    multiplayer.ghost(on)
    multiplayer.watch()
    since, want, mode, seen, again, held = now, nil, nil, 0, 0, {}
  end
  if not on then return end
  local busy = ui.isOpen()
  local out = pressed("out", (multiplayer.getOut()))
  local next_ = pressed("next", pad.down("cross") or pad.device() ~= "touch" and keys.down("Left click"))
  if out and not busy then M.switch() elseif next_ and not busy then M.next() end
  if mode == nil and now > since + BIG then mode = "watch" end
  if mode ~= "watch" and now > since + 500 and now > seen then
    seen = now + 300
    local why = no_car()
    if why == "wreck" or why and mode then
      if mode == "car" then hud.toast(T"You have no car to drive") end
      mode, again = "watch", 0
    end
  end
  if not M.on or now < again then return end
  again = now + 500
  if mode ~= "watch" then return multiplayer.watch() end
  local l = M.racers()
  local still = false
  for _, r in ipairs(l) do still = still or r.id == want end
  if not still then want = l[1] and l[1].id end
  if want then multiplayer.watch(want) end
end

return M

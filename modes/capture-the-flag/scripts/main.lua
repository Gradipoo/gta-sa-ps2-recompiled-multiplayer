-- Capture the flag: two teams, two bases, a flag each. Touch the other team's flag to take it, and bring it to your own base while your own flag is there.
-- How it is played, and why nobody carries a flag by car: README.md. Everything that is not a rule of this game is in modes/lib (docs/MULTIPLAYER_MODES.md).
local mode = require("lib/mode")
local T, K = mode.T, mode.K

local REACH, BASE = 2.5, 4        -- metres: to touch a flag; around a base
local LIES, AGAIN = 30000, 3000   -- ms: a flag that lies somewhere goes home; whoever let it fall cannot take it at once
local HOME, LYING = 0, 9          -- what flag1 and flag2 are: at home, lying somewhere, else the number of who carries it
local FAR, LOW, HIGH = 130, 90, 180 -- metres between the bases: best, at least, at most

local place = { 0.0, -3500.0, 3500.0 }
local height = { 0.0, -500.0, 1500.0 }
local flag = mode.new{
  name = K"Capture the flag",
  about = K"Bring the other team's flag to your base",
  teams = 2,
  points = { 3, 1, 5 },
  minutes = { 10, 5, 15 },
  arms = true,
  -- New ones at the end: the number is what the games tell each other. The middle of each; the bases are on the streets around it.
  places = {
    { name = "Los Santos, Ganton", 2420, -1720, 13.4 },
    { name = "San Fierro, Doherty", -2080, 60, 35.2 },
    { name = "Las Venturas, Redsands", 1700, 1850, 10.8 },
  },
  state = {
    flag1 = { HOME, 0, 9 }, x1 = place, y1 = place, z1 = height, -- where it lies
    flag2 = { HOME, 0, 9 }, x2 = place, y2 = place, z2 = height,
    bx1 = place, by1 = place, bz1 = height,                      -- the bases
    bx2 = place, by2 = place, bz2 = height,
  },
  messages = { drop = {} },       -- to the referee: I let it fall
}
local function other(team) return 3 - team end
local function base(team) local s = mode.state return s["bx" .. team], s["by" .. team], s["bz" .. team] end
local function carries(n) -- the team whose flag player n has, or nil
  for team = 1, 2 do if mode.state["flag" .. team] == n then return team end end
end

-- ---- the referee ----
-- Two places on streets, opposite each other around the middle, level, with a way between them that is not much longer than the straight line
local function long_way(a, b) -- metres along the streets, the shorter one of both directions
  local best = 10000
  for _, way in ipairs{ map.route(a.x, a.y, a.z, b.x, b.y, b.z) or false, map.route(b.x, b.y, b.z, a.x, a.y, a.z) or false } do
    local long = way and 0
    for i = 2, way and #way or 0 do long = long + mode.flat(way[i - 1], way[i]) end
    if long and #way > 1 then best = math.min(best, long) end
  end
  return best
end
local function find_bases(x, y, z)
  local best, least
  for step = 0, 11 do
    local a = math.rad(step * 15)
    local dx, dy = math.cos(a) * FAR / 2, math.sin(a) * FAR / 2
    local ax, ay, az = map.road(x + dx, y + dy, z)
    local bx, by, bz = map.road(x - dx, y - dy, z)
    if ax and bx then
      local p, q = { x = ax, y = ay, z = az }, { x = bx, y = by, z = bz }
      local far = mode.flat(p, q)
      if far >= LOW and far <= HIGH and math.abs(az - z) < 15 and math.abs(bz - z) < 15 then
        local bad = math.abs(far - FAR) + 4 * math.abs(az - bz) + math.max(0, long_way(p, q) - 1.5 * far)
        if not best or bad < least then best, least = { p, q }, bad end
      end
    end
  end
  return best or { { x = x + 50, y = y, z = z }, { x = x - 50, y = y, z = z } } -- far from every street
end
function flag.prepare()
  local two = find_bases(mode.centre())
  for team, p in ipairs(two) do mode.set{ ["bx" .. team] = p.x, ["by" .. team] = p.y, ["bz" .. team] = p.z } end
end

local dropped, seen = {}, {} -- player -> when; player -> where they were last with a flag (draw)
local function fall(team, n) -- the flag of `team` stays where player n is now, or was when the connection ended
  local p = multiplayer.player(n) or seen[n]
  dropped[n] = game.ms()
  if not p or not p.x or (p.interior or 0) ~= 0 then return mode.set{ ["flag" .. team] = HOME } end
  local function into(v, most) return math.max(-most, math.min(most, v + 0.0)) end
  mode.set{ ["flag" .. team] = LYING, ["x" .. team] = into(p.x, 3500.0), ["y" .. team] = into(p.y, 3500.0), ["z" .. team] = math.max(-500.0, math.min(1500.0, p.z - 1.0)) }
end
function flag.heard.drop(from)
  local team = carries(from)
  if team then fall(team, from) end
end
function flag.left(n)
  local team = mode.is_referee() and carries(n)
  if team then fall(team, n) end
end

function flag.referee(now)
  local s = mode.state
  for team = 1, 2 do
    local name = "flag" .. team
    local now_at = s[name]
    if now_at == HOME or now_at == LYING then
      local x, y, z = base(team)
      if now_at == LYING then x, y, z = s["x" .. team], s["y" .. team], s["z" .. team] end
      for _, n in ipairs(mode.people()) do
        local _, _, _, in_car = mode.where(n)
        if not in_car and mode.near(n, x, y, z, REACH) then
          if mode.team(n) ~= team then
            if not carries(n) and now - (dropped[n] or -AGAIN) >= AGAIN then mode.set{ [name] = n } break end
          elseif now_at == LYING then mode.set{ [name] = HOME } break end
        end
      end
      if s[name] == LYING and mode.since(name) > LIES then mode.set{ [name] = HOME } end
    else
      local x, _, _, in_car = mode.where(now_at)
      if not x or in_car then -- down, or in a car
        fall(team, now_at)
      else
        local bx, by, bz = base(other(team))
        if s["flag" .. other(team)] == HOME and mode.near(now_at, bx, by, bz, BASE) then
          mode.set{ [name] = HOME }
          mode.add_points(other(team), 1)
        end
      end
    end
  end
end

-- ---- everybody ----
-- Where to stand: on the streets around the own base. Later it is chance which one, so that nobody waits there.
function flag.stand(team, first, number)
  local x, y, z = base(team)
  local l = mode.streets(x, y, z, 30, 4)
  if #l == 0 then return { x = x, y = y, z = z } end
  if first then return l[(number - 1) % #l + 1] end
  return l[math.random(#l)]
end

function flag.actions() if carries(mode.me()) then return { no = T"Drop the flag" } end return {} end
function flag.press(what) if what == "no" then mode.tell("drop") end end

function flag.changed(name, new, old)
  local team = math.tointeger(tonumber(name:match("^flag(%d)$")))
  if team then
    local whose = mode.team_name(team)
    if new == HOME and old == LYING then hud.toast(T("The flag of team %s is home again", whose))
    elseif new == LYING then hud.toast(T("The flag of team %s lies on the ground", whose))
    elseif new ~= HOME then
      hud.toast(new == mode.me() and T("You have the flag of team %s", whose) or T("%s has the flag of team %s", mode.name(new), whose))
      mode.sound(mode.team() ~= team)
    end
    return
  end
  local scored = math.tointeger(tonumber(name:match("^points(%d)$")))
  if scored and new > old then
    hud.big(T("A point for team %s", mode.team_name(scored)), 2500)
    mode.sound(true)
  end
end

function flag.lines()
  local l, mine, s = {}, mode.team(), mode.state
  if mine == 0 then return l end
  local own, theirs = s["flag" .. mine], s["flag" .. other(mine)]
  if theirs == mode.me() then
    l[1] = own == HOME and T"Bring the flag to your base" or T"Your own flag is away: no point before it is home"
  elseif theirs ~= HOME and theirs ~= LYING then l[1] = T("%s has their flag: help them", mode.name(theirs)) end
  if own == LYING then l[#l + 1] = T"Your flag lies on the ground: touch it"
  elseif own ~= HOME then l[#l + 1] = T("%s has your flag", mode.name(own)) end
  return l
end

function flag.draw()
  local s = mode.state
  for team = 1, 2 do
    local colour, now_at = mode.team_colour(team), s["flag" .. team]
    local x, y, z = base(team)
    mode.dot("base" .. team, x, y, z, colour, 3)
    hud.mark(x, y, z + 2, team == mode.team() and T"Your base" or T("Base of team %s", mode.team_name(team)), colour, { flag = now_at == HOME })
    local fx, fy, fz, label
    if now_at == LYING then
      fx, fy, fz = s["x" .. team], s["y" .. team], s["z" .. team] + 1.2
      label = T("%d s", math.max(0, LIES - mode.since("flag" .. team)) // 1000)
    elseif now_at ~= HOME then
      local p = multiplayer.player(now_at)
      if p and p.x then seen[now_at] = p end
      if p and p.x then fx, fy, fz, label = p.x, p.y, p.z + 1.6, "" end
    end
    mode.dot("flag" .. team, fx, fy, fz, colour, 4) -- (without a place: no dot)
    if fx and now_at ~= mode.me() then hud.mark(fx, fy, fz, label, colour, { flag = true }) end
  end
end

mode.run()

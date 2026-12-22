-- What a race writes on the screen; the boxes, buttons and keys are those of modes/lib/screen.lua. Called for every picture, so there are no game
-- commands in here, only drawing.
local track, cars, words = require("track"), require("cars"), require("words")
local T, K = words.text, words.key
local M = require("lib/screen")
local dark, wide, pills = M.dark, M.wide, M.pills
local GOLD, WHITE, GREY = 0xFFB45C, 0xF7F2EC, 0xB0A69F -- the colours of the game's own menus
local RIGHT = { align = "right", anchor = "right" }
local MIDDLE = { align = "center" }
local PLACE = { K"1st", K"2nd", K"3rd", K"4th", K"5th", K"6th", K"7th", K"8th" }

local look, finger, top, scale, touch = M.look, 0, 0, 1, false
function M.look() -- main.lua: first in every picture
  look()
  touch, top, scale, finger = M.view()
end
local function watch_key() -- what gets in and out of cars is free then
  if pad.device() == "pad" then return "[" .. pad.label("triangle") .. "]" end
  local _, key = multiplayer.getOut()
  return "[" .. (key ~= "" and key or "?") .. "]"
end

local function about(t)
  local far = track.km(t.length * t.laps)
  return t.laps > 1 and T("%s, %d laps", far, t.laps) or far
end
local function line(race, name, left) return string.format("%s  (%s)     %s", name, about(race.track), T("%d s", left // 1000)) end
local function place_of(n, all) return T("%s of %d", T(PLACE[n]), all) end

local function car_line(race) -- for a moment in gold when it has changed
  return { T("Car for everybody: %s", cars.name(race.car)), 15, race.changed and game.ms() - race.changed < 2500 and GOLD or WHITE }
end

function M.asked(race, name, left)
  M.box("asked", {
    { T("%s invites you to a race", race.name(race.owner)), 18, GOLD },
    { line(race, name, left), 14 },
    car_line(race),
  }, { { "yes", T"Join" }, { "no", T"No" } })
  if not touch then hud.map(470, 150, 160, 160, { race.track.start, table.unpack(race.track.points) }, { anchor = "right" }) end
end

function M.asking(race, name, left)
  local l = { { line(race, name, left), 16, GOLD }, car_line(race) }
  for n = 1, race.MOST do
    local p = race.people[n]
    if p and n ~= multiplayer.id() then l[#l + 1] = { p.waiting and T("%s: asked ...", race.name(n)) or T("%s: joins", race.name(n)), 14, p.waiting and GREY or WHITE } end
  end
  M.box("asking", l, { { "yes", T"Start now" }, { "no", T"Cancel" }, { "menu", T"Change the car" } })
end

function M.joined(race) M.box("waiting", { { T"You are in. The race starts soon ...", 16 }, car_line(race) }, { { "no", T"Leave" } }) end

local function racing_touch(place, rest, last_call, back)
  local y, size, h = M.line(place, rest, "racing")
  if last_call then
    local text = T("The race ends in %d s", last_call // 1000)
    local w2 = wide(text, size) + 24
    hud.rect(320 - w2 / 2, y, w2, h, dark(200), { round = h / 2 })
    hud.text(320, y + 4, text, size, GOLD, MIDDLE)
    y = y + h + 5
  end
  if back then pills("racing", y + 4, { { "back", T"Back to checkpoint" } }) end
end


-- Where you are: on the right below the money and the stars.
-- hint: whether to say how to get back to the last checkpoint
local seen, seen_at = 0, 0 -- how much of it is there, 0 to 1: it comes and goes in half a second
function M.racing(race, order, ms, last_call, hint, now)
  seen = math.max(0, math.min(1, seen + (hint and 1 or -1) * (now - seen_at) / 500))
  seen_at = now
  local t, mine = race.track, nil
  for i, e in ipairs(order) do if e.id == (multiplayer.id() or 1) then mine = { i, e.p } end end
  if not mine then return end
  local passed, l = mine[2].passed, {}
  local place = #order > 1 and place_of(mine[1], #order)
  local lap = t.laps > 1 and T("Lap %d / %d", math.min(t.laps, passed // #t.points + 1), t.laps)
  local point = T("Checkpoint %d / %d", passed % #t.points, #t.points)
  if touch then return racing_touch((place and place .. "   " or "") .. track.clock(ms), (lap and lap .. "   " or "") .. point, last_call, hint and ms > 5000) end
  if place then l[1] = { place, 24, GOLD } end
  l[#l + 1] = { track.clock(ms), 19 }
  if lap then l[#l + 1] = { lap, 14 } end
  l[#l + 1] = { point, 14 }
  if #order > 1 then
    for i, e in ipairs(order) do
      l[#l + 1] = { string.format("%d  %s", i, race.name(e.id)) .. (e.p.out and " " .. T"(out)" or ""), 14, e.p == mine[2] and GOLD or WHITE }
    end
  end
  l[#l + 1] = { M.key("menu") .. " " .. T"Leave or end the race", 11, GREY }
  local w, h = 130, 10
  for _, e in ipairs(l) do e[2] = e[2] * scale; w = math.max(w, wide(e[1], e[2]) + 20); h = h + e[2] + 3 end
  local y = 122
  hud.rect(628 - w, y, w, h, dark(150), { round = 6, anchor = "right" })
  y = y + 5
  for _, e in ipairs(l) do hud.text(618, y, e[1], e[2], e[3] or WHITE, RIGHT) y = y + e[2] + 3 end

  if last_call then M.box("last call", { { T("The race ends in %d s", last_call // 1000), 16, GOLD } }) end
  if seen > 0 then -- small, at the bottom edge, between the radar and the names of places
    local text, size = T("Hold %s: back to the last checkpoint", M.key("yes")), 12 * scale
    size = size * math.min(1, 330 / wide(text, size))
    local long = wide(text, size) + 16
    hud.rect(320 - long / 2, 444 - size, long, size + 4, dark(130 * seen), { round = 4 })
    hud.text(320, 445 - size, text, size, { 255, 255, 255, 255 * seen }, MIDDLE)
  end
end

-- Who is done while the others race: the order on the side, the one who is watched in gold; below, what this player is now, and the buttons.
function M.after(race, order, who, place, more)
  local l, w, h, size = {}, 130, 10, (touch and 12 or 14) * scale
  for i, e in ipairs(order) do if not touch or i <= 3 or e.id == (who or multiplayer.id() or 1) then -- a phone: the first three and the one who matters
    local p = e.p
    local text = string.format("%d  %s  %s", i, race.name(e.id), p.time and track.clock(p.time) or p.out and T"(out)" or string.format("%d / %d", p.passed, track.total(race.track)))
    l[#l + 1] = { text, e.id == who and GOLD or (p.time or p.out) and GREY or WHITE }
    w, h = math.max(w, wide(text, size) + 24), h + size + 3
  end end
  local x, y, at, o = 628 - w, 122, 618, RIGHT
  if touch then x, y, at, o = 320 - w / 2, top + 4, 320, MIDDLE end
  hud.rect(x, y, w, h, dark(170), { round = 6, anchor = o.anchor })
  y = y + 5
  for _, e in ipairs(l) do hud.text(at, y, e[1], size, e[2], o) y = y + size + 3 end

  local out = race.people[multiplayer.id() or 1].out
  local state = who and T("Watching %s", race.name(who)) .. (place and "   " .. place_of(place, #order) or "")
    or out and T"You are out: ghost until the race is over" or T"You have finished: ghost until the race is over"
  local keys_ = {}
  if touch then
    if who and more then
      hud.tapAnywhere(M.tap.next_one, "next") -- under the others
      state = state .. "     " .. T"Tap: next"
    end
    local can = { { "watch", who and T"Drive as spectator" or T"Watch the others" } }
    if out then can[2] = { "no", T"Leave" } end
    pills("after", top + 4 + h + 10, can)
  else
    if who and more then keys_[1] = (pad.device() == "pad" and "[" .. pad.label("cross") .. "]" or T"[Click]") .. " " .. T"Next" end
    keys_[#keys_ + 1] = watch_key() .. " " .. (who and T"Drive as spectator" or T"Watch the others")
    if out then keys_[#keys_ + 1] = M.key("no") .. " " .. T"Leave" end
  end
  local big, small, keys_text = (touch and 13 or 16) * scale, 14 * scale, table.concat(keys_, "     ")
  big = math.min(big, big * 590 / (wide(state, big) * 1.1))
  small = math.min(small, small * 590 / (wide(keys_text, small) * 1.1 + 1))
  local long = math.max(wide(state, big), wide(keys_text, small)) * 1.1 + 30
  local high = big + 10 + (touch and 0 or small + 5)
  local from = (touch and 444 or 432) - high
  hud.rect(320 - long / 2, from, long, high, dark(170), { round = 6 })
  hud.text(320, from + 4, state, big, who and GOLD or WHITE, MIDDLE)
  if not touch then hud.text(320, from + big + 8, keys_text, small, WHITE, MIDDLE) end
end

function M.results(race, name, order, best, over, bound)
  local l = { { name, 16, GOLD } }
  for i, e in ipairs(order) do
    local what = e.p.time and track.clock(e.p.time) or e.p.out and T(race.OUT[e.p.out]) or T"still driving"
    l[#l + 1] = { string.format("%s   %s   %s", e.p.time and T(PLACE[i]) or "-", race.name(e.id), what), 16, e.id == (multiplayer.id() or 1) and WHITE or GREY }
  end
  if best then l[#l + 1] = { best, 14, GOLD } end
  if not over then l[#l + 1] = { T"The others still drive", 13, GREY } end
  M.box("results", l, { { "no", bound and T"Watch the others" or T"Close" } })
end

function M.editing(points)
  local can = points < 0 and { { "yes", T"Start line here" } } or { { "yes", T"Checkpoint here" }, { "no", T"Take back" } }
  can[#can + 1] = { "menu", T"Save" }
  local title = { points < 0 and T"Drive to the start of your track" or points == 1 and T"Your track: 1 checkpoint" or T("Your track: %d checkpoints", points), 18, GOLD }
  if not touch then return M.box("editing", { title }, can) end
  local size = 13 * scale
  local w, h = wide(title[1], size) + 24, size + 8
  hud.rect(320 - w / 2, top + 4, w, h, dark(200), { round = h / 2 })
  hud.text(320, top + 8, title[1], size, GOLD, MIDDLE)
  pills("editing", top + 4 + h + 9, can)
end

-- The way into the menu for a finger in a game without others. With them it is on the Multiplayer page (the two people at the top), and the screen stays free.
function M.free() if touch and not multiplayer.active() then pills("free", top + 5, { { "menu", T"Race" } }) end end

return M

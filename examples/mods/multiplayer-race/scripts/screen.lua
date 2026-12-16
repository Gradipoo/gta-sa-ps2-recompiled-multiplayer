-- What a race writes on the screen. Called for every picture, so there are no game commands in here, only drawing.
local track, words = require("track"), require("words")
local T, K = words.text, words.key
local M = {}
local GOLD, WHITE, GREY = 0xFFB45C, 0xF7F2EC, 0xB0A69F -- the colours of the game's own menus
local function dark(a) return { 18, 14, 22, a } end
local RIGHT = { align = "right", anchor = "right" }
local MIDDLE = { align = "center" }
local PLACE = { K"1st", K"2nd", K"3rd", K"4th", K"5th", K"6th", K"7th", K"8th" }
local NAMES = { K"Up", K"Right", K"Left", K"D-pad up", K"D-pad right", K"D-pad left" } -- what pad.label answers for the three below

-- The words follow what the player uses: the key they chose, the buttons of the controller, or nothing: a finger gets real buttons.
local PAD = { menu = "up", yes = "right", no = "left" }
function M.key(what)
  if pad.device() == "pad" then return "[" .. pad.label("chord") .. " + " .. T(pad.label(PAD[what])) .. "]" end
  local k = settings.get(what)
  return "[" .. (k ~= "" and k or "?") .. "]"
end
function M.how(what, by_key, by_finger, button) -- by_key: "press %s ..." gets the key's name; by_finger: "tap %s ..." the button's word
  if pad.device() == "touch" then return T(by_finger, T(button)) end
  return T(by_key, M.key(what))
end
M.tap = {} -- main.lua: yes(), no(), menu(): what a button does

-- On a phone everything is larger: its whole picture is as high as three or four fingers are long.
local finger, top, scale, touch = 0, 0, 1, false
local function look()
  finger, top = hud.finger()
  touch = finger > 0 and pad.device() == "touch"
  scale = math.max(1, finger * 0.018)
end
local function watch_key() -- what gets in and out of cars is free then
  if pad.device() == "pad" then return "[" .. pad.label("triangle") .. "]" end
  local _, key = multiplayer.getOut()
  return "[" .. (key ~= "" and key or "?") .. "]"
end
local function wide(text, size) return (utf8.len(text) or #text) * size * 0.5 end -- letters, not bytes

-- a row of buttons in the middle: { what (see M.tap), word }
local function buttons(where, y, l)
  local size, gap, all = 15 * scale, 10, -10
  for _, b in ipairs(l) do b.w = math.max(finger * 1.4, wide(b[2], size) + 24); all = all + b.w + gap end
  local x = 320 - all / 2
  for _, b in ipairs(l) do
    hud.button(x, y, b.w, finger, b[2], M.tap[b[1]], { id = where .. " " .. b[1], size = size, fill = b.fill })
    x = x + b.w + gap
  end
end
-- The same for what is there while somebody drives: small and at the top, so that the street stays free. What can be touched is larger than what
-- is seen.
local function pills(where, y, l)
  if ui.isOpen() then return end
  local size, h, gap, all = 12 * scale, finger * 0.55, 8, -8
  for _, b in ipairs(l) do b.w = math.max(finger * 1.2, wide(b[2], size) + 20); all = all + b.w + gap end
  local x = 320 - all / 2
  for _, b in ipairs(l) do
    hud.rect(x, y, b.w, h, dark(190), { round = h / 2 })
    hud.rect(x, y, b.w, h, { 255, 138, 42, 190 }, { round = h / 2, outline = 1.2 })
    hud.text(x + b.w / 2, y + (h - size) / 2, b[2], size, WHITE, MIDDLE)
    hud.button(x - gap / 2, y - 4, b.w + gap, finger * 0.85, "", M.tap[b[1]], { id = where .. " " .. b[1], unseen = true })
    x = x + b.w + gap
  end
end

-- lines: { text, size, colour }, in a dark box in the middle; below them what can be done: { what, word }
function M.box(where, lines, can)
  local y = math.max(60, top + 6)
  if touch then y = top + 6 end
  if can and not touch then
    local l = {}
    for i, c in ipairs(can) do l[i] = M.key(c[1]) .. " " .. c[2] end
    lines[#lines + 1] = { table.concat(l, "     "), 14 }
  end
  local h, w, text = 14, 200, 0
  if can and touch then h = h + finger + 6; w = #can * (finger * 1.4 + 60) end
  for _, l in ipairs(lines) do l[2] = l[2] * scale; text = text + l[2]; h = h + 6 end
  local fit = math.min(1, (440 - y - h) / text) -- the times of eight on a small phone: smaller letters, so that the button stays on the screen
  for _, l in ipairs(lines) do
    l[2] = l[2] * math.min(fit, 590 / (wide(l[1], l[2]) * 1.12)) -- a long line in smaller letters too
    h = h + l[2]
    w = math.max(w, wide(l[1], l[2]) * 1.12 + 30)
  end
  w = math.min(w, 620)
  hud.rect(320 - w / 2, y, w, h, dark(215), { round = 6 })
  y = y + 8
  for _, l in ipairs(lines) do
    hud.text(320, y, l[1], l[2], l[3] or WHITE, MIDDLE)
    y = y + l[2] + 6
  end
  if can and touch then buttons(where, y, can) end
end

local function about(t)
  local far = track.km(t.length * t.laps)
  return t.laps > 1 and T("%s, %d laps", far, t.laps) or far
end
local function line(race, name, left) return string.format("%s  (%s)     %s", name, about(race.track), T("%d s", left // 1000)) end
local function place_of(n, all) return T("%s of %d", T(PLACE[n]), all) end

function M.asked(race, name, left)
  M.box("asked", {
    { T("%s invites you to a race", race.name(race.owner)), 18, GOLD },
    { line(race, name, left), 14 },
  }, { { "yes", T"Join" }, { "no", T"No" } })
  if not touch then hud.map(470, 150, 160, 160, { race.track.start, table.unpack(race.track.points) }, { anchor = "right" }) end
end

function M.asking(race, name, left)
  local l = { { line(race, name, left), 16, GOLD } }
  for n = 1, race.MOST do
    local p = race.people[n]
    if p and n ~= multiplayer.id() then l[#l + 1] = { p.waiting and T("%s: asked ...", race.name(n)) or T("%s: joins", race.name(n)), 14, p.waiting and GREY or WHITE } end
  end
  M.box("asking", l, { { "yes", T"Start now" }, { "no", T"Cancel" } })
end

function M.waiting(text, can) M.box("waiting", { { text, 16 } }, can) end

function M.count(left) -- ms to the start; below zero for a second: GO
  local n = math.ceil(left / 1000)
  hud.text(320, 150, n > 0 and tostring(n) or T"GO!", 70, GOLD, MIDDLE)
end

-- With touch controls: one thin line right below the small buttons at the top. A tap on it opens the menu.
local function racing_touch(place, rest, last_call, back)
  local size = 13 * scale
  local long = wide(place, size) + wide(rest, size) + 46
  if long > 300 then size = size * 300 / long end -- a small phone, a language with long words
  local a, b, h = wide(place, size), wide(rest, size), size + 8
  local w = a + b + 46
  local x, y = 320 - w / 2, top + 4
  hud.rect(x, y, w, h, dark(200), { round = h / 2 })
  hud.text(x + 10 + a, y + 4, place, size, GOLD, { align = "right" })
  hud.text(x + 18 + a, y + 4, rest, size, WHITE)
  for i = 0, 2 do hud.rect(x + w - 20, y + h / 2 - 4.5 + i * 3.5, 10, 1.6, 0xFF8A2A) end -- the mark of a menu
  if not ui.isOpen() then hud.button(x, y - 2, w, finger * 0.8, "", M.tap.menu, { id = "racing menu", unseen = true }) end
  y = y + h + 5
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
      hud.button(-400, 0, 1440, 448, "", M.tap.next_one, { id = "next", unseen = true }) -- under the others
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

function M.free() if touch then pills("free", top + 5, { { "menu", T"Race" } }) end end -- the way into the menu for a finger

M.look = look -- main.lua: first in every picture
return M

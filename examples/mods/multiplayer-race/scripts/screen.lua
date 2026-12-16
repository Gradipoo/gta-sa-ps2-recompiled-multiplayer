-- What a race writes on the screen. Called for every picture, so there are no game commands in here, only drawing.
local track = require("track")
local M = {}
local GOLD, WHITE, GREY = 0xFFC040, 0xFFFFFF, 0xC0C0C0
local RIGHT = { align = "right", anchor = "right" }
local MIDDLE = { align = "center" }
local PLACE = { "1st", "2nd", "3rd", "4th" }

-- The words follow what the player uses: the key they chose, the buttons of the controller, or nothing: a finger gets real buttons.
local PAD = { menu = "up", yes = "right", no = "left" }
function M.key(what)
  if pad.device() == "pad" then return "[" .. pad.label("chord") .. " + " .. pad.label(PAD[what]) .. "]" end
  local k = settings.get(what)
  return "[" .. (k ~= "" and k or "?") .. "]"
end
function M.press(what, word) -- "press [R]", or "tap Race"
  return pad.device() == "touch" and "tap " .. word or "press " .. M.key(what)
end
M.tap = {} -- main.lua: yes(), no(), menu(): what a button does

-- On a phone everything is larger: its whole picture is as high as three or four fingers are long.
local finger, top, scale, touch = 0, 0, 1, false
local function look()
  finger, top = hud.finger()
  touch = finger > 0 and pad.device() == "touch"
  scale = math.max(1, finger * 0.018)
end
local function wide(text, size) return #text * size * 0.5 end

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
-- the row above the bottom edge, or below the small buttons at the top when the player has put a control there
local function low(where, l)
  if ui.isOpen() then return end
  local y = 448 - finger - 8
  if hud.covered(230, y, 180, finger) then y = top + 6 end
  for _, b in ipairs(l) do b.fill = { 10, 10, 14, 130 } end
  buttons(where, y, l)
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
  local h, w = 14, 200
  for _, l in ipairs(lines) do l[2] = l[2] * scale; h = h + l[2] + 6; w = math.max(w, wide(l[1], l[2]) * 1.12 + 30) end
  if can and touch then h = h + finger + 6; w = math.max(w, #can * (finger * 1.4 + 60)) end
  w = math.min(w, 620)
  hud.rect(320 - w / 2, y, w, h, { 10, 10, 14, 200 }, { round = 6 })
  y = y + 8
  for _, l in ipairs(lines) do
    hud.text(320, y, l[1], l[2], l[3] or WHITE, MIDDLE)
    y = y + l[2] + 6
  end
  if can and touch then buttons(where, y, can) end
end

local function about(t) return track.km(t.length * t.laps) .. (t.laps > 1 and ", " .. t.laps .. " laps" or "") end

function M.asked(race, name, left)
  M.box("asked", {
    { race.name(race.owner) .. " invites you to a race", 18, GOLD },
    { string.format("%s  (%s)     %d s", name, about(race.track), left // 1000), 14 },
  }, { { "yes", "Join" }, { "no", "No" } })
end

function M.asking(race, name, left)
  local l = { { string.format("%s  (%s)     %d s", name, about(race.track), left // 1000), 16, GOLD } }
  for n = 1, 4 do
    local p = race.people[n]
    if p and n ~= multiplayer.id() then l[#l + 1] = { race.name(n) .. (p.waiting and ": asked ..." or ": joins"), 14, p.waiting and GREY or WHITE } end
  end
  M.box("asking", l, { { "yes", "Start now" }, { "no", "Cancel" } })
end

function M.waiting(text, can) M.box("waiting", { { text, 16 } }, can) end

function M.count(left) -- ms to the start; below zero for a second: GO
  local n = math.ceil(left / 1000)
  hud.text(320, 150, n > 0 and tostring(n) or "GO!", 70, GOLD, MIDDLE)
end

-- Where you are: on the right below the money and the stars; with touch controls, which have buttons there, at the top in the middle.
function M.racing(race, order, ms, last_call, stuck)
  local t, mine = race.track, nil
  for i, e in ipairs(order) do if e.id == (multiplayer.id() or 1) then mine = { i, e.p } end end
  if not mine then return end
  local passed, l = mine[2].passed, {}
  local place = #order > 1 and PLACE[mine[1]] .. " of " .. #order
  local lap = t.laps > 1 and string.format("Lap %d / %d", math.min(t.laps, passed // #t.points + 1), t.laps)
  local point = string.format("Checkpoint %d / %d", passed % #t.points, #t.points)
  if touch then -- two lines, so that the street stays free
    l = { { (place and place .. "    " or "") .. track.clock(ms), 20, GOLD }, { (lap and lap .. "    " or "") .. point, 14 } }
  else
    if place then l[1] = { place, 26, GOLD } end
    l[#l + 1] = { track.clock(ms), 20 }
    if lap then l[#l + 1] = { lap, 15 } end
    l[#l + 1] = { point, 15 }
  end
  if #order > 1 and not touch then
    for i, e in ipairs(order) do
      l[#l + 1] = { string.format("%d  %s", i, race.name(e.id)) .. (e.p.out and " (out)" or ""), 15, e.p == mine[2] and GOLD or WHITE }
    end
  end
  local w, h = 130, 10
  for _, e in ipairs(l) do e[2] = e[2] * scale; w = math.max(w, wide(e[1], e[2]) + 20); h = h + e[2] + 3 end
  local x, y, at, o = 628 - w, 122, 618, RIGHT
  if touch then x, y, at, o = 320 - w / 2, top + 6, 320, MIDDLE end
  hud.rect(x, y, w, h, { 10, 10, 14, 170 }, { round = 6, anchor = o.anchor })
  y = y + 5
  for _, e in ipairs(l) do hud.text(at, y, e[1], e[2], e[3] or WHITE, o) y = y + e[2] + 3 end

  if last_call then
    local text = string.format("The race ends in %d s", last_call // 1000)
    if touch then hud.text(320, y + 8, text, 16 * scale, GOLD, MIDDLE) else M.box("last call", { { text, 16, GOLD } }) end
  end
  if touch then low("racing", stuck and { { "menu", "Race" }, { "back", "Back to checkpoint" } } or { { "menu", "Race" } })
  elseif stuck then
    local text, size = "Hold " .. M.key("yes") .. ": back to the last checkpoint", 15 * scale
    local long = wide(text, size) + 30
    hud.rect(320 - long / 2, 396, long, size + 10, { 10, 10, 14, 170 }, { round = 6 })
    hud.text(320, 400, text, size, WHITE, MIDDLE)
  end
end

function M.results(race, name, order, best, over)
  local l = { { name, 16, GOLD } }
  for i, e in ipairs(order) do
    local what = e.p.time and track.clock(e.p.time) or e.p.out and race.OUT[e.p.out] or "still driving"
    l[#l + 1] = { string.format("%s   %s   %s", e.p.time and PLACE[i] or "-", race.name(e.id), what), 16, e.id == (multiplayer.id() or 1) and WHITE or GREY }
  end
  if best then l[#l + 1] = { best, 14, GOLD } end
  if not over then l[#l + 1] = { "The others still drive", 13, GREY } end
  M.box("results", l, { { "no", "Close" } })
end

function M.editing(points)
  local can = points < 0 and { { "yes", "Start line here" } } or { { "yes", "Checkpoint here" }, { "no", "Take back" } }
  can[#can + 1] = { "menu", "Save" }
  local title = { points < 0 and "Drive to the start of your track" or string.format("Your track: %d checkpoint%s", points, points == 1 and "" or "s"), 18, GOLD }
  if not touch then return M.box("editing", { title }, can) end
  M.box("editing", { title })
  low("editing", can)
end

function M.free() if touch then low("free", { { "menu", "Race" } }) end end -- the way into the menu for a finger

M.look = look -- main.lua: first in every picture
return M

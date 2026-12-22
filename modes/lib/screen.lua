-- What a game writes on the screen: boxes, buttons, the line at the top of a phone. Called for every picture, so there are no game commands in here.
local words = require("lib/words")
local T, K = words.text, words.key
local M = {}
local GOLD, WHITE, GREY = 0xFFB45C, 0xF7F2EC, 0xB0A69F -- the colours of the game's own menus
local function dark(a) return { 18, 14, 22, a } end
local RIGHT = { align = "right", anchor = "right" }
local MIDDLE = { align = "center" }
local NAMES = { K"Up", K"Right", K"Left", K"D-pad up", K"D-pad right", K"D-pad left" } -- what pad.label answers for the three below

-- The words follow what the player uses: the key they chose, the buttons of the controller, or nothing: a finger gets real buttons.
local PAD = { menu = "up", yes = "right", no = "left" }
function M.key(what)
  if pad.device() == "pad" then return "[" .. pad.label("chord") .. " + " .. T(pad.label(PAD[what])) .. "]" end
  local k = settings.get(what) or multiplayer.key(what) -- (a mode has the keys of the races)
  return "[" .. (k ~= "" and k or "?") .. "]"
end
function M.how(what, by_key, by_finger, button) -- by_key: "press %s ..." gets the key's name; by_finger: "tap %s ..." the button's word
  if pad.device() == "touch" then return T(by_finger, T(button)) end
  return T(by_key, M.key(what))
end
M.tap = {} -- yes(), no(), menu(): what a button does (mode.lua, main.lua of the races)

-- On a phone everything is larger: its whole picture is as high as three or four fingers are long.
local finger, top, scale, touch = 0, 0, 1, false
local function look()
  finger, top = hud.finger()
  touch = finger > 0 and pad.device() == "touch"
  scale = math.max(1, finger * 0.018)
end
function M.view() return touch, top, scale, finger end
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
    for i, c in ipairs(can) do
      l[#l + 1] = M.key(c[1]) .. " " .. c[2]
      if i == #can or #l == 2 and pad.device() == "pad" then lines[#lines + 1], l = { table.concat(l, "     "), 14 }, {} end -- (a controller's are long)
    end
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

function M.waiting(text, can) M.box("waiting", { { text, 16 } }, can) end

function M.count(left) -- ms to the start; below zero for a second: GO
  local n = math.ceil(left / 1000)
  hud.text(320, 150, n > 0 and tostring(n) or T"GO!", 70, GOLD, MIDDLE)
end

-- With touch controls: one thin line right below the small buttons at the top. A tap on it opens the menu.
function M.line(place, rest, id)
  local size = 13 * scale
  local leave = T"Leave" -- what the tap leads to: the menu with it
  local long = wide(place, size) + wide(rest, size) + wide(leave, size) + 44
  if long > 300 then size = size * 300 / long end -- a small phone, a language with long words
  local a, b, h = wide(place, size), wide(rest, size), size + 8
  local c = wide(leave, size)
  local w = a + b + c + 44
  local x, y = 320 - w / 2, top + 4
  hud.rect(x, y, w, h, dark(200), { round = h / 2 })
  hud.text(x + 10 + a, y + 4, place, size, GOLD, { align = "right" })
  hud.text(x + 18 + a, y + 4, rest, size, WHITE)
  hud.rect(x + w - c - 18, y, c + 18, h, { 255, 138, 42, 60 }, { round = h / 2 })
  hud.text(x + w - c / 2 - 9, y + 4, leave, size, 0xFF8A2A, MIDDLE)
  if not ui.isOpen() then hud.button(x, y - 2, w, finger * 0.8, "", M.tap.menu, { id = id .. " menu", unseen = true }) end
  return y + h + 5, size, h -- what may stand below it
end

-- A list on the right below the money. rows: { name, value, the colour of its square or nil, the colour of its text }
local RIGHT = { align = "right", anchor = "right" }
function M.list(title, rows, hint)
  local size, small, w = 14 * scale, 11 * scale, 150
  w = math.max(w, wide(title, 17 * scale) + 20, wide(hint, small) + 20)
  for _, r in ipairs(rows) do w = math.max(w, wide(r[1], size) + wide(r[2], size) + 48) end
  local y, h = 122, 10 + 21 * scale + #rows * (size + 4) + small + 3
  hud.rect(628 - w, y, w, h, dark(150), { round = 6, anchor = "right" })
  y = y + 5
  hud.text(618, y, title, 17 * scale, GOLD, RIGHT)
  y = y + 21 * scale
  for _, r in ipairs(rows) do
    if r[3] then hud.rect(636 - w, y + size * 0.25, size * 0.55, size * 0.55, r[3], { round = 2, anchor = "right" }) end
    hud.text(636 - w + size * 0.55 + 7, y, r[1], size, r[4] or WHITE, { anchor = "right" })
    hud.text(618, y, r[2], size, r[4] or WHITE, RIGHT)
    y = y + size + 4
  end
  hud.text(618, y, hint, small, GREY, RIGHT)
end

function M.protected(left) -- 1 to 0: nobody can hurt this player yet; top centre, below the line of the touch controls
  local touch, top, scale = M.view()
  local text, size = T"Protected", 14 * scale
  local w, y = math.max(90, wide(text, size) + 24), touch and top + 34 * scale or 64
  hud.rect(320 - w / 2, y, w, size + 13, dark(170), { round = 6 })
  hud.text(320, y + 3, text, size, WHITE, { align = "centre" })
  hud.rect(320 - w / 2 + 8, y + size + 7, (w - 16) * math.min(1, left), 2.5, GOLD)
end

M.buttons, M.pills, M.dark, M.wide, M.look = buttons, pills, dark, wide, look -- M.look first in every picture
return M

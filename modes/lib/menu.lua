-- The menus of a game. ui.menu gives the player back the control when it closes, so what a row does runs a moment later.
local T = require("lib/words").text
local M = {}
local open

-- rows: { text, function, way, value }; way: a function that gives the points of a track, for the small map beside the menu. A finger's tap
-- shows that map; the button below it starts. value: on the right
function M.show(title, rows, back, at) -- at: the row to begin with
  local items = {}
  for i, r in ipairs(rows) do items[i] = { text = r[1], value = r[4], look = r[3] ~= nil } end
  local function draw(i, x, y, w, h)
    local way = rows[i] and rows[i][3] and rows[i][3]()
    if not way then return end
    if pad.device() == "touch" then return hud.map(x, y, w, h, way) end
    local side = math.min(w, h, 230)
    if side >= 90 then hud.map(x, y, side, side, way, { anchor = "left" }) end
  end
  open = ui.menu(title, items, function(i) timer.after(60, rows[i][2]) end, { on_cancel = back and function() timer.after(60, back) end, parent = back ~= nil, go = T"Start", size = 17, on_draw = draw })
  if at then open.index = at end
end
local function pair(text) -- "Laps: 3" as a word and its value, in every language
  local word, value = text:match("^(.-)[%s\u{A0}]*:%s*(.+)$")
  return word or text, value
end
function M.option(text, what) local word, value = pair(text) return { word, what, nil, value } end
function M.close() if open and ui.isOpen() then open.close() end open = nil end

return M

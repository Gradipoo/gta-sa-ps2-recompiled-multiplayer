-- The menus. ui.menu gives the player back the control when it closes, so what a row does runs a moment later.
local ready, store, editor, race, stage = require("tracks"), require("store"), require("editor"), require("race"), require("stage")
local track, T = require("track"), require("words").text
local M = {}
local open

-- rows: { text, function, way, value }; way: a function that gives the points of a track, for the small map beside the menu. A finger's tap
-- shows that map; the button below it starts. value: on the right
local function show(title, rows, back)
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
end
local function pair(text) -- "Laps: 3" as a word and its value, in every language
  local word, value = text:match("^(.-)[%s\u{A0}]*:%s*(.+)$")
  return word or text, value
end
local function option(text, what) local word, value = pair(text) return { word, what, nil, value } end
function M.close() if open and ui.isOpen() then open.close() end open = nil end

-- go: what main.lua does with a choice: marker(), ready(n), own(track); road(n): the way of a ready-made track
function M.main(go)
  if ui.isOpen() then return end
  local main = function() M.main(go) end

  if editor.on then
    local rows = { { T"Go on", function() end } }
    if editor.can_go_round() then rows[#rows + 1] = { T"Save: it goes round, in laps", function() editor.save(true) end } end
    if editor.can_save() then rows[#rows + 1] = { T"Save: from the start to the last checkpoint", function() editor.save(false) end } end
    rows[#rows + 1] = { T"Throw it away", editor.close }
    return show(T"Make a track", rows)
  end

  if race.phase ~= "free" and race.phase ~= "finished" then
    local rows = { { T"Go on", function() end } }
    if race.phase == "racing" then rows[#rows + 1] = { T"Back to the last checkpoint", go.back } end
    rows[#rows + 1] = { T"Leave the race", function() race.give_up() end }
    if race.owner == (multiplayer.id() or 1) and multiplayer.active() then rows[#rows + 1] = { T"Stop the race for everybody", race.cancel } end
    return show(T"Race", rows)
  end

  local function clear()
    local rows = {}
    for _, t in ipairs(store.all()) do
      rows[#rows + 1] = { store.title(t), function() store.clear(t.number) hud.toast(T("%s is deleted", store.title(t))) end }
    end
    show(T"Delete which track?", rows, main)
  end
  local tracks, tracks_in
  function tracks_in(place)
    local rows = {}
    for n, t in ipairs(ready) do
      if t.place == place then
        rows[#rows + 1] = { T(t.name), function() go.ready(n) end, function() return (go.road(n)) end, t.closed and T("%s a lap", t.long) or t.long }
      end
    end
    show(T(place), rows, tracks)
  end
  function tracks()
    local rows = {}
    for i, place in ipairs(ready.places) do rows[i] = { T(place), function() tracks_in(place) end } end
    show(T"Ready-made tracks", rows, main)
  end
  local options
  local function choose_car()
    local rows = {}
    for i, name in ipairs(stage.CARS) do rows[i] = { name, function() settings.set("car", name) options() end } end
    show(T"Who has no car gets", rows, options)
  end
  function options()
    show(T"Options", {
      option(T("Laps: %d", settings.get("laps")), function() settings.set("laps", settings.get("laps") % 9 + 1) options() end),
      option(T("Who has no car gets: %s", settings.get("car")), choose_car),
      { T"Back", main },
    }, main)
  end
  local own
  function own()
    local rows = {}
    for _, t in ipairs(store.all()) do
      local way = { t.start, table.unpack(t.points) }
      rows[#rows + 1] = { store.title(t), function() go.own(t) end, function() return way end, t.closed and T("%s a lap", track.km(t.length)) or track.km(t.length) }
    end
    if #rows == 0 then return hud.toast(T("No tracks yet: choose %s", T"Make a track")) end
    rows[#rows + 1] = { T"Delete a track ...", clear }
    show(T"My tracks", rows, main)
  end
  show(T"Race", {
    { T"Race to my map marker", go.marker },
    { T"Ready-made tracks", tracks },
    { T"My tracks", own },
    { T"Make a track", function() editor.begin() end },
    { T"Options", options },
  })
end

return M

-- The menus. ui.menu gives the player back the control when it closes, so what a row does runs a moment later.
local ready, store, editor, race, stage = require("tracks"), require("store"), require("editor"), require("race"), require("stage")
local M = {}
local open

local function show(title, rows, back) -- rows: { text, function }
  local items = {}
  for i, r in ipairs(rows) do items[i] = r[1] end
  open = ui.menu(title, items, function(i) timer.after(60, rows[i][2]) end, { on_cancel = back and function() timer.after(60, back) end, size = 17 })
end
function M.close() if open and ui.isOpen() then open.close() end open = nil end

-- go: what main.lua does with a choice: marker(), ready(n), own(track)
function M.main(go)
  if ui.isOpen() then return end
  local main = function() M.main(go) end

  if editor.on then
    local rows = { { "Go on", function() end } }
    if editor.can_go_round() then rows[#rows + 1] = { "Save: it goes round, in laps", function() editor.save(true) end } end
    if editor.can_save() then rows[#rows + 1] = { "Save: from the start to the last checkpoint", function() editor.save(false) end } end
    rows[#rows + 1] = { "Throw it away", editor.close }
    return show("Make a track", rows)
  end

  if race.phase ~= "free" and race.phase ~= "finished" then
    local rows = { { "Go on", function() end } }
    if race.phase == "racing" then rows[#rows + 1] = { "Back to the last checkpoint", go.back } end
    rows[#rows + 1] = { "Leave the race", function() race.give_up() end }
    if race.owner == (multiplayer.id() or 1) and multiplayer.active() then rows[#rows + 1] = { "Stop the race for everybody", race.cancel } end
    return show("Race", rows)
  end

  local function clear()
    local rows = {}
    for _, t in ipairs(store.all()) do
      rows[#rows + 1] = { t.name, function() store.clear(t.number) hud.toast(t.name .. " is deleted") end }
    end
    show("Delete which track?", rows, main)
  end
  local tracks
  local function tracks_in(place)
    local rows = {}
    for n, t in ipairs(ready) do
      if t.place == place then rows[#rows + 1] = { t.name .. "  (" .. t.long .. ")", function() go.ready(n) end } end
    end
    show(place, rows, tracks)
  end
  function tracks()
    local rows = {}
    for i, place in ipairs(ready.places) do rows[i] = { place, function() tracks_in(place) end } end
    show("Ready-made tracks", rows, main)
  end
  local options
  local function choose_car()
    local rows = {}
    for i, name in ipairs(stage.CARS) do rows[i] = { name, function() settings.set("car", name) options() end } end
    show("Who has no car gets", rows, options)
  end
  function options()
    show("Options", {
      { "Laps: " .. settings.get("laps"), function() settings.set("laps", settings.get("laps") % 9 + 1) options() end },
      { "Who has no car gets: " .. settings.get("car"), choose_car },
      { "Back", main },
    }, main)
  end
  local function own()
    local rows = {}
    for _, t in ipairs(store.all()) do
      rows[#rows + 1] = { string.format("%s  (%.1f km%s)", t.name, t.length / 1000, t.closed and " a lap" or ""), function() go.own(t) end }
    end
    if #rows == 0 then return hud.toast("No tracks yet: choose Make a track") end
    rows[#rows + 1] = { "Delete a track ...", clear }
    show("My tracks", rows, main)
  end
  show("Race", {
    { "Race to my map marker", go.marker },
    { "Ready-made tracks", tracks },
    { "My tracks", own },
    { "Make a track", function() editor.begin() end },
    { "Options", options },
  })
end

return M

-- The menus of the races (how a menu is shown: modes/lib/menu.lua).
local ready, store, editor, race, cars = require("tracks"), require("store"), require("editor"), require("race"), require("cars")
local track, T = require("track"), require("words").text
local M = require("lib/menu")
local show, option = M.show, M.option

-- The car for everybody: first the kinds, then their cars. now: the name of the one it is; choose(name, model)
function M.cars(now, choose, back)
  local function kinds()
    local rows = {}
    for i, kind in ipairs(cars.KINDS) do
      local list, here = {}, nil
      for k, car in ipairs(kind) do
        list[k] = { car[1], function() choose(car[1], car[2]) end, nil, car[1] == now and "*" or nil }
        if car[1] == now then here = now end
      end
      rows[i] = { T(kind.name), function() show(T(kind.name), list, kinds) end, nil, here }
    end
    show(T"The car for everybody", rows, back)
  end
  kinds()
end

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
  local function choose_car() M.cars(settings.get("car"), function(name) settings.set("car", name) options() end, options) end
  function options()
    show(T"Options", {
      option(T("Laps: %d", settings.get("laps")), function() settings.set("laps", settings.get("laps") % 9 + 1) options() end),
      option(T("Car for everybody: %s", settings.get("car")), choose_car),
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
    { T"Fight each other", go.fight, nil, ">" },
  })
end
return M

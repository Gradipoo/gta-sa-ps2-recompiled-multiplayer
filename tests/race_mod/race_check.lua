-- The mod examples/mods/multiplayer-race in made-up games (tools/race_mod_check.py). Every game has its own Lua globals with the real
-- prelude of the API; below that, a small world: a person, cars, checkpoints, a clock of 30 pictures a second, a line to the others.
local failed = 0
local function check(ok, what)
  print((ok and "ok   " or "FAIL ") .. what)
  if not ok then failed = failed + 1 end
end
local PRELUDE = readText(ROOT .. "/src/game/sa_lua_prelude.inc"):match('R"LUA%((.*)%)LUA"')
local MOD = ROOT .. "/examples/mods/multiplayer-race/scripts/"

local clock, games, line = 0, {}, {}
local LATE = 3 -- pictures a message needs

local built_in = false -- as the part of the game (sa_lua_builtin.h), not as a mod
local function new_game(name, with_mod, x, y)
  local g = { name = name, x = x or 0, y = y or 0, z = 10, h = 0, health = 100, area = 0, cars = {}, rings = {}, blips = {}, files = {}, keys = {}, pads = {}, toasts = {}, texts = {},
    control = true, threads = {}, speed = 0, sent = 0, next_ = 1, players_seen = {}, mod = with_mod ~= false }
  local env = setmetatable({}, { __index = function(_, k) return ({ string = string, table = table, math = math, utf8 = utf8, pairs = pairs, ipairs = ipairs, type = type, tostring = tostring,
    tonumber = tonumber, assert = assert, error = error, pcall = pcall, xpcall = xpcall, select = select, next = next, setmetatable = setmetatable, coroutine = coroutine })[k] end })
  g.env = env
  local N = {}
  local function car() return g.cars[g.car] end
  function N.GET_PLAYER_CHAR() return 1 end
  function N.STORE_WANTED_LEVEL() return g.stars or 0 end
  function N.CLEAR_WANTED_LEVEL() g.stars = 0 return true end
  function N.IS_PLAYER_PLAYING() return g.health > 0 end
  function N.GET_CHAR_COORDINATES() return g.x, g.y, g.z end
  function N.SET_CHAR_COORDINATES(_, a, b, c) g.x, g.y, g.z = a, b, c return true end
  function N.GET_CHAR_HEALTH() return g.health end
  function N.GET_CHAR_HEADING() return g.h end
  function N.GET_AREA_VISIBLE() return g.area end
  function N.SET_PLAYER_CONTROL(_, on) g.control = on == 1 return true end
  function N.IS_CHAR_IN_ANY_CAR() return g.car ~= nil end
  function N.STORE_CAR_CHAR_IS_IN_NO_SAVE() return g.car end
  function N.WARP_CHAR_FROM_CAR_TO_COORD(_, a, b, c) g.car, g.x, g.y, g.z = nil, a, b, c return true end
  function N.HAS_MODEL_LOADED() return true end
  function N.CREATE_CAR(model, a, b, c) local id = 100 * (#g.cars + 1) g.cars[#g.cars + 1] = id g.cars[id] = { model = model, x = a, y = b, z = c, h = 0 } return id end
  function N.WARP_CHAR_INTO_CAR(_, id) g.car = id local c = g.cars[id] g.x, g.y, g.z = c.x, c.y, c.z return true end
  function N.SET_CAR_COORDINATES(id, a, b, c) local k = g.cars[id] k.x, k.y, k.z = a, b, c if id == g.car then g.x, g.y, g.z = a, b, c end return true end
  function N.GET_CAR_COORDINATES(id) local k = g.cars[id] return k.x, k.y, k.z end
  function N.SET_CAR_HEADING(id, a) g.cars[id].h = a return true end
  function N.GET_CAR_HEADING(id) return g.cars[id].h end
  function N.GET_CAR_MODEL(id) return g.cars[id].model end
  function N.IS_CAR_DEAD(id) return g.cars[id].dead or false end
  function N.GET_CAR_HEALTH(id) return g.cars[id].health or 1000 end
  function N.GET_CAR_SPEED() return g.speed end
  function N.FREEZE_CAR_POSITION(id, on) g.cars[id].frozen = on == 1 return true end
  function N.GET_GROUND_Z_FOR_3D_COORD() return g.no_ground and 0.0 or 10.0 end
  function N.CREATE_CHECKPOINT(kind, a, b, c) g.next_ = g.next_ + 1 g.rings[g.next_] = { kind = kind, x = a, y = b, z = c } return g.next_ end
  function N.DELETE_CHECKPOINT(id) g.rings[id] = nil return true end
  function N.ADD_BLIP_FOR_COORD() g.next_ = g.next_ + 1 g.blips[g.next_] = true return g.next_ end
  function N.REMOVE_BLIP(id) g.blips[id] = nil return true end
  env.wait = function(ms) coroutine.yield(clock + math.max(1, ms or 0)) end
  env.thread = function(fn, ...) g.threads[#g.threads + 1] = { co = coroutine.create(fn), args = table.pack(...), at = 0 } end
  env._traceback = trace
  env.log = function(...) g.said = table.concat({ ... }, " ") end
  env.load = function(s, n) return load(s, n, "t", env) end
  env.mod = { name = "a folder of any name", close = built_in and function() g.closed = true end or nil }
  env.map = { marker = function() if g.marker then return g.marker[1], g.marker[2] end end,
    route = function(x1, y1, _, x2, y2) -- a street that goes east or west first, then north or south, a point every 20 m
      if g.no_road then return nil, "no road leads there" end
      local l = {}
      local function leg(ax, ay, bx, by)
        local n = math.max(1, math.ceil((math.abs(bx - ax) + math.abs(by - ay)) / 20))
        for i = #l == 0 and 0 or 1, n do l[#l + 1] = { x = ax + (bx - ax) * i / n, y = ay + (by - ay) * i / n, z = 9.5 } end
      end
      leg(x1, y1, x2, y1); leg(x2, y1, x2, y2)
      return l
    end }
  env.fs = { read = function(p) return g.files[p] end, write = function(p, s) g.files[p] = s return true end }
  local defaults = { menu = "R", yes = "Y", no = "N", car = "Sultan", laps = 3 }
  local function me() for i = 1, 8 do if g.line and line[i] == g then return i end end end
  env.game = { api = "0.7", language = function() return g.language or "en" end, _tr = function(s) return s end, ms = function() return clock end, frame = function() return clock // 33 end,
    native = function(cmd, ...) coroutine.yield(0) if N[cmd] then return N[cmd](...) end return true end, -- 0: again in this picture, after the others
    _toast = function(s) g.toasts[#g.toasts + 1] = s end, _say = function(_, s) g.toasts[#g.toasts + 1] = s end, _noteKey = function() end,
    _mission = function() return g.mission or false end, _padDevice = function() return g.device or "keyboard" end, _padLabel = function(b) return b == "chord" and "SELECT" or b:upper() end,
    _padChord = function(k) return g.pads.select and g.pads[k] or false end, _covered = function() return false end,
    _finger = function() if g.device == "touch" then return 62, 30 end return 0, 0 end, -- a phone
    _keydown = function(k) return g.keys[k] or false end, _padDown = function(k) return g.pads[k] or false end,
    _hud = function(kind, _, y, _, h, _, _, rgba, _, s) if kind == 1 then g.low = math.max(g.low or 0, y + h) end if kind == 2 then g.buttons[s] = true g.row_text = g.row_text or {} g.row_text[s] = g.texts[#g.texts] elseif kind == 5 then g.chosen = true elseif kind == 0 or kind == 6 then if g.chosen then g.selected, g.chosen = s, nil end g.texts[#g.texts + 1] = s end return true end,
    _map = function(_, _, _, _, _, _, _, points) g.map_points = #points return true end,
    _lock = function() end, _track = function() end, _vehColours = function() return 3, 9 end, _weather = function() return 0 end,
    _setGet = function(k) return defaults[k] end, _setSet = function(k, v) defaults[k] = tonumber(v) or v end, _setReg = function() return true end,
    _mpId = me,
    _mpPlayer = function(n) local o = g.line and line[n] if not o then return nil end
      return { id = n, me = o == g, host = n == 1, name = o.name, x = o.x, y = o.y, z = o.z, inVehicle = o.car ~= nil, seat = o.seat or 0 } end,
    _mpGhost = function(on) if on and not g.line then return nil, "not connected" end g.ghost = on return true end, -- the engine's part: sa_net_watch.cpp
    _mpStreets = function(on) if on and not g.line then return nil, "not connected" end g.empty = on return true end,
    _mpWatch = function(n) if n then assert(n ~= me() and line[n], "nobody to watch") end g.watched = n return true end,
    _mpWatching = function() return g.watched end, _mpGetOut = function() return g.keys.F or g.pads.triangle or false, "F" end,
    _mpEventId = function(c, e) return c .. ":" .. e end,
    _mpSend = function(to, id, ...)
      if not g.line then return nil, "not connected" end
      local v = table.pack(...)
      assert(v.n <= 16, "more than 16 numbers")
      for i = 1, v.n do assert(type(v[i]) == "number", "a message carries numbers, no text") end
      for i = 1, v.n do if math.type(v[i]) == "float" then v[i] = string.unpack("<f", string.pack("<f", v[i])) end end
      g.sent = g.sent + 1
      for n = 1, 8 do if line[n] and line[n] ~= g and (to == 0 or to == n) then table.insert(line[n].inbox, { clock + LATE * 33, id, me(), v }) end end
      return true
    end }
  g.inbox = {}
  assert(load(PRELUDE, "=prelude", "t", env))()
  local loaded = {}
  env.require = function(m) if loaded[m] == nil then loaded[m] = assert(load(readText(MOD .. m .. ".lua"), "@" .. m, "t", env))() end return loaded[m] end
  if g.mod then env.thread(assert(load(readText(MOD .. "main.lua"), "@main", "t", env))) end
  g.race = g.mod and setmetatable({}, { __index = function(_, k) return env.require("race")[k] end })
  games[#games + 1] = g
  return g
end

local function step()
  clock = clock + 33
  for _, g in ipairs(games) do
    g.texts, g.buttons, g.low = {}, {}, nil
    while g.inbox[1] and g.inbox[1][1] <= clock do local m = table.remove(g.inbox, 1) g.env._mpNews(m[2], m[3], table.unpack(m[4], 1, m[4].n)) end
    if g.drive then -- towards the checkpoint that is shown
      local ring = select(2, next(g.rings))
      local c = g.cars[g.car]
      if ring and c and g.control and not c.frozen and not c.dead then
        local dx, dy = ring.x - g.x, ring.y - g.y
        local far = math.sqrt(dx * dx + dy * dy)
        local go = math.min(far, g.drive * 0.033)
        g.speed = g.drive
        if far > 0 then g.x, g.y = g.x + dx / far * go, g.y + dy / far * go end
        c.x, c.y = g.x, g.y
      end
    else g.speed = 0 end
    g.env._dispatch("frame")
    local i, guard = 1, 0
    while i <= #g.threads do -- threads made on the way run in this picture too
      local t = g.threads[i]
      if t.at <= clock and t.last ~= clock then
        local ok, at = coroutine.resume(t.co, table.unpack(t.args, 1, t.args.n))
        t.args = { n = 0 }
        if not ok then error(g.name .. ": " .. tostring(at) .. "\n" .. trace("", t.co)) end
        if coroutine.status(t.co) == "dead" then table.remove(g.threads, i)
        elseif at == 0 or at == nil then table.remove(g.threads, i); g.threads[#g.threads + 1] = t
        else t.at = at; i = i + 1 end
        guard = guard + 1
        assert(guard < 20000, "a thread never waits")
      else i = i + 1 end
    end
  end
end
local function run(seconds) for _ = 1, seconds * 1000 // 33 do step() end end
local function until_(what, seconds) for _ = 1, (seconds or 30) * 1000 // 33 do if what() then return true end step() end return what() and true or false end
local function press(g, key) g.keys[key] = true g.env._dispatch("key", key) run(0.1) g.keys[key] = nil g.env._dispatch("key_up", key) run(0.1) end
local function tap(g, button) -- only what is on the screen can be tapped
  if not g.buttons[button] then check(false, g.name .. " sees the button " .. button) return end
  g.env._dispatch("hud_button", button)
  run(0.3)
end
local function tap_row(g, text) -- a row of the menu, by its text
  for id in pairs(g.buttons) do if id:find(" row ", 1, true) and g.row_text[id]:find(text, 1, true) then return tap(g, id) end end
  check(false, g.name .. " sees the row " .. text)
end
local function pick(g, ...) -- opens the menu and picks rows by the beginning of their text
  press(g, "R") -- (the row that is picked is marked before its text)
  for _, want in ipairs{ ... } do
    run(0.2)
    local tries = 0
    while not (g.selected or ""):find(want, 1, true) and tries < 15 do press(g, "Down") tries = tries + 1 end
    if tries == 15 then check(false, g.name .. " finds the row " .. want) return end
    press(g, "Enter")
  end
  run(0.2)
end
local function sees(g, text) for _, s in ipairs(g.texts) do if s:find(text, 1, true) then return true end end return false end
local function told(g, text) for _, s in ipairs(g.toasts) do if s:find(text, 1, true) then return true end end return false end
local function connect(...)
  line = { ... }
  for _, g in ipairs(line) do g.line = true end
  for i, g in ipairs(line) do g.env._dispatch("multiplayer_started", i) for n = 1, #line do if n ~= i then g.env._dispatch("player_joined", n) end end end
  run(1)
end
local function drop(g)
  local n for i = 1, 8 do if line[i] == g then n = i end end
  line[n] = nil
  g.line = nil
  g.env._dispatch("multiplayer_ended")
  for _, o in pairs(line) do o.env._dispatch("player_left", n) end
end
local function fresh() games, line = {}, {} end
local function count(t) local n = 0 for _ in pairs(t) do n = n + 1 end return n end
local function phases(...) local l = {} for i, g in ipairs{ ... } do l[i] = g.race.phase end return table.concat(l, " ") end

-- ---- the sums ----
do
  local g = new_game("sums")
  run(0.1)
  local track, store, tracks = g.env.require("track"), g.env.require("store"), g.env.require("tracks")
  local road = g.env.map.route(0, 0, nil, 900, 700)
  local t = track.from_road(road)
  check(track.wrong(t) == nil and #t.points >= 5 and #t.points <= 10, "a road of 1.6 km: " .. #t.points .. " checkpoints")
  local corner = false
  for _, p in ipairs(t.points) do corner = corner or (math.abs(p.x - 900) < 12 and p.y > 0 and p.y < 40) end
  check(corner, "one right behind the corner")
  check(t.points[#t.points].x == 900 and t.points[#t.points].y == 700, "the last one is the target")
  check(math.abs(t.start.h - 270) < 1, "the start looks along the street")
  local long = track.from_road(g.env.map.route(-2900, -2900, nil, 2900, 2900))
  check(long and #long.points <= track.MAX_POINTS and track.wrong(long) == nil, "across the whole map: " .. #long.points .. " checkpoints, not over the limit")
  check(track.from_road(g.env.map.route(0, 0, nil, 30, 0)) == nil, "next door is no race")
  -- a start with a corner after 40 m: the race begins behind it
  local bent = g.env.map.route(0, 0, nil, 40, 900)
  local moved = track.from_road(bent)
  check(track.run(bent) < 60 and math.abs(moved.start.x - 40) < 0.1 and moved.start.y < 60 and math.abs(moved.start.h) < 1, "a start line needs a straight")
  local ring = {}
  for i = 0, 40 do ring[#ring + 1] = { x = math.min(i, 2) * 20, y = math.max(0, math.min(i - 2, 18)) * 20, z = 9.5 } end
  for i = 21, #ring do ring[i] = nil end
  for i = 1, 2 do ring[#ring + 1] = { x = 40 - i * 20, y = 340, z = 9.5 } end
  for i = 1, 17 do ring[#ring + 1] = { x = 0, y = 340 - i * 20, z = 9.5 } end
  local round = track.from_road(ring, true)
  local last = round.points[#round.points]
  check(round.start.y > 10 and last.x == round.start.x and last.y == round.start.y and round.length > 600, "a lap too, and it still ends where it began: " .. round.start.x .. " " .. round.start.y .. " " .. last.x .. " " .. last.y .. " " .. round.length)
  local x1, y1 = track.grid(t, 1)
  local x2, y2 = track.grid(t, 2)
  local x3 = track.grid(t, 3)
  check(math.abs(y1 - y2) > 4 and math.abs(x1 - x2) < 0.1 and math.abs(x1 - x3 - 8) < 0.1, "the places at the start: side by side, then behind")
  local near = math.huge
  local function place(n) local x, y = track.grid(t, n, 8) return { x = x, y = y } end
  for i = 2, 8 do for k = 1, i - 1 do near = math.min(near, track.flat(place(i), place(k))) end end
  local from = t.start.x - place(8).x
  check(near > 4 and from <= 14.01 and place(1).x - t.start.x < 12, "eight places, none behind the beginning of the road (" .. string.format("%.0f m behind the line, %.0f in front", from, place(1).x - t.start.x) .. ")")
  local back = store.parse(store.write(t))
  check(back and track.sum(back) == track.sum(t) and #back.points == #t.points, "a track survives its file")
  for _, bad in ipairs{ "", "track 1\n", "track 1\nstart 0 0 10 0\npoint 1 2\n", "track 1\nstart 0 0 10 0\npoint 99999 0 10\n", "track 1\nstart 0 0 10 0\npoint nan 0 10\n",
    "track 1\nstart 0 0 10 0\n" .. ("point 100 100 10\n"):rep(100), "\0\1\2" } do
    if store.parse(bad) then check(false, "a damaged file is refused") end
  end
  local per = {}
  for _, t in ipairs(tracks) do per[t.place] = (per[t.place] or 0) + 1 end
  check(#tracks.places == 3 and per[tracks.places[1]] >= 3 and per[tracks.places[2]] >= 3 and per[tracks.places[3]] >= 3, #tracks .. " ready-made tracks, three or more at each place")
  check(store.note(t, 5000) and store.best(t) == 5000 and not store.note(t, 6000) and store.note(t, 4000) and store.best(t) == 4000, "best times")
end

-- ---- alone ----
do
  fresh()
  local a = new_game("alone")
  run(0.5)
  pick(a, "Race to my map marker")
  check(told(a, "First put a marker"), "no marker: it says how to set one")
  a.marker = { 600, 300 }
  a.area = 3
  pick(a, "Race to my map marker")
  check(told(a, "leave the building") and a.race.phase == "free", "not out of a building")
  a.area, a.mission, a.toasts = 0, true, {}
  pick(a, "Race to my map marker")
  check(told(a, "finish your mission first") and a.race.phase == "free", "not in a mission")
  a.mission = nil
  pick(a, "Options", "Laps", "Who has no car", "Elegy")
  check(a.env.settings.get("laps") == 4 and a.env.settings.get("car") == "Elegy", "the options: laps and the car")
  press(a, "Backspace") press(a, "Backspace")
  a.env.settings.set("laps", 3) a.env.settings.set("car", "Sultan")
  pick(a, "Race to my map marker")
  check(until_(function() return a.race.phase == "countdown" end, 5), "on foot, no car: one is made and the countdown runs")
  check(a.car and a.cars[a.car].model == 560 and a.cars[a.car].frozen and not a.control, "it is held at the start")
  until_(function() return a.race.phase == "racing" end, 5)
  run(0.1)
  check(a.control and not a.cars[a.car].frozen and count(a.rings) == 1 and count(a.blips) == 2, "GO: the car is free, the next checkpoint and two dots show")
  a.drive, a.stars = 30, 4
  run(8)
  check(a.stars == 0, "no police in a race")
  check(sees(a, "Checkpoint ") and a.race.people[1].passed > 0, "checkpoints count: " .. a.race.people[1].passed)
  -- stuck: the key brings it back
  local passed = a.race.people[1].passed
  a.drive, a.x, a.y = nil, a.x + 300, a.y - 300
  a.keys.Y = true run(1.2) a.keys.Y = nil run(1)
  local p = a.env.require("track").point(a.race.track, passed)
  check(math.abs(a.x - p.x) + math.abs(a.y - p.y) < 3 and a.control, "holding Yes: back at the last checkpoint")
  -- the car explodes, the player dies and wakes up at the hospital
  a.cars[a.car].dead, a.health, a.car = true, 0, nil
  run(3)
  a.health, a.x, a.y = 100, 2000, 2000
  run(4)
  check(a.car and math.abs(a.x - p.x) < 3 and a.cars[a.car].model == 560 and a.race.phase == "racing", "after dying: a new car at the last checkpoint, the race goes on")
  a.drive = 40
  check(until_(function() return a.race.phase == "finished" end, 60), "the finish")
  run(0.2)
  check(sees(a, "1st   You   0:") and count(a.rings) == 0 and count(a.blips) == 0, "the result, and nothing left on the map")
  check(until_(function() return a.race.phase == "free" end, 25), "the list goes away by itself")
  a.drive = nil
  pick(a, "Ready-made tracks", "Las Venturas", "Redsands")
  check(until_(function() return a.race.phase == "racing" end, 10) and a.race.track.laps == 3, "a ready-made track in laps")
  a.drive = 70
  check(until_(function() return a.race.phase == "finished" end, 200), "three laps")
  run(0.2)
  check(sees(a, "Your best time here"), "a first best time")
  press(a, "N")
  check(a.race.phase == "free", "No closes the list")
  a.no_road = true
  pick(a, "Ready-made tracks", "San Fierro", "Over the")
  check(told(a, "no road leads there") and a.race.phase == "free", "no road: it says so")
  a.no_road, a.drive = nil, nil
  pick(a, "Ready-made tracks", "San Fierro", "Over the")
  until_(function() return a.race.phase == "racing" end, 10)
  pick(a, "Leave the race")
  check(a.race.phase == "finished", "leaving a race alone")
  check(a.control, "with the control back")
end

-- ---- making a track ----
do
  fresh()
  local a = new_game("maker")
  run(0.5)
  pick(a, "My tracks")
  check(told(a, "No tracks yet"), "no own tracks yet")
  pick(a, "Make a track")
  run(0.1)
  check(sees(a, "Drive to the start"), "it says what to do")
  for _, p in ipairs{ { 0, 0 }, { 200, 0 }, { 205, 0 }, { 200, 200 }, { 5000, 5000, true }, { 0, 200 }, { 0, 40 } } do
    a.x, a.y = p[1], p[2]
    press(a, "Y")
    if p[3] then press(a, "N") end
  end
  run(0.1)
  check(sees(a, "4 checkpoints") and told(a, "Too close"), "four checkpoints, one slip refused, one taken back")
  check(count(a.blips) == 5, "each has a dot")
  pick(a, "Save: it goes round")
  check(told(a, "Saved as My track 1") and count(a.blips) == 0, "saved")
  local files = a.files
  fresh()
  a = new_game("later")
  a.files = files
  run(0.5)
  pick(a, "My tracks", "My track 1")
  check(until_(function() return a.race.phase == "racing" end, 10) and #a.race.track.points == 5 and a.race.track.laps == 3, "after a restart it is there, in three laps")
  pick(a, "Leave the race")
  press(a, "N")
  pick(a, "My tracks", "Delete a track", "My track 1")
  a.toasts = {}
  pick(a, "My tracks")
  check(told(a, "No tracks yet"), "and deleted")
end

-- ---- together ----
local function three()
  fresh()
  local a, b, c, d = new_game("Ann", true, 0, 0), new_game("Bob", true, 2500, 2500), new_game("Cid", true, -100, 50), new_game("Dan", false)
  if not built_in then run(0.3) end -- (the part of the game starts with the connection)
  connect(a, b, c, d)
  return a, b, c, d
end
do
  local a, b, c, d = three()
  check(a.race.has[2] and a.race.has[3] and not a.race.has[4] and c.race.has[1], "who has the mod is known")
  b.marker = { 1500, 1800 }
  b.x, b.y = 2500, 2500
  pick(b, "Race to my map marker") -- a guest, not the host, makes it
  run(0.5)
  check(sees(a, "Bob invites you to a race") and sees(a, "Race to the map marker") and sees(a, "[Y] Join"), "the others are asked")
  check(sees(b, "Ann: asked") and not sees(b, "Dan"), "the maker sees who is asked, not who lacks the mod")
  check(a.env.require("track").sum(a.race.track) == b.env.require("track").sum(b.race.track), "with the same track")
  press(a, "Y")
  c.pads.select, c.pads.right = true, true run(0.2) c.pads = {} -- on a controller
  check(until_(function() return phases(a, b, c) == "countdown countdown countdown" end, 10), "both join, by key and by pad: everybody is at the start")
  local apart = math.sqrt((a.x - b.x) ^ 2 + (a.y - b.y) ^ 2)
  check(apart > 4 and apart < 20 and a.x ~= c.x, "side by side (" .. apart // 1 .. " m)")
  until_(function() return phases(a, b, c) == "racing racing racing" end, 5)
  a.drive, b.drive, c.drive = 40, 50, 30
  run(10)
  check(sees(b, "1st of 3") and sees(a, "2nd of 3") and sees(c, "3rd of 3"), "the places on the way")
  check(until_(function() return a.race.over and b.race.over and c.race.over end, 120), "everybody finishes")
  run(0.2)
  for _, g in ipairs{ a, b, c } do
    local l = {}
    for i, e in ipairs(g.race.standing(function() end)) do l[i] = e.id end
    check(table.concat(l, " ") == "2 1 3", g.name .. " sees the same order")
  end
  check(a.race.people[2].time == b.race.people[2].time, "and the same times")
  check(d.sent == 0 and #d.toasts == 0, "who has no mod notices nothing")
end
do
  local a, b, c = three()
  pick(a, "Ready-made tracks", "Las Venturas", "Fort Carson")
  run(0.5)
  check(sees(b, "Fort Carson to"), "a ready-made track has its name")
  press(b, "N")
  check(told(a, "Bob does not join") and b.race.phase == "free", "Bob says no")
  press(a, "Y")
  check(until_(function() return a.race.phase == "countdown" end, 10) and told(c, "began without you") and c.race.phase == "free", "start now: Cid had not answered")
  pick(c, "Ready-made tracks", "San Fierro", "Over the")
  run(0.5)
  check(sees(b, "Cid invites you") and not sees(a, "Cid invites you"), "another race beside it: only Bob is free")
  press(b, "Y")
  until_(function() return phases(b, c) == "racing racing" end, 12)
  check(phases(a, b, c) == "racing racing racing" and a.race.id ~= b.race.id and b.race.id == c.race.id, "two races at once")
  pick(c, "Stop the race for everybody")
  run(0.5)
  check(phases(a, b, c) == "racing free free" and b.control and count(b.rings) == 0, "Cid stops his, Ann's goes on (" .. phases(a, b, c) .. " " .. tostring(b.control) .. " " .. count(b.rings) .. ")")
end
do
  local a, b, c = three()
  -- both press at the same moment
  pick(b, "Ready-made tracks", "San Fierro", "Over the")
  run(0.5)
  press(a, "R")
  check(a.race.phase == "asked" and told(a, "Answer the invitation") and b.race.phase == "asking", "who is asked has to answer before making a race")
  press(a, "N") run(0.5)
  press(c, "N") run(1)
  check(b.race.phase ~= "asking", "everybody said no: Bob drives alone")
  three()
  local l = line
  LATE = 60
  for i = 1, 2 do
    local t = l[i].env.require("track").from_road(l[i].env.map.route(0, 0, nil, 400 + 100 * i, 500))
    t.code = i
    l[i].env.require("race").propose(t)
  end
  LATE = 3
  run(4)
  check(l[1].race.phase == "asking" and l[2].race.phase == "asked" and l[2].race.owner == 1 and l[3].race.phase == "asked", "two races made at the same moment: the one of the lower number counts")
end
do -- eight, with and without fingers: everybody is asked, has a place of their own, and the list of results fits on the screen
  for _, device in ipairs{ "keyboard", "touch" } do
    fresh()
    local all = {}
    for i = 1, 8 do all[i] = new_game("Player" .. i, true, i * 10, 0) all[i].device = device end
    run(0.3)
    connect(table.unpack(all))
    local t = all[8].env.require("track").from_road(all[8].env.map.route(0, 0, nil, 900, 700))
    t.code = 1
    all[8].race.propose(t)
    run(0.5)
    local asked = 0
    for i = 1, 7 do asked = asked + (all[i].race.phase == "asked" and 1 or 0) end
    check(asked == 7 and sees(all[8], "Player1: asked") and sees(all[8], "Player7: asked"), device .. ": the eighth player asks the seven others")
    for i = 1, 7 do all[i].race.answer(true) end
    local function every(phase) for _, g in ipairs(all) do if g.race.phase ~= phase then return false end end return true end
    check(until_(function() return every("countdown") end, 20), "all eight are at the start")
    local near = math.huge
    for i = 2, 8 do for k = 1, i - 1 do near = math.min(near, math.sqrt((all[i].x - all[k].x) ^ 2 + (all[i].y - all[k].y) ^ 2)) end end
    check(near > 4, "each on a place of their own (" .. near // 1 .. " m apart at least)")
    until_(function() return every("racing") end, 5)
    for i, g in ipairs(all) do g.drive = 30 + 4 * i end
    run(6)
    check(sees(all[8], "1st of 8") and sees(all[1], "8th of 8"), "first and eighth on the way")
    check(until_(function() for _, g in ipairs(all) do if not g.race.over then return false end end return true end, 150), "all eight finish")
    run(0.2)
    local same = true
    for _, g in ipairs(all) do for i, e in ipairs(g.race.standing(function() end)) do same = same and e.id == 9 - i end end
    check(same and sees(all[3], "8th   Player1") and sees(all[3], "1st   Player8"), "the same order in all eight games, eight lines")
    check(all[3].low and all[3].low <= 448, "the list ends above the bottom edge (" .. tostring(all[3].low and all[3].low // 1) .. " of 448)")
  end
end
do -- leaving
  local a, b, c = three()
  pick(b, "Ready-made tracks", "Los Santos", "Grove")
  run(0.5)
  press(a, "Y") press(c, "Y")
  until_(function() return phases(a, b, c) == "racing racing racing" end, 10)
  a.drive, c.drive = 60, 60
  drop(b)
  run(1)
  check(sees(a, "Bob (out)") or a.race.people[2].out, "the maker leaves the game: out")
  check(b.race.phase == "racing" and told(b, "you go on alone"), "for the maker the race goes on alone")
  b.drive = 60
  check(until_(function() return a.race.over and c.race.over and b.race.over end, 200), "everybody finishes all the same")
  run(0.2)
  check(b.race.people[1].time and b.race.phase == "finished" and sees(a, "Bob   left"), "with a result")
  a, b, c = three()
  pick(a, "Ready-made tracks", "Los Santos", "Grove")
  run(0.5)
  press(b, "Y")
  drop(a)
  run(1)
  check(phases(a, b, c) == "free free free", "the maker leaves before the start: no race")
  a, b, c = three()
  pick(a, "Ready-made tracks", "Los Santos", "Grove")
  run(0.5)
  press(b, "Y") press(c, "Y")
  until_(function() return b.race.phase == "countdown" end, 10)
  c.no_ground = true
  for _, g in ipairs{ b, c } do drop(g) end
  run(5)
  check(b.control and not (b.car and b.cars[b.car].frozen) and phases(a, b, c) == "racing racing racing", "the connection ends in the countdown: nobody stays held")
end
do -- three: the first is a ghost and watches, the best placed first, and every way out
  local function race_of(...)
    local l = { ... }
    pick(l[1], "Ready-made tracks", "Los Santos", "Grove")
    run(0.5)
    for i = 2, #l do press(l[i], "Y") end
    until_(function() for _, g in ipairs(l) do if g.race.phase ~= "racing" then return false end end return true end, 12)
  end
  local a, b, c = three()
  race_of(a, b, c)
  check(a.empty and b.empty and c.empty, "no traffic for those in the race")
  a.drive, b.drive, c.drive = 80, 20, 25
  check(not a.ghost and until_(function() return a.race.phase == "finished" end, 100), "Ann is home first")
  run(0.3)
  check(a.empty and a.ghost and not b.ghost and not c.ghost and sees(a, "still driving") and not a.watched, "a ghost, and three seconds of results")
  run(3.5)
  check(a.watched == 3 and sees(a, "Watching Cid   2nd of 3") and sees(a, "[Click] Next") and sees(a, "[F] Drive as spectator") and sees(a, "1  You  0:") and not sees(a, "still driving"), "then it watches the best placed; the order on the side")
  press(a, "Left click")
  check(a.watched == 2, "a click: the next one")
  a.pads.cross = true run(0.2) a.pads.cross = nil run(0.2)
  check(a.watched == 3, "Cross: round and round")
  press(a, "F") run(0.2)
  check(not a.watched and a.ghost and sees(a, "[F] Watch the others") and sees(a, "2  Cid"), "F: in the own car, with the order on the side")
  press(a, "Left click")
  check(not a.watched, "a click there does nothing")
  press(a, "R")
  check(told(a, "The others still race") and not a.env.ui.isOpen(), "no new race yet")
  press(a, "N")
  check(a.race.phase == "finished" and a.ghost, "and the way out of the list does not make it solid")
  a.car = nil run(1)
  check(a.watched == 3, "without a car: it watches")
  press(a, "F") run(1)
  check(a.watched == 3 and told(a, "You have no car"), "and stays there")
  a.stars = 2 run(0.6)
  check(a.stars == 0, "no police for a ghost")
  c.drive = 90
  until_(function() return c.race.phase == "finished" end, 60) run(1)
  check(a.watched == 2 and c.ghost and not b.ghost, "Cid is home: on to Bob by itself")
  b.drive = 90
  until_(function() return b.race.phase == "finished" end, 60) run(0.5)
  for _, g in ipairs{ a, b, c } do check(not g.ghost and not g.watched and not g.empty and g.race.over and sees(g, "3rd   "), g.name .. ": over for all, no ghost, the list") end

  a.drive, b.drive, c.drive = nil, nil, nil
  for _, g in ipairs{ a, b, c } do press(g, "N") end
  race_of(a, b, c)
  check(a.race.over == nil, "another race: the last one's end does not count")
  a.drive = 90
  until_(function() return a.race.phase == "finished" end, 60) run(4)
  check(a.watched and a.ghost and not a.race.over, "and its first watches again")

  a, b, c = three() -- the ones watched leave
  race_of(a, b, c)
  a.drive, b.drive, c.drive = 80, 20, 10
  until_(function() return a.race.phase == "finished" end, 100) run(4)
  check(a.watched == 2, "Ann watches Bob")
  drop(b) run(1)
  check(a.watched == 3, "Bob leaves the game: on to Cid")
  pick(c, "Leave the race") run(0.5)
  check(not a.ghost and not a.watched and a.race.over, "Cid gives up: over")

  a, b, c = three() -- the own connection
  race_of(a, b, c)
  a.drive = 80
  until_(function() return a.race.phase == "finished" end, 100) run(4)
  drop(a) run(0.5)
  check(not a.ghost and not a.watched and a.race.over and not a.empty, "the connection ends: no ghost, traffic, the list")

  a, b, c = three() -- who gives up may go
  race_of(a, b, c)
  pick(a, "Leave the race") run(0.3)
  check(a.ghost and sees(a, "You   gave up"), "who gives up is a ghost too")
  run(4)
  check(a.watched and sees(a, "[N] Leave"), "and watches")
  press(a, "N") run(0.3)
  check(a.race.phase == "free" and not a.ghost and not a.watched and not a.empty, "No: out of it, nothing is left")
  fresh()
  local s = new_game("solo") -- alone nothing changes
  run(0.3)
  s.marker = { 600, 300 } pick(s, "Race to my map marker")
  s.drive = 60
  until_(function() return s.race.phase == "finished" end, 60) run(0.2)
  check(s.race.over and s.ghost == nil and s.watched == nil and sees(s, "1st   You"), "alone: no ghost, nobody to watch")
end
do -- slow loading, and the time limit
  local a, b = three()
  b.no_ground = true
  pick(a, "Ready-made tracks", "Los Santos", "Grove")
  run(0.5)
  press(b, "Y") press(a, "Y")
  check(until_(function() return phases(a, b) == "racing racing" end, 25), "one loads for five seconds: the other waits")
  a.drive = 70
  until_(function() return a.race.phase == "finished" end, 100)
  run(1)
  check(sees(b, "The race ends in") and sees(a, "still driving"), "the last one sees the time left")
  check(until_(function() return a.race.over and b.race.over end, 130) and b.race.people[2].out, "too late after two minutes")
  run(0.2)
  check(sees(a, "Bob   too late"), "and the list says so")
end
do -- in a friend's car, in a plane, late
  local a, b = three()
  for _, g in ipairs{ a, b } do g.cars[100] = { model = 411, x = 0, y = 0, z = 10, h = 0 } g.cars[1] = 100 g.car = 100 end
  b.seat = 1
  a.cars[100].dead = false
  pick(a, "Ready-made tracks", "Los Santos", "Grove")
  run(0.5)
  press(b, "Y") press(a, "Y")
  until_(function() return phases(a, b) == "countdown countdown" end, 10)
  check(a.car == 100 and b.car ~= 100 and b.cars[b.car].model == 560, "a driver keeps the car, a passenger gets one")
end
do -- cheats and nonsense
  local a, b, c, d = three()
  local ch = d.env.multiplayer.channel("multiplayer-race 1")
  local nan = 0 / 0
  for _, m in ipairs{ { "invite" }, { "invite", 1 }, { "invite", 5, 1e9, 1, 1, 1, 0, 0, 10, 0 }, { "invite", 5, 1, 1, 1, 1, nan, 0, 10, 0 }, { "invite", 5.5, 1, 1, 1, 1, 0, 0, 10, 0 }, { "points", 5, 1, 1, 2, 3 },
    { "lineup", 5, 1, 2, 3 }, { "go", 5 }, { "stop", 5 }, { "passed", 5, 1, 1 }, { "answer", 5, 1 }, { "out", 5, 99 }, { "ready" }, { "hi", -7 } } do ch.send(table.unpack(m)) end
  run(1)
  check(phases(a, b, c) == "free free free", "nonsense while nothing runs: nothing happens")
  ch.send("invite", 6, 2, 1, 123, 1, 0, 0, 10, 0)
  ch.send("points", 6, 1, 100, 0, 10, 99999, 0, 10)
  run(1)
  check(phases(a, b, c) == "free free free", "a track off the map is not shown")
  ch.send("invite", 7, 2, 1, 123, 1, 0, 0, 10, 0)
  ch.send("points", 7, 1, 100, 0, 10, 200, 0, 10)
  run(1)
  check(phases(a, b, c) == "free free free", "nor one whose checksum is wrong")
  pick(a, "Ready-made tracks", "Los Santos", "Grove")
  run(0.5)
  local id = a.race.id
  ch.send("lineup", id, 2, 3, 4) ch.send("go", id) ch.send("stop", id) ch.send("answer", id, 1)
  run(0.5)
  check(phases(a, b, c) == "asking asked asked", "only the maker says who starts, when, and stops it")
  press(b, "Y") press(c, "Y")
  until_(function() return phases(a, b, c) == "racing racing racing" end, 10)
  local from_b = b.env.multiplayer.channel("multiplayer-race 1")
  from_b.send("passed", id, 9, 1000) from_b.send("passed", id, 1, -5) from_b.send("passed", id, 1, 99999999) from_b.send("passed", id, 1.0, 10) from_b.send("passed", id, nan, 10)
  ch.send("passed", id, 1, 100) ch.send("out", id, 1)
  run(1)
  check(a.race.people[2].passed == 0, "a skipped checkpoint, a wrong time, a wrong type: not counted")
  local total = a.env.require("track").total(a.race.track)
  for n = 1, total do from_b.send("passed", id, n, n) end
  run(1)
  check(a.race.people[2].passed == total - 1 and not a.race.people[2].time, "the whole race in a blink is no finish")
end

do -- a whole race by finger, against one with a controller
  built_in = true
  local a, b = new_game("Ann", true, 100, 0), new_game("Bob", true, 100, 50)
  connect(a, b)
  a.device, b.device = "touch", "pad"
  local function chord(g, k) g.pads.select = true run(0.1) g.pads[k] = true run(0.2) g.pads = {} run(0.2) end
  local function words(g) return table.concat(g.texts, "|") end
  local function no_keys(g, what) check(not words(g):find("%[") and not words(g):find("press"), what .. ": no names of keys (" .. words(g) .. ")") end
  run(0.2)
  check(a.buttons["free menu"] and not next(b.buttons), "one small button, only for the finger")
  tap(a, "free menu")
  no_keys(a, "the menu")
  tap_row(a, "Ready-made tracks") tap_row(a, "Los Santos")
  tap(a, "Los Santos back")
  check(sees(a, "Las Venturas"), "the arrow goes one menu back")
  tap_row(a, "Los Santos") tap(a, "Los Santos close")
  check(not a.env.ui.isOpen(), "the X closes them all")
  tap(a, "free menu") tap_row(a, "Ready-made tracks")
  tap_row(a, "Los Santos") tap_row(a, "Market laps")
  check((a.map_points or 0) > 5 and phases(a, b) == "free free", "a finger sees the track's map before it starts")
  local first = a.map_points
  tap_row(a, "Grove Street") tap_row(a, "Vinewood")
  check(a.map_points ~= first and a.env.ui.isOpen(), "another tap: the map of that one")
  tap_row(a, "Market laps") tap(a, "Los Santos go")
  run(0.4)
  no_keys(a, "asking")
  check(a.buttons["asking yes"] and a.buttons["asking no"] and sees(b, "[SELECT + RIGHT] Join"), "start now and cancel; the other reads the controller's buttons")
  tap(a, "asking no")
  check(phases(a, b) == "free free", "cancelled by finger")
  chord(b, "up")
  check(b.env.ui.isOpen(), "Select + up: the menu")
  local function pad_row(text)
    for _ = 1, 15 do if (b.selected or ""):find(text, 1, true) then break end b.pads.down = true run(0.1) b.pads.down = nil run(0.1) end
    b.pads.cross = true run(0.1) b.pads.cross = nil run(0.3)
  end
  b.map_points = nil
  pad_row("Ready-made") check(not b.map_points, "no map beside the list of places") pad_row("Los Santos") check((b.map_points or 0) > 5, "the map of the track that is chosen") pad_row("Market")
  run(0.4)
  no_keys(a, "asked")
  tap(a, "asked yes")
  check(until_(function() return phases(a, b) == "racing racing" end, 30), "both race: " .. phases(a, b))
  run(2)
  check(a.buttons["racing menu"] and not a.buttons["racing back"] and sees(b, "Hold [SELECT + RIGHT]"), "the way back after GO: only said to who has no finger on the screen")
  no_keys(a, "racing")
  a.x = a.x + 300 a.cars[a.car].x = a.x
  run(6)
  tap(a, "racing back") run(8)
  check(math.abs(a.x - a.race.track.start.x) < 10, "back at the start by finger")
  a.drive, b.drive = 60, 40
  check(until_(function() return a.race.phase == "finished" end, 200), "the finish")
  run(0.2)
  no_keys(a, "results")
  check(a.ghost and not a.watched, "a ghost from the finish on, first with the list")
  tap(a, "results no") run(0.6)
  check(a.race.phase == "finished" and a.watched == 2 and sees(a, "Watching Bob"), "closed by finger: it watches the other")
  no_keys(a, "watching")
  tap(a, "after watch") run(0.3)
  check(not a.watched and a.ghost and sees(a, "You have finished: ghost until the race is over") and a.buttons["after watch"], "by finger back to the own car")
  until_(function() return b.race.phase == "finished" end, 120)
  run(0.5)
  check(not a.ghost and not b.ghost and not a.watched and a.race.over and sees(a, "1st   You") and sees(a, "2nd   Bob"), "over for both: no ghost, the list again")
  chord(b, "left") tap(a, "results no")
  check(phases(a, b) == "free free", "closed by controller and by finger")
  a.drive, b.drive = nil, nil
  tap(a, "free menu") tap_row(a, "Make a track")
  no_keys(a, "making a track")
  tap(a, "editing yes") a.x = a.x + 50 a.cars[a.car].x = a.x run(0.1) tap(a, "editing yes") a.x = a.x + 50 a.cars[a.car].x = a.x run(0.1) tap(a, "editing yes") tap(a, "editing no")
  tap(a, "editing menu") tap_row(a, "Save: from the start")
  check(told(a, "Saved as My track 1"), "a track by finger")
  built_in = false
end

do -- how to get back to the last checkpoint: after GO, then only for somebody who is stuck; and the names of the buttons in use
  fresh()
  local a = new_game("hint") run(0.1)
  local HINT = "back to the last checkpoint"
  a.marker = { 600, 900 } pick(a, "Race to my map marker")
  until_(function() return a.race.phase == "racing" end, 10) run(0.5)
  check(sees(a, "Hold [Y]: " .. HINT), "after GO: how to get back")
  a.device = "pad" run(0.1)
  check(sees(a, "Hold [SELECT + RIGHT]: " .. HINT), "the player takes a controller: its buttons")
  a.device = "touch" run(0.1)
  check(a.buttons["racing menu"] and not sees(a, "Hold"), "the controls on the screen: no words about keys")
  a.device = nil a.drive = 20 run(3)
  check(sees(a, "Hold [Y]"), "three and a half seconds after GO: still there")
  run(2.5)
  check(not sees(a, HINT) and a.race.phase == "racing", "six seconds after GO, driving: gone")
  a.device = "touch" run(0.1)
  check(a.buttons["racing menu"] and not a.buttons["racing back"], "no button either")
  a.device, a.drive = nil, nil run(2.5)
  check(not sees(a, HINT), "standing for two and a half seconds: not yet")
  run(1.5)
  check(sees(a, "Hold [Y]"), "for four: there again")
  a.drive = 20 run(0.8)
  check(not sees(a, HINT), "driving: gone")
end

do -- in another language: from the menu to the results no English text, and what the others are sent stays numbers (_mpSend above)
  local WORDS = {}
  for _, l in ipairs{ "de", "es", "fr", "pt_BR", "tr" } do WORDS[l] = load(readText(MOD .. "words_" .. l .. ".lua"), l, "t", {})() end
  for l, w in pairs(WORDS) do
    fresh()
    local a, b = new_game("Ann", true, 0, 0), new_game("Bob", true, 50, 50)
    local english, code = {}, (l:gsub("_", "-"))
    for text, t in pairs(w) do if t ~= text and not text:find("%%") and #text > 4 then english[text] = true end end
    a.language = code
    b.device = "pad"
    connect(a, b)
    local found
    local function look(device)
      a.device = device run(0.1)
      for _, s in ipairs(a.texts) do if english[s] then found = s end end
    end
    a.drive = nil
    press(a, "R") look() press(a, "Down") press(a, "Enter") run(0.2) look() press(a, "Enter") run(0.2) look("touch") a.device = nil press(a, "Enter") run(0.3) look() look("touch") look()
    check(b.race.phase == "asked" and sees(b, "Ann invites you to a race") and sees(b, "Grove Street to the beach") and sees(a, w["Start now"]), l .. ": asked in the own language, read in the other's")
    b.pads.select = true run(0.1) b.pads.right = true run(0.2) b.pads = {}
    until_(function() return phases(a, b) == "racing racing" end, 20) run(0.5)
    look("touch") look() look("pad") look()
    check(sees(a, (w["Hold %s: back to the last checkpoint"]:format("[Y]"))), l .. ": the way back")
    a.language = "en" run(0.1)
    check(sees(a, "Hold [Y]: back"), l .. ": the player changes the language in the race")
    a.language = code
    a.drive, b.drive = 60, 45
    until_(function() return a.race.phase == "finished" end, 120) run(1) look("touch") look()
    check(sees(a, w["still driving"]) and sees(a, w["1st"] .. "   " .. w["You"]), l .. ": the results")
    run(4) look("touch") look()
    check(sees(a, (w["Watching %s"]:format("Bob"))), l .. ": watching")
    until_(function() return a.race.over end, 120) run(0.3) look()
    for _, s in ipairs(a.toasts) do if english[s] then found = s end end
    check(not found, l .. ": no English text" .. (found and ": " .. found or ""))
  end
  fresh()
  local old = new_game("old") -- an older game: no game.language
  old.env.game.language = nil
  run(0.1) press(old, "R") run(0.2)
  check(sees(old, "Ready-made tracks"), "a game without game.language: English")
end

do -- part of the game: there while connected, gone afterwards
  built_in = true
  local a, b, c = three()
  a.device = "pad"
  c.device = "touch"
  run(5)
  check(told(b, "Press [R] for races") and told(a, "Press [SELECT + UP] for races") and told(c, "Tap Race for races"), "it says once how to open it, for the keyboard, the controller and a finger")
  a.device, c.device = nil, nil
  pick(a, "Ready-made tracks", "San Fierro", "Down Mount")
  run(0.5)
  press(b, "Y")
  b.mission = true
  press(c, "Y")
  until_(function() return a.race.phase == "racing" end, 25)
  check(a.car and a.cars[a.car].model == 468, "down the mountain by bike")
  check(b.race.phase == "free" and b.control and a.race.people[2].out, "who got into a mission after the answer stays out")
  drop(b)
  run(1)
  check(b.closed and not c.closed, "not connected, no race: it ends itself")
  drop(c)
  run(1)
  check(not c.closed and c.race.phase == "racing", "the connection ends in a race: first the race")
  c.drive = 70
  until_(function() return c.race.phase == "finished" end, 120)
  press(c, "R")
  check(not c.env.ui.isOpen(), "then no new one")
  press(c, "N") run(0.2)
  check(c.closed, "and it ends itself")
  built_in = false
end

print(failed .. " failed")
return failed > 0 and 1 or 0

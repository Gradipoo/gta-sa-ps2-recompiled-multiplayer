// [sa] The curated mod API, written in Lua on top of game.native (sa_lua.cpp loads it into every mod's state before the
// mod's own code). Documented in docs/MODS.md "Scripts". Keep it small: anything here is part of the API contract.
R"LUA(
local native, wait, thread = game.native, wait, thread

-- events -------------------------------------------------------------------------------------------------------------
local EV, busy = {}, {}
events = {}
local DERIVED = { vehicle_enter = true, vehicle_exit = true, weapon_change = true, wanted_change = true,
  money_change = true, player_died = true }
local startWatcher
function events.on(name, fn)
  assert(type(name) == "string" and type(fn) == "function", "events.on(name, function)")
  EV[name] = EV[name] or {}
  table.insert(EV[name], fn)
  if DERIVED[name] then startWatcher() end
  return function() events.off(name, fn) end
end
function events.off(name, fn)
  local l = EV[name]
  if not l then return end
  for i = #l, 1, -1 do if l[i] == fn then table.remove(l, i) end end
end
-- host side: one thread per handler; a "frame" handler is not started again while it is still running (it may wait)
function _dispatch(name, ...)
  local l = EV[name]
  if not l then return end
  for _, fn in ipairs({table.unpack(l)}) do
    if not (name == "frame" and busy[fn]) then
      busy[fn] = true
      thread(function(...)
        local ok, e = xpcall(fn, _traceback, ...)
        busy[fn] = nil
        if not ok then error(e, 0) end
      end, ...)
    end
  end
end
function _dispatch_now(name, ...) -- no yielding (unload)
  local l = EV[name]
  if not l then return end
  for _, fn in ipairs(l) do
    local ok, e = pcall(fn, ...)
    if not ok then log("error in " .. name .. " handler: " .. tostring(e)) end
  end
end

-- keys ---------------------------------------------------------------------------------------------------------------
keys = {}
function keys.down(name) return game._keydown(name) end
function keys.on(name, fn)
  game._noteKey(name)
  local want = string.lower(name)
  return events.on("key", function(k) if string.lower(k) == want then fn(k) end end)
end
function keys.onUp(name, fn) -- 0.3: the key was let go (a "key_up" event with the key's name)
  game._noteKey(name)
  local want = string.lower(name)
  return events.on("key_up", function(k) if string.lower(k) == want then fn(k) end end)
end

-- settings (0.4): the mod's own page in F5 > Mods > the mod > Settings; values live in <mod folder>/settings.ini --------------
settings = {}
local function settext(v) if type(v) == "boolean" then return v and "1" or "0" end return tostring(v) end
local function regone(d)
  assert(type(d) == "table" and type(d.key) == "string", "settings.register: every setting needs a key")
  local opts = d.options
  if type(opts) == "table" then opts = table.concat(opts, ",") end
  local ok, e = game._setReg(d.key, d.label or d.key, d.type or "toggle", d.default == nil and "" or settext(d.default), d.min or 0, d.max or 100,
    d.step or 1, opts or "", d.help or "", d.file or "", d.ini_key or d.iniKey or "")
  if not ok then error("settings.register: " .. tostring(e), 3) end
end
-- settings.register{ key = "speed", label = "Speed", type = "number", min = 1, max = 10, step = 1, default = 5, help = "..." }
-- or a list of them. type: "toggle" (default) "number" "choice" (options = {...}) "key" (default = "F7"). file + ini_key: the mod's own ini.
function settings.register(t)
  assert(type(t) == "table", "settings.register{ {key = ..., type = ...}, ... }")
  if t.key ~= nil then regone(t) else for _, d in ipairs(t) do regone(d) end end
end
function settings.get(key) return game._setGet(key) end -- a boolean, a number, or the choice / key name; nil for an unknown key
function settings.set(key, value) return game._setSet(key, settext(value)) end -- true, or nil and why; fires on_setting_changed
-- events.on("on_setting_changed", function(key, value) ... end): the player changed a setting (or settings.set did)

-- pad (0.3): the first controller, "up" "down" "left" "right" "cross" "circle" "square" "triangle" "l1" "r1" "start" "select";
-- 0.9: "l2" "r2" "l3" "r3"
pad = {}
function pad.down(name) return game._padDown(name) end
function pad.device() return game._padDevice() end -- 0.7: "keyboard", "pad" or "touch": what the player uses now
function pad.label(name) return game._padLabel(name) end -- 0.7: what the button is called on the pad in use: "L1", "LB"; "chord": see pad.chord
-- 0.7: Select (or the button the player chose for the menu chord) held, and "up" "down" "left" "right" on the D-pad. While a script asks every
-- frame, the game does not get the D-pad with Select, so nothing else happens
function pad.chord(name) return game._padChord(name) end

-- helpers ------------------------------------------------------------------------------------------------------------
function game.asfloat(i) return (string.unpack("<f", string.pack("<i4", i))) end
local function int(v) return math.tointeger(v) or math.floor(v) end

-- streaming ----------------------------------------------------------------------------------------------------------
streaming = {}
function streaming.load(model)
  local ok, e = native("REQUEST_MODEL", model)
  if ok == nil then return nil, e end
  for _ = 1, 120 do
    if native("HAS_MODEL_LOADED", model) then return true end
    native("LOAD_ALL_MODELS_NOW")
    if native("HAS_MODEL_LOADED", model) then return true end
    wait(0)
  end
  return nil, "model " .. tostring(model) .. " did not load"
end
function streaming.release(model) return native("MARK_MODEL_AS_NO_LONGER_NEEDED", model) end

-- player -------------------------------------------------------------------------------------------------------------
player = {}
function player.ped() return (native("GET_PLAYER_CHAR", 0)) end
function player.position() return native("GET_CHAR_COORDINATES", player.ped()) end
function player.heading() return (native("GET_CHAR_HEADING", player.ped())) end
function player.setHeading(deg) return native("SET_CHAR_HEADING", player.ped(), deg) end
function player.teleport(x, y, z)
  native("LOAD_SCENE", x, y, z)
  return native("SET_CHAR_COORDINATES", player.ped(), x, y, z)
end
function player.health() return (native("GET_CHAR_HEALTH", player.ped())) end
function player.setHealth(v) return native("SET_CHAR_HEALTH", player.ped(), int(v)) end
function player.addArmour(v) return native("ADD_ARMOUR_TO_CHAR", player.ped(), int(v)) end
function player.money() return (native("GET_SCORE", 0)) end
function player.addMoney(n) return native("ADD_SCORE", 0, int(n)) end
function player.setWanted(n)
  native("CLEAR_WANTED_LEVEL", 0)
  if n and n > 0 then return native("ALTER_WANTED_LEVEL", 0, int(n)) end
  return true
end
function player.onMission() return game._mission() end -- 0.7: a mission or a side job runs
function player.interior() return (native("GET_AREA_VISIBLE")) end -- 0.7: 0 outdoors
function player.setControl(on) return native("SET_PLAYER_CONTROL", 0, on and 1 or 0) end
function player.armour() return (native("GET_CHAR_ARMOUR", player.ped())) end
function player.weapon() return (native("GET_CURRENT_CHAR_WEAPON", player.ped())) end
function player.ammo(weapon) return (native("GET_AMMO_IN_CHAR_WEAPON", player.ped(), int(weapon))) end
function player.wanted() return (native("STORE_WANTED_LEVEL", 0)) end
function player.isPlaying() return (native("IS_PLAYER_PLAYING", 0)) and true or false end
-- 0.5
function player.isInVehicle() return ped.isInVehicle(player.ped()) end
function player.isOnFoot() return not ped.isInVehicle(player.ped()) end
function player.isOnBike() return ped.isOnBike(player.ped()) end
function player.vehicle()
  local p = player.ped()
  if native("IS_CHAR_IN_ANY_CAR", p) then return (native("STORE_CAR_CHAR_IS_IN_NO_SAVE", p)) end
  return nil
end
local WEAPON_MODEL = { [1]=331, [2]=333, [3]=334, [4]=335, [5]=336, [6]=337, [7]=338, [8]=339, [9]=341, [10]=321,
  [11]=322, [12]=323, [14]=325, [15]=326, [16]=342, [17]=343, [18]=344, [22]=346, [23]=347, [24]=348, [25]=349,
  [26]=350, [27]=351, [28]=352, [29]=353, [30]=355, [31]=356, [32]=372, [33]=357, [34]=358, [35]=359, [36]=360,
  [37]=361, [38]=362, [39]=363, [40]=364, [41]=365, [42]=366, [43]=367, [44]=368, [45]=369, [46]=371 }
function player.giveWeapon(weapon, ammo)
  local m = WEAPON_MODEL[weapon]
  if m then
    local ok, e = streaming.load(m)
    if not ok then return nil, e end
  end
  local ok, e = native("GIVE_WEAPON_TO_CHAR", player.ped(), int(weapon), int(ammo or 100))
  if ok == nil then return nil, e end
  native("SET_CURRENT_CHAR_WEAPON", player.ped(), int(weapon))
  if m then streaming.release(m) end
  return true
end

-- world --------------------------------------------------------------------------------------------------------------
world = {}
local OBJ = {}
function world.offsetFromPlayer(dx, dy, dz)
  return native("GET_OFFSET_FROM_CHAR_IN_WORLD_COORDS", player.ped(), dx + 0.0, dy + 0.0, (dz or 0) + 0.0)
end
function world.groundZ(x, y, z) return (native("GET_GROUND_Z_FOR_3D_COORD", x, y, z or 1000.0)) end
-- 0.5: distances in metres (plain maths, no game command)
function world.distance(x1, y1, z1, x2, y2, z2)
  local dx, dy, dz = x2 - x1, y2 - y1, z2 - z1
  return math.sqrt(dx * dx + dy * dy + dz * dz)
end
function world.distance2d(x1, y1, x2, y2) return math.sqrt((x2 - x1) ^ 2 + (y2 - y1) ^ 2) end
function world.spawnVehicle(model, x, y, z, heading)
  if not x then
    x, y, z = world.offsetFromPlayer(0, 6, 0.5)
    if not x then return nil, y end
    heading = heading or player.heading()
  end
  local ok, e = streaming.load(model)
  if not ok then return nil, e end
  local car, e2 = native("CREATE_CAR", model, x, y, z)
  streaming.release(model)
  if not car then return nil, e2 end
  game._track("v", car)
  if heading then native("SET_CAR_HEADING", car, heading) end
  return car
end
function world.spawnPed(model, pedType, x, y, z)
  if not x then
    x, y, z = world.offsetFromPlayer(0, 3, 0)
    if not x then return nil, y end
  end
  local ok, e = streaming.load(model)
  if not ok then return nil, e end
  local ped, e2 = native("CREATE_CHAR", pedType or 4, model, x, y, z)
  streaming.release(model)
  if not ped then return nil, e2 end
  game._track("c", ped)
  return ped
end
function world.spawnObject(model, x, y, z)
  if not x then
    x, y, z = world.offsetFromPlayer(0, 4, 0.5)
    if not x then return nil, y end
  end
  local ok, e = streaming.load(model)
  if not ok then return nil, e end
  local obj, e2 = native("CREATE_OBJECT", model, x, y, z)
  if not obj then return nil, e2 end
  OBJ[obj] = true
  return obj
end
function world.deleteObject(obj)
  if not OBJ[obj] then return nil, "not an object this script created" end
  OBJ[obj] = nil
  return native("DELETE_OBJECT", obj)
end
function world.deleteVehicle(car) return native("DELETE_CAR", car) end
function world.deletePed(ped) return native("DELETE_CHAR", ped) end
function world.releaseVehicle(car) return native("MARK_CAR_AS_NO_LONGER_NEEDED", car) end
function world.releasePed(ped) return native("MARK_CHAR_AS_NO_LONGER_NEEDED", ped) end
function world.explosion(x, y, z, kind) return native("CREATE_EXPLOSION", x, y, z, int(kind or 0)) end

-- 0.7: a race checkpoint of the game. nx, ny, nz: where the next one is (its arrow points there); without them it is a finish.
-- Only to look at: ask for the distance yourself.
function world.addCheckpoint(x, y, z, radius, nx, ny, nz)
  local h, e = native("CREATE_CHECKPOINT", nx and 0 or 1, x, y, z, nx or x, ny or y, nz or z, (radius or 6) + 0.0)
  if not h then return nil, e end
  game._track("p", h)
  return h
end
function world.removeCheckpoint(h) game._track("p", h, false); return native("DELETE_CHECKPOINT", h) end

-- the map (0.7; map.marker, map.road and map.route are the host's) ----------------------------------------------------
-- a dot on the radar and the map. colour 0xRRGGBB, size 1 to 4 (3)
function map.addBlip(x, y, z, colour, size)
  local h, e = native("ADD_BLIP_FOR_COORD", x, y, z)
  if not h then return nil, e end
  game._track("b", h)
  colour = int(colour or 0xFFFFFF) & 0xFFFFFF
  native("CHANGE_BLIP_COLOUR", h, string.unpack("<i4", string.pack("<I4", colour << 8 | 0xFF)))
  native("CHANGE_BLIP_DISPLAY", h, 2) -- the radar and the map, no marker in the street
  native("CHANGE_BLIP_SCALE", h, int(size or 3))
  return h
end
function map.removeBlip(h) game._track("b", h, false); return native("REMOVE_BLIP", h) end

-- vehicles -----------------------------------------------------------------------------------------------------------
vehicle = {}
function vehicle.position(car) return native("GET_CAR_COORDINATES", car) end
function vehicle.setPosition(car, x, y, z) return native("SET_CAR_COORDINATES", car, x, y, z) end
function vehicle.heading(car) return (native("GET_CAR_HEADING", car)) end
function vehicle.setHeading(car, deg) return native("SET_CAR_HEADING", car, deg) end
function vehicle.speed(car) return (native("GET_CAR_SPEED", car)) end
function vehicle.setColours(car, a, b) return native("CHANGE_CAR_COLOUR", car, int(a), int(b or a)) end
function vehicle.enter(car) return native("WARP_CHAR_INTO_CAR", player.ped(), car) end
function vehicle.health(car) return (native("GET_CAR_HEALTH", car)) end
function vehicle.setHealth(car, v) return native("SET_CAR_HEALTH", car, int(v)) end
function vehicle.repair(car) return native("FIX_CAR", car) end -- 0.7: as new
function vehicle.freeze(car, on) return native("FREEZE_CAR_POSITION", car, on and 1 or 0) end -- 0.7: held where it is / let go
-- 0.9: both are the game's own commands; it may switch them again itself (somebody gets in or out). An engine that is broken stays off
function vehicle.setEngine(car, on) return native("SET_CAR_ENGINE_ON", car, on and 1 or 0) end
function vehicle.setSiren(car, on) return native("SWITCH_CAR_SIREN", car, on and 1 or 0) end
function vehicle.model(car) return (native("GET_CAR_MODEL", car)) end
function vehicle.isDead(car) return (native("IS_CAR_DEAD", car)) end
function vehicle.playerIsIn(car) local p = player.vehicle(); return p ~= nil and p == car end
-- 0.5: queries (true / false; nil and a message for a stale handle)
local function cond(name, h) local r, e = native(name, h); if r == nil then return nil, e end return r and true or false end
function vehicle.isInAir(car) return cond("IS_CAR_IN_AIR_PROPER", car) end -- all four wheels off the ground
function vehicle.isStopped(car) return cond("IS_CAR_STOPPED", car) end
function vehicle.distanceTo(car, x, y, z)
  local cx, cy, cz = native("GET_CAR_COORDINATES", car)
  if not cx then return nil, cy end
  return world.distance(cx, cy, cz, x, y, z)
end

-- peds (any ped handle: the player's, one from world.spawnPed ...) ----------------------------------------------------
ped = {}
function ped.position(p) return native("GET_CHAR_COORDINATES", p) end
function ped.setPosition(p, x, y, z) return native("SET_CHAR_COORDINATES", p, x, y, z) end
function ped.heading(p) return (native("GET_CHAR_HEADING", p)) end
function ped.health(p) return (native("GET_CHAR_HEALTH", p)) end
function ped.setHealth(p, v) return native("SET_CHAR_HEALTH", p, int(v)) end
function ped.armour(p) return (native("GET_CHAR_ARMOUR", p)) end
function ped.weapon(p) return (native("GET_CURRENT_CHAR_WEAPON", p)) end
function ped.ammo(p, weapon) return (native("GET_AMMO_IN_CHAR_WEAPON", p, int(weapon))) end
function ped.isDead(p) return (native("IS_CHAR_DEAD", p)) end
-- 0.5
function ped.isInVehicle(p) return cond("IS_CHAR_IN_ANY_CAR", p) end
function ped.vehicle(p) if native("IS_CHAR_IN_ANY_CAR", p) then return (native("STORE_CAR_CHAR_IS_IN_NO_SAVE", p)) end return nil end
function ped.isOnBike(p) return cond("IS_CHAR_ON_ANY_BIKE", p) end
function ped.distanceTo(p, x, y, z)
  local px, py, pz = native("GET_CHAR_COORDINATES", p)
  if not px then return nil, py end
  return world.distance(px, py, pz, x, y, z)
end

-- clock, weather, hud ------------------------------------------------------------------------------------------------
clock = {}
function clock.get() return native("GET_TIME_OF_DAY") end
function clock.set(h, m) return native("SET_TIME_OF_DAY", int(h), int(m or 0)) end
function clock.setScale(f) return native("SET_TIME_SCALE", f + 0.0) end -- 0.3: game speed, 1.0 normal, 0.2 slow motion
weather = {}
function weather.set(id) return native("SET_WEATHER", int(id)) end
function weather.get() return game._weather() end -- 0.3
hud = {}
hud.toast = game._toast
hud.width, hud.height = 640, 448 -- 0.3: the drawing space of hud.text / hud.rect
-- free text (0.3): a label that is a game text key (up to 8 of A-Z 0-9 _) goes to the game's own text as before, any other
-- string is drawn by the host. hud.say always draws free text.
local function isKey(s) return type(s) == "string" and #s >= 1 and #s <= 8 and not s:find("[^A-Z0-9_]") end
local KIND = { print = 0, big = 1, help = 2 }
function hud.say(text, ms, kind)
  local k = KIND[kind or "print"]
  assert(k, "hud.say: kind is 'print', 'big' or 'help'")
  game._say(k, tostring(text), int(ms or (k == 2 and 7000 or 3000)))
  return true
end
function hud.print(label, ms)
  if isKey(label) then return native("PRINT_NOW", label, int(ms or 3000), 1) end
  return hud.say(label, ms, "print")
end
function hud.big(label, ms, style)
  if isKey(label) then return native("PRINT_BIG", label, int(ms or 3000), int(style or 1)) end
  return hud.say(label, ms, "big")
end
function hud.help(label, ms)
  if isKey(label) then return native("PRINT_HELP", label) end
  return hud.say(label, ms, "help")
end
function hud.clear() game._say(0, "", 0) end -- the free-text messages of this mod
-- drawing (0.3): call from a "frame" handler that does not wait; what is not drawn again in the next frame disappears.
-- x, y, w, h and size are in a 640 x 448 space, the console's picture, placed like the game's HUD (display.hud).
local ALIGN, ANCHOR = { left = 0, center = 1, centre = 1, right = 2 }, { center = 0, centre = 0, left = 1, right = 2 }
local function rgba(c)
  if c == nil then return 0xFFFFFFFF end
  if type(c) == "number" then return ((int(c) & 0xFFFFFF) << 8) | 0xFF end
  assert(type(c) == "table", "colour: 0xRRGGBB or {r, g, b [, a]} (0..255)")
  local function b(v, d) v = v or d; return math.max(0, math.min(255, int(v))) end
  return (b(c[1] or c.r, 255) << 24) | (b(c[2] or c.g, 255) << 16) | (b(c[3] or c.b, 255) << 8) | b(c[4] or c.a, 255)
end
local function place(o, shadow)
  o = o or {}
  local al, an = ALIGN[o.align or "left"], ANCHOR[o.anchor or "center"]
  assert(al and an, "align / anchor: 'left', 'center' or 'right'")
  return al | (an << 2) | ((o.shadow == nil and shadow or o.shadow) and 16 or 0)
end
-- hud.text(x, y, text [, size [, colour [, opts]]]): size 18 by default; opts: align = "left" | "center" | "right" (about x),
-- anchor = "left" | "center" | "right" (which screen edge x counts from in the Screen edges layout), wrap = width, shadow = false
function hud.text(x, y, text, size, colour, opts)
  return game._hud(0, x, y, (opts and opts.wrap) or 0, 0, size or 18, 0, rgba(colour), place(opts, true), tostring(text))
end
-- hud.textSize(text [, size [, wrap]]) (0.9): how wide and how high hud.text draws it on this screen. Nothing has to be drawn for it
function hud.textSize(text, size, wrap) return game._textSize(tostring(text), size or 18, wrap or 0) end
-- hud.rect(x, y, w, h [, colour [, opts]]): filled; opts: outline = thickness (an outline only), round = corner radius, anchor
function hud.rect(x, y, w, h, colour, opts)
  return game._hud(1, x, y, w, h, (opts and opts.outline) or 0, (opts and opts.round) or 0, rgba(colour), place(opts, false), nil)
end
-- hud.tint(colour) (0.7): a colour over the whole picture of the game, wherever that is on the screen: been hit, a fade. {r, g, b, a}: a lets it through
local WHOLE = 32
function hud.tint(colour) return game._hud(1, 0, 0, hud.width, hud.height, 0, 0, rgba(colour), WHOLE, nil) end
-- hud.mark(x, y, z, text [, colour [, opts]]) (0.8): a sign at a place in the world, in every frame as the rest: a small triangle that points down at it, or
-- opts.flag = true: a flag, with the text and the distance below. It shows through walls, and not when the place is behind the camera
function hud.mark(x, y, z, text, colour, opts) return game._sign(x, y, z, tostring(text or ""), rgba(colour), opts and opts.flag and 1 or 0) end
-- hud.map(x, y, w, h, points [, opts]) (0.7): a small map with north up: the streets in grey and over them the way through `points`, a list of
-- { x =, y = } such as map.route gives; green: the start, red: the end. opts: colour, round, anchor
function hud.map(x, y, w, h, points, opts)
  return game._map(x, y, w, h, (opts and opts.round) or 6, rgba(opts and opts.colour or 0xFFC040), place(opts, false), points)
end
-- buttons (0.7), for fingers; a mouse that is free works too. Call it in every frame, as hud.rect. on_tap runs when it is tapped. opts: id (when two have
-- the same text), size, colour, fill, line = colour of the edge (false: none), align = "left", anchor, round
local tapped, hooked = {}, false
local function tapPlace(id, x, y, w, h, round, flags, fn) -- where a tap runs fn: nothing to see
  game._hud(2, x, y, w, h, 0, round, 0, flags, id)
  tapped[id] = fn
  if not hooked then
    hooked = true
    events.on("hud_button", function(which) local f = tapped[which] if f then f() end end)
  end
end
function hud.button(x, y, w, h, label, on_tap, opts)
  opts = opts or {}
  if opts.unseen then label, opts = "", { id = opts.id, anchor = opts.anchor, fill = { 0, 0, 0, 0 }, line = false, round = 0 } end -- only its place
  local size, round, id = opts.size or 18, opts.round or 8, tostring(opts.id or label)
  hud.rect(x, y, w, h, opts.fill or { 18, 14, 22, 225 }, { round = round, anchor = opts.anchor })
  if opts.line ~= false then hud.rect(x, y, w, h, opts.line or 0xFF8A2A, { round = round, outline = 1.5, anchor = opts.anchor }) end
  local left = opts.align == "left"
  hud.text(left and x + 12 or x + w / 2, y + (h - size) / 2, label, size, opts.colour, { align = left and "left" or "center", anchor = opts.anchor, shadow = opts.shadow })
  tapPlace(id, x, y, w, h, round, place(opts, false) & ~3, on_tap)
end
-- a tap anywhere on the picture (0.7), in every frame as hud.button; what is drawn after it goes first
function hud.tapAnywhere(on_tap, id) tapPlace(tostring(id or "anywhere"), 0, 0, hud.width, hud.height, 0, WHOLE, on_tap) end
-- how tall and wide a button must be for a finger (9 mm on this screen), and where the row of small touch buttons at the top ends; 0, 0 on a
-- computer without a touch screen; below 0 on a screen that is higher than the HUD's picture. Text on a phone is readable from a quarter of the first
function hud.finger() return game._finger() end
function hud.covered(x, y, w, h, anchor) return game._covered(x, y, w, h, ANCHOR[anchor or "center"]) end -- does a touch control lie there
-- derived events: one background thread looks at the player every 100 ms while a handler for one of them exists ---------
local watching = false
function startWatcher()
  if watching then return end
  watching = true
  thread(function()
    local veh, weapon, wanted, money, dead
    while true do
      local has = function(n) return EV[n] and #EV[n] > 0 end
      if player.ped() and player.isPlaying() then
        local v = player.vehicle()
        if v ~= veh then
          if veh and has("vehicle_exit") then _dispatch("vehicle_exit", veh) end
          if v and has("vehicle_enter") then _dispatch("vehicle_enter", v) end
          veh = v
        end
        local w = player.weapon()
        if w and w ~= weapon then
          if weapon and has("weapon_change") then _dispatch("weapon_change", w, weapon) end
          weapon = w
        end
        local wl = player.wanted()
        if wl and wl ~= wanted then
          if wanted and has("wanted_change") then _dispatch("wanted_change", wl, wanted) end
          wanted = wl
        end
        local m = player.money()
        if m and m ~= money then
          if money and has("money_change") then _dispatch("money_change", m, m - money) end
          money = m
        end
        local d = player.health() == 0
        if d and not dead and has("player_died") then _dispatch("player_died") end
        dead = d
      end
      wait(100)
    end
  end)
end

-- timers (0.5): one frame handler runs what is due; each callback is a thread of its own (it may wait) --------------------
timer = {}
local timers, timerId, timerHooked = {}, 0, false
local MAX_TIMERS = 64
function timer._step(now) -- the tests call it directly
  local due = {}
  for id, t in pairs(timers) do if now >= t.due then due[#due + 1] = id end end
  table.sort(due)
  for _, id in ipairs(due) do
    local t = timers[id]
    if t then -- (a callback that ran before may have cancelled it)
      if t.every then
        t.due = t.due + t.every
        if t.due <= now then t.due = now + t.every end -- far behind (a pause): no burst of catch-up calls
      else
        timers[id] = nil
      end
      thread(t.fn, table.unpack(t.args, 1, t.args.n))
    end
  end
end
local function addTimer(ms, every, fn, ...)
  assert(type(ms) == "number" and ms >= 0 and type(fn) == "function", "timer.after / every(ms, function, ...)")
  local n = 0
  for _ in pairs(timers) do n = n + 1 end
  if n >= MAX_TIMERS then return nil, "too many timers (" .. MAX_TIMERS .. ")" end
  timerId = timerId + 1
  timers[timerId] = { due = game.ms() + ms, every = every and math.max(ms, 16) or nil, fn = fn, args = table.pack(...) }
  if not timerHooked then
    timerHooked = true
    events.on("frame", function() timer._step(game.ms()) end)
  end
  return timerId
end
-- timer.after(ms, fn, ...): call fn(...) once, ms later. Returns an id. timer.every(ms, fn, ...): again and again.
function timer.after(ms, fn, ...) return addTimer(ms, false, fn, ...) end
function timer.every(ms, fn, ...) return addTimer(ms, true, fn, ...) end
function timer.cancel(id) local had = timers[id] ~= nil; timers[id] = nil; return had end

-- multiplayer (0.6): who plays along, and messages between the same mod on every computer ------------------------------
multiplayer = {}
function multiplayer.active() return game._mpId() ~= nil end
function multiplayer.id() return game._mpId() end -- this player's number, 1..8 (nil: not connected)
function multiplayer.isHost() return game._mpId() == 1 end
function multiplayer.player(n) return game._mpPlayer(n) end -- a table (docs/MODS.md), nil for nobody
function multiplayer.players()
  local l = {}
  for n = 1, 8 do l[#l + 1] = game._mpPlayer(n) end
  return l
end
function multiplayer.ped(n) local p = game._mpPlayer(n); return p and p.ped end
function multiplayer.vehicle(n) local p = game._mpPlayer(n); return p and p.vehicle end
-- 0.7: a ghost drives on, but the others do not see it, and nothing between this player and them touches or hurts, until it is taken back, the script ends or the connection
-- does. Meanwhile the button that gets in and out of cars does nothing in the game.
function multiplayer.ghost(on) return game._mpGhost(on and true or false) end
-- 0.7: no traffic, no parked cars and no people on the streets of this game, until it is taken back, the script or the connection ends. Then the game fills
-- them again as it always does.
function multiplayer.emptyStreets(on) return game._mpStreets(on and true or false) end
-- 0.7: the view goes to player n; multiplayer.watch() brings it back. The others do not see a watcher, whose car comes back where it was.
function multiplayer.watch(n) return game._mpWatch(n) end
function multiplayer.watching() return game._mpWatching() end -- who is watched; 0: on the way back; nil: nobody
-- whether the button that gets in and out of cars is held (a ghost's is free for the script), and its key on the keyboard
function multiplayer.getOut() return game._mpGetOut() end
-- 0.7: a fight with these players (a list of numbers, also an empty one): they and this player can hurt each other whatever the host's rule says, and nothing else hurts this
-- player. The trainer, the cheats and saving are off. Without a list it ends, and health and armour are as before. Also when the script ends or another game is loaded.
-- `protected`: those of them who cannot be hurt for a moment (a shield at the name; nothing this player does touches them)
local function playerBits(list)
  local mask = 0
  for _, n in ipairs(list) do
    assert(math.type(n) == "integer" and n >= 1 and n <= 8, "multiplayer.fight({ players }, { players })")
    mask = mask | 1 << (n - 1)
  end
  return mask
end
function multiplayer.fight(list, protected)
  if not list then return game._mpFight() end
  return game._mpFight(playerBits(list), playerBits(protected or {}))
end
function multiplayer.fighting() return game._mpFighting() end
-- who has beaten this player in the fight, 0: not known, nil: still up. Fallen, they lie there (nobody dies, there is no hospital) until multiplayer.revive
function multiplayer.fallen() return game._mpFallen() end
-- up again with 100 health; for the first `safe` ms nobody can hurt them
function multiplayer.revive(safe) return game._mpRevive(safe or 0) end
-- how many ms of that are left; 0 as soon as they shoot, throw or hit somebody themselves
function multiplayer.protected() return game._mpProtected() end
-- 0.8: one game at a time. A script whose game begins (an invitation counts) takes the place: true, or nil and the name of the mod whose game goes on. It gives it
-- back with done(), and when the script ends. current(): the name of the mod that has it, nil: nobody
function multiplayer.begin() return game._mpBegin() end
function multiplayer.done() return game._mpDone() end
function multiplayer.current() return game._mpCurrent() end
-- 0.8: the colour of player n's name and dot, on this screen only (0xRRGGBB): a team's. Without a colour it is the player's own again; also when the script ends
function multiplayer.setColour(n, colour)
  assert(math.type(n) == "integer" and n >= 1 and n <= 8, "multiplayer.setColour(player [, 0xRRGGBB])")
  return game._mpColour(n, colour and int(colour) & 0xFFFFFF or -1)
end
function multiplayer.key(what) return game._mpKey(what) end -- 0.8: the keys of the races, for every game: "menu", "yes", "no"
local mpHandlers = {}
-- host side: a message arrived; a handler gets who sent it, then the numbers
function _mpNews(id, from, ...)
  for _, fn in ipairs({table.unpack(mpHandlers[id] or {})}) do thread(fn, from, ...) end
end
-- mods with the same channel name hear each other
function multiplayer.channel(name)
  assert(type(name) == "string" and name ~= "", "multiplayer.channel(name)")
  local ch = {}
  local function id(ev)
    assert(type(ev) == "string" and ev ~= "", "multiplayer: the event needs a name")
    return game._mpEventId(name, ev)
  end
  function ch.send(ev, ...) return game._mpSend(0, id(ev), ...) end
  function ch.sendTo(n, ev, ...)
    assert(math.type(n) == "integer" and n >= 1 and n <= 8, "multiplayer.sendTo(player, name, ...)")
    return game._mpSend(n, id(ev), ...)
  end
  function ch.on(ev, fn)
    assert(type(fn) == "function", "multiplayer.on(name, function)")
    local key = id(ev)
    local l = mpHandlers[key] or {}
    mpHandlers[key] = l
    l[#l + 1] = fn
    return function() for i = #l, 1, -1 do if l[i] == fn then table.remove(l, i) end end end
  end
  return ch
end
do -- the mod's own channel
  local own = multiplayer.channel(mod and mod.name or "mod")
  multiplayer.send, multiplayer.sendTo, multiplayer.on = own.send, own.sendTo, own.on
end

-- camera (0.3) -------------------------------------------------------------------------------------------------------
camera = {}
-- a fixed camera at x, y, z looking at lx, ly, lz (until camera.restore())
function camera.setFixed(x, y, z, lx, ly, lz)
  local ok, e = native("SET_FIXED_CAMERA_POSITION", x + 0.0, y + 0.0, z + 0.0, 0.0, 0.0, 0.0)
  if ok == nil then return nil, e end
  return native("POINT_CAMERA_AT_POINT", lx + 0.0, ly + 0.0, lz + 0.0, 2)
end
-- turn the camera to a point (smooth = true: move there instead of cutting)
function camera.pointAt(x, y, z, smooth) return native("POINT_CAMERA_AT_POINT", x + 0.0, y + 0.0, z + 0.0, smooth and 1 or 2) end
-- give the camera back to the game (smooth = true: blend, else cut)
function camera.restore(smooth)
  native(smooth and "RESTORE_CAMERA" or "RESTORE_CAMERA_JUMPCUT")
  return native("SET_CAMERA_BEHIND_PLAYER")
end

-- vehicle extras (0.3)
function vehicle.colours(car) return game._vehColours(car) end

-- ui.menu (0.3): a list menu on the HUD -----------------------------------------------------------------------------
-- ui.menu(title, items, on_select [, opts]) opens it; returns { close = fn, index = n }. items: strings (or tables with
-- .text, and .value: shown on the right). Up / Down (Keypad 8 / 2, the D-pad) move, Enter (Keypad Enter, Cross) picks, Backspace (Circle) cancels. on_select(i,
-- item) runs when picked and the menu closes unless it returns true. opts: on_cancel = fn, x, y, width, rows (10), size
-- (18), lock = false (do not freeze the player while it is open), on_draw = fn(index, x, y, w, h): draw something for the row that is chosen, in the free
-- place beside the menu (below it with touch controls); called in every frame. One menu per mod: opening another closes the first.
-- Escape, Tab and F-keys are left to the port.
ui = {}
local menu, menuHooked
local NAV = { up = { "Up", "Keypad 8" }, down = { "Down", "Keypad 2" }, pick = { "Enter", "Keypad Enter" }, back = { "Backspace" } }
local PAD = { up = "up", down = "down", pick = "cross", back = "circle" }
local function navDown(act)
  for _, k in ipairs(NAV[act]) do if keys.down(k) then return true end end
  return pad.down(PAD[act])
end
local function menuClose(m, cancelled)
  if menu ~= m then return end
  menu = nil
  if m.lock then game._lock(false); player.setControl(true) end
  if cancelled and m.on_cancel then m.on_cancel() end
end
local function menuPick(m)
  if menu ~= m or #m.items == 0 then return end
  local keep = m.on_select and m.on_select(m.index, m.items[m.index])
  if not keep then menuClose(m, false) end
end
local function letters(s) return utf8.len(s) or #s end -- of a text, for its width
local function labelOf(it) return type(it) == "table" and (it.text or tostring(it[1])) or tostring(it) end
-- The look is the one of the game's own menus (F2, F5): its panel, title and chosen row are drawn by them (kinds 4 to 6 of game._hud).
local TEXT, DIM, VALUE, CONTROL, LINE = 0xF7F2EC, 0xB0A69F, 0xFF8A2A, 0x2A2231, 0x4A3E52
local function panel(x, y, w, h, head, anchor) game._hud(4, x, y, w, h, head, 0, 0xFFFFFFFF, ANCHOR[anchor] << 2, nil) end
local function chosen(x, y, w, h, anchor) game._hud(5, x, y, w, h, 0, 0, 0xFFFFFFFF, ANCHOR[anchor] << 2, nil) end
local function heading(x, y, room, size, text, anchor) game._hud(6, x, y, room, 0, size, 0, 0xFFFFFFFF, ANCHOR[anchor] << 2, text) end
local function control(id, x, y, w, h, text, size, fn, colour) hud.button(x, y, w, h, text, fn, { id = id, size = size, round = 5, fill = CONTROL, line = LINE, colour = colour or VALUE, shadow = false }) end
-- for fingers: in the middle; "<" goes back, the X closes, arrows when there are too many rows. A row with `look` is only chosen by a tap:
-- on_draw shows it on the right, and the button below that picks it
local function menuTouch(m, finger, top)
  local n, size, gap = #m.items, math.max(m.size, finger * 0.27), 8
  local side = false
  for _, it in ipairs(m.items) do side = side or type(it) == "table" and it.look end
  local w = side and 624 or math.max(m.width, math.min(460, m.width * size / m.size))
  local x, y, head, row = 320 - w / 2, top ~= 0 and top + 4 or 16, finger * 0.8, finger * 0.8
  local long = side and 320 or w - 2 * gap
  local room = math.max(1, math.floor((444 - y - head - 2 * gap) / row))
  if n > room then room = math.max(1, room - 1) end
  local shown = math.min(room, n)
  if m.index < m.first then m.first = m.index elseif m.index >= m.first + room then m.first = m.index - room + 1 end
  local h = head + 2 * gap + row * (shown + (n > room and 1 or 0))
  if side then h = math.max(h, math.min(444 - y, head + 2 * gap + 190 + row)) end
  panel(x, y, w, h, head, "center")
  local from = x + gap + 4
  if m.parent then
    control(m.title .. " back", x + 4, y + 4, finger, head - 8, "<", size, function() menuClose(m, true) end)
    from = x + finger + gap + 4
  end
  heading(from, y + (head - size) / 2, x + w - finger - gap - from, size, m.title, "center")
  control(m.title .. " close", x + w - finger - 4, y + 4, finger, head - 8, "X", size, function() menuClose(m, not m.parent) end)
  local ly = y + head + gap
  for i = m.first, m.first + shown - 1 do
    local it = m.items[i]
    if i == m.index then chosen(x + gap, ly, long, row - 2, "center") end
    hud.text(x + gap + 12, ly + (row - 2 - size) / 2, labelOf(it), size, TEXT, { shadow = false })
    tapPlace(m.title .. " row " .. i, x + gap, ly, long, row - 2, 4, 0, function() m.index = i if not (type(it) == "table" and it.look) then menuPick(m) end end)
    if type(it) == "table" and it.value then hud.text(x + gap + long - 10, ly + (row - 2 - size) / 2, it.value, size, VALUE, { align = "right", shadow = false }) end
    ly = ly + row
  end
  if n > room then
    local function turn(by) m.first = math.max(1, math.min(n - room + 1, m.first + by)) m.index = math.max(m.first, math.min(m.first + room - 1, m.index)) end
    control(m.title .. " up", x + gap, ly + 2, long / 2 - 2, row - 4, game._tr("Up"), size, function() turn(-room) end)
    control(m.title .. " down", x + gap + long / 2 + 2, ly + 2, long / 2 - 2, row - 4, game._tr("Down"), size, function() turn(room) end)
  end
  if side then
    local it = m.items[m.index]
    if not (type(it) == "table" and it.look) then return end
    local sx, sy, sw = x + long + 2 * gap, y + head + gap, w - long - 3 * gap
    if m.on_draw then m.on_draw(m.index, sx, sy, sw, h - head - 3 * gap - row) end
    hud.button(sx, y + h - gap - row, sw, row, m.go, function() menuPick(m) end, { id = m.title .. " go", size = size, round = 5, fill = VALUE, line = false, colour = 0x1E0F04, shadow = false })
  elseif m.on_draw then m.on_draw(m.index, x, y + h + 4, w, 440 - y - h - 4) end
end
local function menuDraw(m)
  local finger, top = hud.finger()
  local device = pad.device()
  if finger > 0 and device == "touch" then return menuTouch(m, finger, top) end
  local n, rows, size = #m.items, m.rows, math.max(m.size, finger * 0.28) -- (a phone with a controller)
  if m.index < m.first then m.first = m.index end -- the window of rows shown follows the selection
  if m.index >= m.first + rows then m.first = m.index - rows + 1 end
  local first = math.max(1, math.min(m.first, math.max(1, n - rows + 1)))
  m.first = first
  local shown = math.min(rows, n)
  local row, pd, head = size + 9, 12, size + 16
  local h = head + 6 + shown * row + size + 6
  panel(m.x, m.y, m.width, h, head, "left")
  heading(m.x + pd, m.y + (head - size) / 2 - 1, m.width - 2 * pd - (n > shown and 50 or 0), size, m.title, "left")
  local y = m.y + head + 6
  for i = first, first + shown - 1 do
    local it = m.items[i]
    if i == m.index then chosen(m.x + 6, y, m.width - 12, row - 1, "left") end
    hud.text(m.x + pd + 4, y + 4, labelOf(it), size, TEXT, { anchor = "left", shadow = false, wrap = 0 })
    if type(it) == "table" and it.value then hud.text(m.x + m.width - pd - 2, y + 4, it.value, size, VALUE, { anchor = "left", align = "right", shadow = false }) end
    y = y + row
  end
  if n > shown then
    hud.text(m.x + m.width - pd, m.y + (head - size) / 2 + 2, string.format("%d/%d", m.index, n), size - 4, DIM, { anchor = "left", align = "right", shadow = false })
  end
  hud.text(m.x + pd + 4, y + 3, device == "pad" and "D-pad   " .. pad.label("cross") .. ": " .. game._tr("choose") .. "   " .. pad.label("circle") .. ": " .. game._tr("back") or game._tr("Up/Down  Enter  Back"), size - 4, DIM, { anchor = "left", shadow = false })
  if m.on_draw then m.on_draw(m.index, m.x + m.width + 8, m.y, 632 - m.x - m.width - 8, 440 - m.y) end
end
-- one step of the menu for the keys held now (a frame handler calls it; the tests call it directly)
function ui._menuStep(m, held, now)
  for act in pairs(NAV) do
    local was = m.was[act]
    local down = held[act]
    local fire = false
    if down and not was then fire = true; m.rep[act] = now + 380
    elseif down and (act == "up" or act == "down") and now >= m.rep[act] then fire = true; m.rep[act] = now + 90 end
    m.was[act] = down and true or false
    if fire then
      if act == "up" then m.index = m.index - 1; if m.index < 1 then m.index = #m.items end
      elseif act == "down" then m.index = m.index + 1; if m.index > #m.items then m.index = 1 end
      elseif act == "pick" then
        return menuPick(m)
      elseif act == "back" then menuClose(m, true); return end
    end
  end
end
function ui.menu(title, items, on_select, opts)
  assert(type(items) == "table", "ui.menu(title, items, on_select [, opts])")
  opts = opts or {}
  if menu then menuClose(menu, false) end
  local size = opts.size or 18
  local widest = letters(tostring(title)) + 4
  for _, it in ipairs(items) do widest = math.max(widest, letters(labelOf(it)) + (type(it) == "table" and it.value and letters(it.value) + 3 or 0)) end
  local m = { title = tostring(title), items = items, on_select = on_select, on_cancel = opts.on_cancel, on_draw = opts.on_draw, index = 1, first = 1, parent = opts.parent, go = opts.go or game._tr("Start"),
    x = opts.x or 40, y = opts.y or 90, size = size, rows = math.max(1, opts.rows or 10), lock = opts.lock ~= false,
    width = opts.width or math.max(220, math.min(520, widest * size * 0.55 + 36)), was = {}, rep = {}, armed = true }
  m.close = function() menuClose(m, false) end
  for act in pairs(NAV) do if act ~= "pick" and navDown(act) then m.was[act], m.rep[act] = true, math.huge end end -- still held from opening it
  menu = m
  if m.lock then game._lock(true); player.setControl(false) end
  if not menuHooked then
    menuHooked = true
    events.on("frame", function()
      local cur = menu
      if not cur then return end
      local held = {}
      for act in pairs(NAV) do held[act] = navDown(act) end
      if cur.armed then -- a pick key still held from opening it does not count
        if not held.pick then cur.armed = false end
        held.pick = false
      end
      ui._menuStep(cur, held, game.ms())
      if menu == cur then menuDraw(cur) end
    end)
  end
  return m
end
function ui.isOpen() return menu ~= nil end
)LUA"

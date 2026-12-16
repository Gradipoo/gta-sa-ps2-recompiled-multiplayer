-- multiplayer-race: street races for one to four players. README.md says how to play and which file does what.
if game.api < "0.7" then hud.toast("multiplayer-race needs a newer version of the game") return end

local track, ready, store = require("track"), require("tracks"), require("store")
local race, stage, screen = require("race"), require("stage"), require("screen")
local editor, menu = require("editor"), require("menu")

local REACH, HOLD = 12, 800 -- metres around a checkpoint that count; ms to hold the key for "back to the last checkpoint"

-- ---- which race ----
local function propose(t, why)
  if not t then return hud.toast("No race: " .. why) end
  why = track.wrong(t) or stage.busy()
  if why then return hud.toast("No race: " .. why) end
  race.propose(t)
end

local go = {}
function go.marker()
  local mx, my = map.marker()
  if not mx then return hud.help("First put a marker on the map: pause the game, open the map, and choose the target.") end
  local x, y, z = player.position()
  local road, why = map.route(x, y, z, mx, my)
  if not road then return propose(nil, why) end
  local t
  t, why = track.from_road(road)
  if t then t.code = race.TO_MARKER end
  propose(t, why)
end
function go.ready(n)
  local via, road, why = ready[n], {}, nil
  for i = 2, #via do
    local a, b, part = via[i - 1], via[i], nil
    part, why = map.route(a[1], a[2], nil, b[1], b[2])
    if not part then return propose(nil, why) end
    table.move(part, i == 2 and 1 or 2, #part, #road + 1, road)
  end
  local t
  t, why = track.from_road(road, via.closed)
  if t then t.code, t.laps = n, via.closed and settings.get("laps") or 1 end
  propose(t, why)
end
function go.own(t)
  t.code, t.laps = race.OWN + t.number, t.closed and settings.get("laps") or 1
  propose(t)
end

local function title() -- of the race this player is in
  local code, owner = race.track.code, race.owner
  if code == race.TO_MARKER then return "Race to the map marker" end
  if ready[code] then return ready[code].name end
  if code <= race.OWN then return "A new track" end
  if owner == (multiplayer.id() or 1) then return race.track.name or "My track " .. code - race.OWN end
  return race.name(owner) .. "'s track " .. code - race.OWN
end

-- ---- back to the last checkpoint ----
local moving = false -- a thread is putting the car somewhere
local function back()
  if moving or race.phase ~= "racing" then return end
  moving = true
  local t, n, id = race.track, race.people[multiplayer.id() or 1].passed, race.id
  local at, next_ = track.point(t, n) or t.start, track.point(t, n + 1)
  stage.place(at.x, at.y, at.z, at.h or track.heading(at, next_))
  moving = false
  if race.id ~= id then stage.let_go() end
end
go.back = back

-- ---- the player's buttons: three keys, or Select and the D-pad, or a tap ----
local held = {} -- since when a button is down
local function press(what)
  if ui.isOpen() then return end
  local phase = race.phase
  if what == "menu" then
    if mod.close and not multiplayer.active() and phase == "finished" then return end -- (see mod.close below)
    if phase == "asked" then return hud.toast("Answer the invitation first") end
    if phase ~= "placing" and phase ~= "ready" and phase ~= "countdown" then menu.main(go) end
  elseif phase == "asked" then
    local why = what == "yes" and stage.busy()
    if why then return hud.toast("You cannot join: " .. why) end
    if what == "yes" and editor.on then return hud.toast("Save your track first: " .. screen.press("menu", "Save")) end
    race.answer(what == "yes")
  elseif phase == "asking" then
    if what == "yes" then race.start_now() else race.cancel() end
  elseif phase == "joined" then
    if what == "no" then race.give_up() end
  elseif phase == "finished" then
    if what == "no" then race.leave() end
  elseif phase == "free" and editor.on then
    if what == "yes" then editor.add() else editor.undo() end
  end
end
local KEYS = { "menu", "yes", "no" }
events.on("key", function(k)
  for _, what in ipairs(KEYS) do
    if string.lower(settings.get(what)) == string.lower(k) then return press(what) end
  end
end)
for _, what in ipairs(KEYS) do screen.tap[what] = function() press(what) end end
screen.tap.back = function() back() end
events.on("race_menu", function() press("menu") end) -- F2 > Multiplayer > Race each other
local PAD = { menu = "up", yes = "right", no = "left" } -- with Select held (pad.chord): those do nothing else in the game
local function buttons(now)
  for _, what in ipairs(KEYS) do
    local key, by_pad = settings.get(what), pad.chord(PAD[what])
    if by_pad and not held[what] then thread(press, what) end
    held[what] = (by_pad or key ~= "" and keys.down(key)) and (held[what] or now) or nil
  end
end

-- ---- what each phase does ----
local best, over            -- the line about a best time; when the list of results goes away
local before, shown         -- the phase a moment ago; the checkpoint that is drawn
local dead, slow = false, nil -- the player died in the race; since when the car does not move

local enter = {}
function enter.placing()
  menu.close()
  editor.close()
  stage.forget_car()
  best, over, shown, dead, slow = nil, nil, nil, false, nil
  local id = race.id
  moving = true
  thread(function()
    local all = 0
    for _ in pairs(race.people) do all = all + 1 end
    local x, y, z, h = track.grid(race.track, race.people[multiplayer.id() or 1].slot, all)
    local ready_made = ready[race.track.code]
    local why = stage.busy() -- since the answer they may have died, or gone in somewhere
    if why then hud.toast("You cannot race: " .. why) end
    local ok = not why and stage.place(x, y, z, h, true, ready_made and ready_made.car)
    moving = false
    if race.id ~= id then stage.let_go() elseif ok then race.in_place() else race.give_up() end
  end)
end
function enter.countdown() player.setControl(false) end
function enter.racing()
  stage.let_go()
  stage.sound(stage.GO)
end
function enter.finished()
  stage.hide()
  local p = race.people[multiplayer.id() or 1]
  if p and p.time and race.track.code ~= race.TO_MARKER then
    local old = store.best(race.track)
    if store.note(race.track, p.time) then best = "Your best time here" elseif old then best = "Your best time here: " .. track.clock(old) end
  end
  stage.sound(stage.GO)
end
function enter.asked()
  menu.close()
  stage.sound(stage.PASS)
end
function enter.free()
  stage.hide()
  if before == "countdown" or before == "ready" then stage.let_go() end
end

local calm = 0 -- when to look at the stars again
local function no_police(now) -- a race is no crime, and the police would end it. (A part of the map that is still closed gives four stars.)
  if now < calm then return end
  calm = now + 300
  if (player.wanted() or 0) > 0 then player.setWanted(0) end
end

local function drive(now)
  local me = race.people[multiplayer.id() or 1]
  if shown ~= me.passed + 1 then shown = me.passed + 1; stage.show(race.track, shown) end
  if player.onMission() then return race.give_up() end -- (only somebody who drives on after the connection ended can get into one)
  if moving then return end -- (a game command lets other threads run: after one the race may be over)
  if not player.isPlaying() or player.health() == 0 then dead = true return end
  if dead then -- the hospital let the player out again: on with the race
    wait(1500)
    if race.phase ~= "racing" then return end
    dead = false
    return back()
  end
  local x, y, z = player.position()
  local car = player.vehicle()
  local speed = car and not vehicle.isDead(car) and vehicle.speed(car) or 0
  local p = race.phase == "racing" and track.point(race.track, me.passed + 1)
  if not x or not p then return end
  if (x - p.x) ^ 2 + (y - p.y) ^ 2 < REACH ^ 2 and math.abs(z - p.z) < REACH then
    if not race.passed() then stage.sound(stage.PASS) end
    return
  end
  if speed > 2 then slow = nil else slow = slow or now end
  if held.yes and now - held.yes > HOLD and not ui.isOpen() then held.yes = now + 3600000; back() end
end

thread(function() -- the one loop that moves things on
  local ticked
  while true do
    local now = game.ms()
    buttons(now)
    race.tick(now)
    if race.phase ~= before then
      local f = enter[race.phase]
      if f then f() end
      before = race.phase
    end
    if race.phase == "countdown" or race.phase == "racing" then no_police(now) end
    if race.phase == "racing" then drive(now) end
    if race.phase == "countdown" then
      local n = math.ceil((race.goAt - now) / 1000)
      if n ~= ticked and n > 0 then ticked = n; stage.sound(stage.TICK) end
    else
      ticked = nil
    end
    if mod.close and race.phase == "free" and not moving and not multiplayer.active() then -- part of the game: there are no races without the others
      menu.close()
      editor.close()
      return mod.close()
    end
    if race.phase == "finished" and race.over then
      over = over or now + 20000
      if now > over then race.leave() end
    end
    wait(0)
  end
end)

local function where(n) -- for the order on the way
  local p = multiplayer.player(n)
  if p then return p.x, p.y end
end
events.on("frame", function()
  local now, phase = game.ms(), race.phase
  screen.look()
  if phase == "free" then
    if ui.isOpen() then return end
    if editor.on then screen.editing(editor.count()) elseif multiplayer.active() or not mod.close then screen.free() end
  elseif phase == "asked" then screen.asked(race, title(), race.time_left(now))
  elseif phase == "asking" then screen.asking(race, title(), race.time_left(now))
  elseif phase == "joined" then screen.waiting("You are in. The race starts soon ...", { { "no", "Leave" } })
  elseif phase == "placing" or phase == "ready" then screen.waiting("To the start ...")
  elseif phase == "countdown" then screen.count(race.goAt - now)
  elseif phase == "racing" then
    local ms = now - race.goAt
    if ms < 1000 then screen.count(-ms) end
    screen.racing(race, race.standing(where), ms, race.last_call(now), ms < 8000 and ms > 1000 or slow and now - slow > 3000)
  elseif not ui.isOpen() then
    screen.results(race, title(), race.standing(where), best, race.over)
  end
end)

-- ---- people come and go ----
local own = multiplayer.id()
local function tell() timer.after(4000, function() if multiplayer.active() and race.phase == "free" then hud.toast((screen.press("menu", "Race"):gsub("^%l", string.upper)) .. " for races") end end) end
events.on("multiplayer_started", function(n) race.connected(n); own = n; race.hello(); tell() end)
events.on("multiplayer_ended", function() race.disconnected(own or 1); own = nil end)
events.on("player_joined", function() race.hello() end)
events.on("player_left", function(n) race.left(n) end)
race.hello()
if multiplayer.active() then tell() end

-- multiplayer-race: street races for one to eight players. README.md says how to play and which file does what.
if game.api < "0.8" then hud.toast("multiplayer-race needs a newer version of the game") return end

local track, ready, store = require("track"), require("tracks"), require("store")
local race, cars, stage, screen = require("race"), require("cars"), require("stage"), require("screen")
local editor, menu, watch, words = require("editor"), require("menu"), require("watch"), require("words")
local fights = require("fights")
local T, K = words.text, words.key

local REACH, HOLD = 12, 800 -- metres around a checkpoint that count; ms to hold the key for "back to the last checkpoint"

-- One game at a time: another mode may be the one that goes on (docs/MULTIPLAYER_MODES.md). This one holds the place while a race or a fight is asked
-- for, runs, or the player is not yet back; a list of results is no reason.
local function other() local n = multiplayer.current() return n ~= nil and n ~= mod.name end
race.elsewhere = function() return other() or fights.taken() end
fights.other = other

-- ---- which race ----
local function propose(t, why)
  if fights.taken() then return end
  if other() then return hud.toast(T("No race: %s", T"not now")) end
  if not t then return hud.toast(T("No race: %s", T(why))) end
  why = track.wrong(t) or stage.busy()
  if why then return hud.toast(T("No race: %s", T(why))) end
  race.propose(t)
end

local WHY = { K"no road leads there", K"no streets are known" } -- what map.route answers
local go = {}
function go.marker()
  local mx, my = map.marker()
  if not mx then return hud.help(T"First put a marker on the map: pause the game, open the map, and choose the target.") end
  local x, y, z = player.position()
  local road, why = map.route(x, y, z, mx, my)
  if not road then return propose(nil, why) end
  local t
  t, why = track.from_road(road)
  if t then t.code = race.TO_MARKER end
  propose(t, why)
end
local roads = {} -- of the ready-made tracks, once asked for
function go.road(n)
  local via, road = ready[n], {}
  for i = 2, roads[n] and 0 or #via do
    local a, b = via[i - 1], via[i]
    local part, why = map.route(a[1], a[2], nil, b[1], b[2])
    if not part then return nil, why end
    table.move(part, i == 2 and 1 or 2, #part, #road + 1, road)
  end
  roads[n] = roads[n] or road
  return roads[n]
end
function go.ready(n)
  local via, road, why = ready[n], go.road(n)
  if not road then return propose(nil, why) end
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
  if code == race.TO_MARKER then return T"Race to the map marker" end
  if ready[code] then return T(ready[code].name) end
  if code <= race.OWN then return T"A new track" end
  if owner == (multiplayer.id() or 1) then return store.title(race.track) end
  return T("%s: track %d", race.name(owner), code - race.OWN)
end

-- ---- back to the last checkpoint ----
local function own_start() -- this player's place in the rows
  local all = 0
  for _ in pairs(race.people) do all = all + 1 end
  return track.grid(race.track, race.people[multiplayer.id() or 1].slot, all)
end
local moving = false -- a thread is putting the car somewhere
local function back()
  if moving or race.phase ~= "racing" then return end
  moving = true
  local t, n, id = race.track, race.people[multiplayer.id() or 1].passed, race.id
  local at, next_ = track.point(t, n), track.point(t, n + 1)
  if at then stage.place(at.x, at.y, at.z, track.heading(at, next_)) else stage.place(own_start()) end -- (not into one another at the start line)
  moving = false
  if race.id ~= id then stage.let_go() end
end
go.back = back
local function change_car() -- while the others are asked
  menu.cars(cars.name(race.car), function(name, model)
    if race.phase ~= "asking" then return end
    if not cars.of_track(race.track.code) then settings.set("car", name) end -- a bike for the mountain is not the next race's car
    race.choose(model)
  end)
end

-- ---- the player's buttons: three keys, or Select and the D-pad, or a tap ----
local held = {} -- since when a button is down
local function press(what)
  if ui.isOpen() then return end
  if other() then return end -- the buttons are that game's
  local phase = race.phase
  if fights.press(what) then return end
  if what == "menu" then
    if mod.close and not multiplayer.active() and phase == "finished" then return end -- (see mod.close below)
    if stage.returning then return end
    if phase == "asked" then return hud.toast(T"Answer the invitation first") end
    if phase == "asking" then return change_car() end
    if race.bound() then return hud.toast(T"The others still race") end
    if phase ~= "placing" and phase ~= "ready" and phase ~= "countdown" then menu.main(go) end
  elseif phase == "asked" then
    local why = what == "yes" and stage.busy()
    if why then return hud.toast(T("You cannot join: %s", T(why))) end
    if what == "yes" and editor.on then return hud.toast(screen.how("menu", K"Save your track first: press %s", K"Save your track first: tap %s", K"Save")) end
    race.answer(what == "yes")
  elseif phase == "asking" then
    if what == "yes" then race.start_now() else race.cancel() end
  elseif phase == "joined" then
    if what == "no" then race.give_up() end
  elseif phase == "finished" then
    if what == "no" then if race.bound() then watch.skip() else race.leave() end end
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
screen.tap.watch, screen.tap.next_one = watch.switch, watch.next
local function from_page(open) if other() then hud.toast(T("No race: %s", T"not now")) else open() end end
events.on("race_menu", function() from_page(function() press("menu") end) end) -- F2 > Multiplayer > Race each other
function go.fight() fights.menu() end
events.on("fight_menu", function() from_page(function() if race.phase == "free" then fights.menu() else press("menu") end end) end) -- F2 > Multiplayer > Fight each other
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
  best, over, shown, dead, slow = nil, nil, nil, false, nil
  local id = race.id
  moving = true
  thread(function()
    local x, y, z, h = own_start()
    for _ = 1, 80 do if multiplayer.watching() == nil then break end wait(100) end -- the view is still on its way back from somebody else
    local why = stage.busy() -- since the answer they may have died, or gone in somewhere
    if why then hud.toast(T("You cannot race: %s", T(why))) end
    if not why then
      stage.keep()
      stage.race_car(race.car or cars.first(), multiplayer.id())
    end
    local ok = not why and stage.place(x, y, z, h, true)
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
    if store.note(race.track, p.time) then best = T"Your best time here" elseif old then best = T("Your best time here: %s", track.clock(old)) end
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

local function hold_place() -- one game at a time
  local busy = moving or stage.kept() or stage.returning or editor.on or race.phase ~= "free" and (race.phase ~= "finished" or race.bound()) or fights.phase() ~= "free" and fights.phase() ~= "over" or fights.held()
  if not busy then
    multiplayer.done()
    if other() then -- it begins now: the list of results goes away
      if race.phase == "finished" then race.leave() end
      if fights.phase() == "over" then fights.leave() end
    end
  elseif not multiplayer.begin() then -- two invitations in one moment: the other was first
    if race.phase == "asked" then race.answer(false) elseif race.phase == "asking" then race.cancel() end
    fights.refuse()
  end
end

local looked = 0
local function own_again(now) -- the player's own car and place are put away: back to them when the race is over
  if race.phase == "free" then
    moving = true
    return thread(function() stage.give_back() moving = false end)
  end
  if now < looked then return end
  looked = now + 1000
  if stage.world_gone() and not moving then -- another game was loaded: what was put away went with the old one
    stage.forget()
    race.give_up()
  end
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
    fights.tick(now)
    watch.tick(now)
    hold_place()
    if race.phase ~= before then
      local f = enter[race.phase]
      if f then f() end
      before = race.phase
    end
    if race.phase == "countdown" or race.phase == "racing" or watch.on or fights.busy() then no_police(now) end
    if race.phase == "racing" then drive(now) end
    if moving or fights.held() then elseif stage.kept() then own_again(now) elseif race.phase == "free" then stage.note(now) end
    if race.phase == "countdown" then
      local n = math.ceil((race.goAt - now) / 1000)
      if n ~= ticked and n > 0 then ticked = n; stage.sound(stage.TICK) end
    else
      ticked = nil
    end
    if mod.close and race.phase == "free" and not moving and not fights.busy() and not multiplayer.active() then -- part of the game: there are no races without the others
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
  if fights.draw(now) then return end
  if phase == "free" then
    if stage.returning then return screen.waiting(T"Back to your own place ...") end
    if ui.isOpen() then return end
    if editor.on then screen.editing(editor.count()) elseif multiplayer.active() or not mod.close then screen.free() end
  elseif phase == "asked" then screen.asked(race, title(), race.time_left(now))
  elseif phase == "asking" then if ui.isOpen() then race.hold(now) else screen.asking(race, title(), race.time_left(now)) end
  elseif phase == "joined" then screen.joined(race)
  elseif phase == "placing" or phase == "ready" then screen.waiting(T"To the start ...")
  elseif phase == "countdown" then screen.count(race.goAt - now)
  elseif phase == "racing" then
    local ms = now - race.goAt
    if ms < 1000 then screen.count(-ms) end
    screen.racing(race, race.standing(where), ms, race.last_call(now), ms < 5000 or slow ~= nil and now - slow > 3000, now)
  elseif not ui.isOpen() then
    local order = race.standing(where)
    if watch.list(now) then return screen.results(race, title(), order, best, race.over, race.bound()) end
    local who, place = watch.who()
    screen.after(race, order, who, place, #watch.racers() > 1)
  end
end)

-- ---- people come and go ----
local own = multiplayer.id()
local function tell() timer.after(4000, function() if multiplayer.active() and race.phase == "free" then hud.toast(pad.device() == "touch" and T"Races: tap the two people at the top" or T("Press %s for races", screen.key("menu"))) end end) end
events.on("multiplayer_started", function(n) fights.connected() race.connected(n); own = n; race.hello(); tell() end)
events.on("multiplayer_ended", function() fights.disconnected() race.disconnected(own or 1); own = nil end)
events.on("player_joined", function() race.hello() fights.hello() end)
events.on("player_left", function(n) race.left(n) fights.left(n) end)
race.hello()
fights.hello()
if multiplayer.active() then tell() end

-- What every multiplayer mode needs, so that a mode is only its own rules: the invitation, teams, the start together, weapons, falling and standing up
-- again, points, the time, the results, the menu, and everybody gets back what they had. How to use it: docs/MULTIPLAYER_MODES.md; the smallest example:
-- modes/template. A mode says what it is with mode.new{ ... }, fills in some functions, and calls mode.run() at the end.
local words, round = require("lib/words"), require("lib/round")
local own, arena, screen, menu, way = require("lib/own"), require("lib/arena"), require("lib/screen"), require("lib/menu"), require("lib/way")
local T, K = words.text, words.key
local M = { T = T, K = K, flat = way.flat, heading = way.heading, screen = screen }

local GOLD, WHITE, GREY, RED = 0xFFB45C, 0xF7F2EC, 0xB0A69F, 0xFF6A5A
M.GOLD, M.WHITE, M.GREY = GOLD, WHITE, GREY
M.TEAMS = { { name = K"Red", colour = 0xFF5A4A }, { name = K"Blue", colour = 0x5AA0FF }, { name = K"Green", colour = 0x6FD068 }, { name = K"Yellow", colour = 0xF0D040 } }
local ARMS = { K"Pistols", K"Mixed weapons", K"Heavy weapons", K"Fists" } -- arena.lua has what is in them
M.PISTOLS, M.MIXED, M.HEAVY, M.FISTS = 1, 2, 3, 4
local DOWN, TABLE, IDLE = 3000, 30000, 5000 -- ms: to lie there; the table at the end; a built-in mode that nobody needs is put away

local def -- the mode itself: the table that mode.new gave

-- ---- for the mode ----
function M.me() return round.me or multiplayer.id() or 1 end
function M.name(n) return round.name(n) end
function M.people(team) return round.playing_people(team) end -- the numbers of those who play, of one team or of all
function M.team(n) local p = round.people[n or M.me()] return p and p.team or 0 end
function M.team_name(t) return T(M.TEAMS[t].name) end
function M.team_colour(t) return M.TEAMS[t].colour end
function M.is_referee() return round.is_referee() end
function M.set(values) return round.set(values) end
function M.since(name) return round.since(name) end
function M.points(who) return round.points(who) end
function M.add_points(who, n) return round.set{ ["points" .. who] = round.points(who) + (n or 1) } end
function M.tell(name, ...) return round.tell(name, ...) end
function M.finish(winner) return round.finish(winner) end
function M.playing() return round.phase == "playing" end
function M.centre() return arena.centre(round) end -- x, y, z of the place that was chosen
function M.choice(key) -- what was chosen for an option: its value
  for i, o in ipairs(def.options) do if o.key == key then return o.choices[round.options[i]][2] end end
end
function M.where(n) -- x, y, z of a player who is up and outdoors, and whether they sit in a car; or nil
  local p = multiplayer.player(n)
  if p and p.x and not p.dead and (p.interior or 0) == 0 then return p.x, p.y, p.z, p.inVehicle end
end
function M.near(n, x, y, z, metres) -- whether player n is up and within so many metres of a place (and not far above or below it)
  local px, py, pz = M.where(n)
  return px ~= nil and world.distance2d(px, py, x, y) <= metres and math.abs(pz - z) < math.max(4, metres / 2)
end
-- Places on the streets around one, so that everybody can walk there: a list of { x =, y =, z = }, at least `apart` metres from each other, the nearest first
function M.streets(x, y, z, metres, apart)
  local l = {}
  for far = 0, metres, math.max(5, metres / 6) do
    for k = 0, far == 0 and 0 or 11 do
      local a = math.rad(k * 30 + far)
      local rx, ry, rz = map.road(x + far * math.cos(a), y + far * math.sin(a), z)
      local p = rx and math.abs(rz - z) < 12 and { x = rx, y = ry, z = rz }
      if p and way.flat(p, { x = x, y = y }) <= metres then
        for _, o in ipairs(l) do if way.flat(o, p) < apart then p = nil break end end
        l[#l + 1] = p
      end
    end
  end
  return l
end
function M.sound(good) own.sound(good and own.GO or own.PASS) end
-- dots on the map that follow a name: M.dot("flag", x, y, z, colour), M.dot("flag") takes it away. From any of the mode's functions
local dots, wanted_dots = {}, {}
function M.dot(name, x, y, z, colour, size) wanted_dots[name] = x and { x, y, z, colour or WHITE, size or 3 } or false end
local dotting = false
local function move_dots() -- in a thread of its own: these are game commands
  if dotting then return end
  for name, want in pairs(wanted_dots) do
    local now = dots[name]
    if not want and not now then wanted_dots[name] = nil
    elseif not want or not now or now[4] ~= want[4] or way.flat({ x = now[1], y = now[2] }, { x = want[1], y = want[2] }) > 3 then
      dotting = true
      thread(function()
        local h = want and map.addBlip(table.unpack(want)) or nil -- the new one first: it does not blink
        if now then map.removeBlip(now.h) end
        dots[name] = h and { want[1], want[2], want[3], want[4], h = h } or nil
        if want and not h then wanted_dots[name] = nil end -- the map is full
        dotting = false
      end)
      return
    end
  end
end
local function no_dots() for name in pairs(dots) do wanted_dots[name] = false end for name in pairs(wanted_dots) do wanted_dots[name] = false end end

-- ---- what the mode is ----
local function choices(list, text) local l = {} for i, v in ipairs(list) do l[i] = { text(v), v } end return l end
function M.new(d)
  def = d
  assert(mod.mode, "mod.ini needs the line: players = 2-8")
  assert(type(d.name) == "string" and type(d.about) == "string", "mode.new{ name = K\"...\", about = K\"...\" }")
  local l = {}
  if d.points then l[#l + 1] = { key = "points", text = K"Until", choices = choices(d.points, function(v) return function() return T("First to %d points", v) end end) } end
  if d.minutes then l[#l + 1] = { key = "minutes", text = K"Time", choices = choices(d.minutes, function(v) return function() return T("%d minutes", v) end end) } end
  if d.arms == true then l[#l + 1] = { key = "arms", text = K"Weapons", first = 2, choices = choices({ 1, 2, 3, 4 }, function(v) return ARMS[v] end) } end
  arena.PLACES = {}
  if d.places then
    local at = { { K"Here", 0 } }
    for i, p in ipairs(d.places) do arena.PLACES[i], at[i + 1] = p, { p.name, i } end
    l[#l + 1] = { key = "place", text = K"Place", choices = at }
  end
  for _, o in ipairs(d.options or {}) do l[#l + 1] = o end
  assert(#l <= 8, "8 options at most, with points, minutes, arms and place")
  d.options = l
  for _, o in ipairs(l) do
    assert(#o.choices >= 1 and #o.choices <= 100, "an option needs choices: " .. tostring(o.key))
    settings.register{ key = o.key, label = o.text, type = "number", min = 1, max = #o.choices, default = o.first or 1 } -- what was chosen last is there again
  end
  d.state, d.heard = d.state or {}, d.heard or {}
  return d
end
local function chosen_text(i, n)
  local text = def.options[i].choices[n][1]
  return type(text) == "function" and text() or T(text)
end
function round.minutes() return M.choice("minutes") end
function round.chosen() -- the options of this round are known
  round.place = def.places and M.choice("place") or 0
  round.arms = def.arms == true and M.choice("arms") or def.arms or M.FISTS
end
local function about() -- of this round, in one or two lines
  local l = {}
  for i in ipairs(def.options) do l[i] = chosen_text(i, round.options[i]) end
  return table.concat(l, "   ")
end

-- ---- the menu ----
local moving = false -- a thread moves this player about
local function held() return moving or arena.kept() end -- this player is not yet back where they were
local function free() return round.phase == "free" or round.phase == "over" and not held() end
local function setting(o) local v = math.tointeger(settings.get(o.key)) return v and o.choices[v] and v or o.first or 1 end -- the choice of last time
local function propose()
  if not free() then return hud.toast(T"Answer the invitation first") end -- somebody else was faster while the menu was open
  local why = own.busy() or held() and K"not now"
  if why then return hud.toast(T("No game: %s", T(why))) end
  local x, y, z = player.position()
  local l = {}
  for i, o in ipairs(def.options) do l[i] = setting(o) end
  if round.phase == "over" then round.leave() end
  round.propose(l, 0, nil, x, y, z - 1) -- the ground below them
  if round.phase == "asking" then round.chosen() end
end
local idle = 0 -- since when nobody needs this mode
local function open_menu(at)
  if ui.isOpen() or moving then return end
  local phase = round.phase
  if not free() then
    if phase == "asked" then return hud.toast(T"Answer the invitation first") end
    local rows = { { T"Go on", function() end }, { T"Leave the game", round.give_up } }
    if round.is_referee() then rows[3] = { T"End the game for everybody", round.cancel } end
    return menu.show(T(def.name), rows)
  end
  if multiplayer.current() and multiplayer.current() ~= mod.name then return hud.toast(T"Another game goes on") end
  local rows = { { T"Ask the others", propose } }
  for i, o in ipairs(def.options) do
    local now = setting(o)
    rows[#rows + 1] = { T(o.text), function() settings.set(o.key, now % #o.choices + 1) open_menu(i + 1) end, nil, chosen_text(i, now) }
  end
  rows[#rows + 1] = { T"Join a game that goes on", function()
    round.ask()
    idle = game.ms()
    timer.after(2000, function() if round.phase == "free" then hud.toast(T"No game goes on") end end)
  end }
  menu.show(T(def.name), rows, nil, at)
end

-- ---- the buttons: the three of the races (keys, Select and the D-pad, or a tap) ----
local function actions() return round.phase == "playing" and def.actions and not multiplayer.fallen() and def.actions() or {} end -- { yes = text, no = text }
local function press(what)
  if ui.isOpen() or multiplayer.current() ~= mod.name and round.phase ~= "over" then return end
  local phase = round.phase
  if what == "menu" then
    if phase ~= "free" then if phase == "over" then if not held() then round.leave() end else open_menu() end end
  elseif phase == "asked" then
    local why = what == "yes" and (own.busy() or held() and K"not now")
    if why then hud.toast(T("You cannot join: %s", T(why))) else round.answer(what == "yes") end
  elseif phase == "asking" then
    if what == "yes" then round.start_now() else round.cancel() end
  elseif phase == "joined" then
    if what == "no" then round.give_up() end
  elseif phase == "playing" then
    if actions()[what] and def.press then def.press(what) end
  elseif phase == "over" then
    if what == "no" then round.leave() elseif what == "yes" and not held() and multiplayer.active() then propose() end
  end
end
local KEYS, PAD = { "menu", "yes", "no" }, { menu = "up", yes = "right", no = "left" }
events.on("key", function(k)
  for _, what in ipairs(KEYS) do if string.lower(multiplayer.key(what)) == string.lower(k) then return press(what) end end
end)
for _, what in ipairs(KEYS) do screen.tap[what] = function() press(what) end end
local by_pad = {}
local function pad_buttons()
  for _, what in ipairs(KEYS) do
    local down = pad.chord(PAD[what])
    if down and not by_pad[what] then thread(press, what) end
    by_pad[what] = down
  end
end
events.on("mode_menu", function() idle = game.ms() open_menu() end) -- F2 > Multiplayer > this mode

-- ---- what each phase does ----
local before = "free"                        -- the phase a moment ago
local fallen, over, against, protected       -- { by =, at = } while down; when the table goes away; whom this player can hurt, as a text; the others were told so
local health, hurt = 100, 0                  -- as of the last picture; when it last went down
local streets, judged = 0, 0
local last_place                             -- where this player was put last
local function safely(what, fn, ...) -- a mistake in the mode ends its game, and everybody gets everything back
  local l = table.pack(pcall(fn, ...))
  if l[1] then return table.unpack(l, 2, l.n) end
  log(what .. ": " .. tostring(l[2]))
  hud.toast(T("%s has a fault and was stopped", T(def.name)))
  if round.is_referee() and round.phase == "playing" then round.finish(0) else round.give_up() end
end
local function thread_of(fn) -- one at a time; the rest waits in `before`
  moving = true
  thread(function() fn() moving = false end)
end
local PLACED = { placing = true, playing = true }
local function same(id) return round.id == id and PLACED[round.phase] end

local function my_place(first) -- where this player starts (first) or stands up again
  local mine, p = round.people[M.me()] or { team = 0 }, nil
  if def.stand then
    local l = M.people(def.teams and mine.team or nil)
    local at = 1
    for i, n in ipairs(l) do if n == M.me() then at = i end end
    p = safely("stand", def.stand, mine.team, first, at, #l)
  end
  if p then return p end
  if first then
    local l = M.people()
    for i, n in ipairs(l) do if n == M.me() then return arena.first(round, i, #l) end end
  end
  return arena.away(round)
end
local function go_there(first)
  local p = my_place(first)
  last_place = p
  if p then arena.go(round, p) end
end

local enter = {}
function enter.asked()
  menu.close()
  own.sound(own.PASS)
end
function enter.preparing()
  menu.close()
  thread_of(function()
    if def.prepare then safely("prepare", def.prepare) end
    round.begin()
  end)
end
function enter.placing()
  menu.close()
  against, fallen, over = nil, nil, nil
  local id, late = round.id, round.goAt ~= nil
  thread_of(function()
    local why = own.busy() -- since the answer they may have died, or gone in somewhere
    if not why then
      arena.keep()
      if multiplayer.fight({}) then own.keep() else why = K"not now" arena.forget() end
    end
    if why then
      hud.toast(T("You cannot play: %s", T(why)))
      return round.give_up()
    end
    arena.arm(round.arms)
    if not same(id) then return end -- tick() gives everything back
    go_there(not late)
    multiplayer.revive(late and round.SAFE or 0)
    protected = late
    if not same(id) then return end
    if late then player.setControl(true) end
    round.in_place()
  end)
end
function enter.countdown() player.setControl(false) end
function enter.playing()
  health = 100
  player.setControl(true)
  own.sound(own.GO)
end
function enter.over()
  menu.close()
  hud.clear() -- the last large words would stand over the table
  over = game.ms() + TABLE
  player.setControl(false)
  own.sound(own.GO)
end

local function stand_up(id)
  thread_of(function()
    arena.arm(round.arms)
    if not same(id) then return end
    go_there(false)
    fallen, health = nil, 100
    multiplayer.revive(round.SAFE)
    protected = true
    round.protected(true)
    if same(id) then player.setControl(true) end
  end)
end

local painted = {} -- whose name has the colour of their team
local function paint_teams()
  for n = 1, round.MOST do
    local p = round.people[n]
    local colour = (def.teams or 0) > 0 and round.phase ~= "asking" and (round.phase ~= "over" or arena.kept()) and p and not p.out and p.team > 0 and M.TEAMS[p.team].colour or nil
    if painted[n] ~= colour then painted[n] = colour multiplayer.setColour(n, colour) end
  end
end

local ACTIVE = { placing = true, ready = true, countdown = true, playing = true }
local ticked, wait_until, calm = nil, 0, 0
local function tick(now)
  if round.phase == "free" and before == "free" and not arena.kept() and not next(dots) then return end
  round.tick(now)
  paint_teams()
  local phase = round.phase
  if phase ~= before then
    before, wait_until = phase, phase == "over" and now + 4000 or 0 -- a moment to see how it ended
    if not ACTIVE[phase] then no_dots() end
    if enter[phase] then enter[phase]() end
  end
  move_dots()
  if phase == "countdown" then
    local n = math.ceil((round.goAt - now) / 1000)
    if n ~= ticked and n > 0 then ticked = n own.sound(own.TICK) end
  else
    ticked = nil
  end
  if not arena.kept() then
    if phase == "free" and not next(dots) then wanted_dots = {} end
    if phase == "over" and over and now > over then round.leave() end
    return
  end

  if now > calm then calm = now + 300 if (player.wanted() or 0) > 0 then player.setWanted(0) end end
  if multiplayer.active() and now > streets then streets = now + 1000 multiplayer.emptyStreets(true) end
  if not moving and not multiplayer.fighting() then -- another game was loaded: nothing of this one is left
    arena.forget()
    own.forget()
    multiplayer.emptyStreets(false)
    return round.give_up()
  end
  if phase == "playing" then
    if round.is_referee() and now >= judged then
      judged = now + 100
      if def.referee then safely("referee", def.referee, now) end
      local most = def.points and M.choice("points")
      if most and round.phase == "playing" then
        local l = round.standing()
        if l[1] and l[1].points >= most then round.finish() end
      end
    end
    if round.phase ~= "playing" then return end
    local l, safe = def.arms and round.others() or {}, round.safe(now)
    local text = table.concat(l, " ") .. "/" .. table.concat(safe, " ")
    if text ~= against then against = text multiplayer.fight(l, safe) end
    if protected and not moving and multiplayer.protected() == 0 then
      protected = false
      round.protected(false)
    end
    local by = multiplayer.fallen()
    if by and not fallen then
      fallen = { by = by, at = now }
      menu.close()
      round.down(by)
      thread_of(arena.lie_down)
    elseif fallen and not moving and now > fallen.at + DOWN then
      stand_up(round.id)
    end
  elseif against then
    against = nil
    multiplayer.fight({})
  end
  if not ACTIVE[phase] and now > wait_until and not moving then
    fallen = nil
    thread_of(function()
      arena.give_back()
      multiplayer.emptyStreets(false)
    end)
  end
end

-- ---- the screen ----
local function clock(ms) return string.format("%d:%02d", ms // 60000, ms // 1000 % 60) end
local function who_name(who) return (def.teams or 0) > 0 and M.team_name(who) or M.name(who) end
local function goal() return def.points and T("First to %d points", M.choice("points")) or T(def.name) end
local function draw_playing(now)
  local touch, top, scale, finger = screen.view()
  local order, left, lines = round.standing(), round.clock(now), def.lines and safely("lines", def.lines, now) or {}
  local mine = (def.teams or 0) > 0 and M.team() or M.me()
  if touch then
    local l = {}
    for _, e in ipairs(order) do if (def.teams or 0) > 0 or e.who == mine or #l == 0 then l[#l + 1] = who_name(e.who) .. " " .. e.points end end
    local y, size, h = screen.line(table.concat(l, "   ", 1, math.min(#l, 4)), left and clock(left) or "", "mode")
    for _, text in ipairs(lines) do
      local w = screen.wide(text, size) + 24
      hud.rect(320 - w / 2, y, w, h, screen.dark(180), { round = h / 2 })
      hud.text(320, y + 4, text, size, GOLD, { align = "center" })
      y = y + h + 4
    end
    local can = {}
    for _, what in ipairs{ "yes", "no" } do local text = actions()[what] if text then can[#can + 1] = { what, text } end end
    if #can > 0 then screen.pills("mode", y + 4, can) end
    return
  end
  local rows = {}
  for _, e in ipairs(order) do
    local p = (def.teams or 0) == 0 and multiplayer.player(e.who)
    rows[#rows + 1] = { who_name(e.who), tostring(e.points), p and p.colour or (def.teams or 0) > 0 and M.TEAMS[e.who].colour or GREY, e.out and GREY or e.who == mine and GOLD or WHITE }
  end
  screen.list(left and clock(left) or goal(), rows, screen.key("menu") .. " " .. T"Leave or end the game")
  local y = 30
  for _, text in ipairs(lines) do
    local size = 15
    local w = screen.wide(text, size) * 1.1 + 24
    hud.rect(320 - w / 2, y, w, size + 8, screen.dark(150), { round = 6 })
    hud.text(320, y + 3, text, size, GOLD, { align = "center" })
    y = y + size + 11
  end
  local keys_ = {}
  for _, what in ipairs{ "yes", "no" } do local text = actions()[what] if text then keys_[#keys_ + 1] = screen.key(what) .. " " .. text end end
  if #keys_ > 0 then
    local text = table.concat(keys_, "     ")
    local w = screen.wide(text, 13) * 1.1 + 20
    hud.rect(320 - w / 2, 428, w, 18, screen.dark(150), { round = 4 })
    hud.text(320, 430, text, 13, WHITE, { align = "center" })
  end
end
local function draw_results()
  local l, order = {}, round.standing()
  local mine = (def.teams or 0) > 0 and M.team() or M.me()
  local w = round.winner
  l[1] = { w == 0 and T"A draw" or w == mine and ((def.teams or 0) > 0 and T"Your team has won" or T"You have won") or T("%s has won", who_name(w)), 20, GOLD }
  for i, e in ipairs(order) do
    local text = string.format("%d   %s   %d", i, who_name(e.who), e.points) .. (e.out and "   " .. T"(out)" or "")
    if (def.teams or 0) > 0 then
      local names = {}
      for n = 1, round.MOST do local p = round.people[n] if p and p.team == e.who and not p.out then names[#names + 1] = M.name(n) end end
      l[#l + 1] = { text, 16, M.TEAMS[e.who].colour }
      l[#l + 1] = { table.concat(names, ", "), 13, GREY }
    else l[#l + 1] = { text, 16, e.who == mine and WHITE or GREY } end
  end
  screen.box("mode results", l, not held() and multiplayer.active() and { { "yes", T"Again" }, { "no", T"Close" } } or { { "no", T"Close" } })
end
local function draw(now)
  local phase = round.phase
  if phase == "free" or multiplayer.current() ~= mod.name and phase ~= "over" then return end
  screen.look()
  if phase == "asked" then
    screen.box("mode asked", {
      { round.late and T("%s goes on: you can still join", T(def.name)) or T("%s invites you to %s", M.name(round.owner), T(def.name)), 18, GOLD },
      { T(def.about), 14 }, { about(), 13 }, { T"You get everything back afterwards", 12, GREY }, { T("%d s", round.time_left(now) // 1000), 12, GREY },
    }, { { "yes", T"Join" }, { "no", T"No" } })
  elseif phase == "asking" then
    if ui.isOpen() then return end
    local l = { { T(def.name) .. "   " .. T("%d s", round.time_left(now) // 1000), 16, GOLD }, { about(), 13, GREY } }
    for n = 1, round.MOST do
      local p = round.people[n]
      if p and n ~= M.me() then l[#l + 1] = { p.waiting and T("%s: asked ...", M.name(n)) or T("%s: joins", M.name(n)), 14, p.waiting and GREY or WHITE } end
    end
    screen.box("mode asking", l, { { "yes", T"Start now" }, { "no", T"Cancel" } })
  elseif phase == "joined" then screen.waiting(T"You are in. The game starts soon ...", { { "no", T"Leave" } })
  elseif phase == "preparing" or phase == "placing" or phase == "ready" then screen.waiting(T"To the game ...")
  elseif phase == "countdown" then
    screen.count(round.goAt - now)
    if (def.teams or 0) > 0 then hud.text(320, 110, T("You are in team %s", M.team_name(M.team())), 22, M.team_colour(M.team()), { align = "center" }) end
  elseif phase == "playing" then
    local p = multiplayer.active() and multiplayer.player(multiplayer.id())
    local h = p and p.health or health
    if h < health then hurt = now end
    health = h
    local flash = math.max(0, 1 - (now - hurt) / 350)
    if flash > 0 then hud.tint({ 200, 20, 10, 70 * flash }) end
    if def.draw then safely("draw", def.draw, now) end
    if round.phase ~= "playing" then return end
    if not (fallen and screen.view()) then draw_playing(now) end -- (with fingers both are in one place)
    if fallen then
      local l, left = { { fallen.by > 0 and T("%s got you", M.name(fallen.by)) or T"You are down", 20, RED } }, fallen.at + DOWN - now
      if left > 0 then l[2] = { T("Back in %d s", math.ceil(left / 1000)), 14 } end
      screen.box("mode down", l)
    elseif now - round.goAt < 1000 then screen.count(round.goAt - now)
    elseif multiplayer.protected() > 0 then screen.protected(multiplayer.protected() / round.SAFE) end
  elseif phase == "over" and not ui.isOpen() then draw_results() end
end

-- ---- and go ----
function M.run()
  round.setup(def,
    function(name, new, old) if def.changed and round.phase ~= "asked" and round.phase ~= "joined" and round.phase ~= "preparing" then safely("changed", def.changed, name, new, old) end end,
    function(n) if def.left then safely("left", def.left, n) end end,
    function(n, by) if def.down then safely("down", def.down, n, by) end end)
  M.state = round.state -- what the referee has said: read it, never write to it; M.set{ name = value }
  function round.elsewhere() return held() end
  events.on("frame", function() draw(game.ms()) end)
  events.on("player_left", round.left)
  events.on("player_joined", function(n) timer.after(5000, function() if multiplayer.player(n) then round.invite_late(n) end end) end)
  events.on("multiplayer_ended", round.disconnected)
  thread(function()
    idle = game.ms()
    while true do
      local now = game.ms()
      tick(now)
      if round.phase == "free" and not held() then
        if multiplayer.current() == mod.name then multiplayer.done() end
        if ui.isOpen() then idle = now end
        if mod.close and now > idle + IDLE and not next(dots) then return mod.close() end -- part of the game: it comes back when somebody asks for it
        if not mod.close and multiplayer.active() then own.note(now) end
        wait(100)
      else
        idle = now
        if round.phase == "over" and not held() then
          if multiplayer.current() == mod.name then multiplayer.done() end
          if multiplayer.current() then round.leave() end -- another game begins: the table goes away
        end
        pad_buttons()
        wait(0)
      end
    end
  end)
end

return M

-- The mod examples/mods/multiplayer-race in made-up games (tools/race_mod_check.py). The games, the world and the line between them: world.lua.
assert(load(readText(ROOT .. "/tests/race_mod/world.lua"), "@world.lua"))()
math.randomseed(20261217) -- the same games each time (where somebody stands up again is chance: one run in fifty found no hidden place)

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
  pick(a, "Options", "Laps", "Car for everybody", "Sport", "Elegy")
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
  press(c, "N") run(6)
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
  for _, g in ipairs{ a, b } do g.cars[100] = { model = 411, x = g.x, y = g.y, z = 10, h = 45 } g.car = 100 end
  b.seat = 1
  pick(a, "Ready-made tracks", "Los Santos", "Grove")
  run(0.5)
  press(b, "Y") press(a, "Y")
  until_(function() return phases(a, b) == "countdown countdown" end, 10)
  check(a.car ~= 100 and b.car ~= 100 and a.cars[a.car].model == 560 and b.cars[b.car].model == 560, "a driver and a passenger: both get the race's car")
  check(a.cars[100].hidden and a.cars[100].frozen and a.cars[100].z > 800 and a.cars[100].keeps and b.cars[100].z == 10, "the driver's own waits far above, the friend's is left alone")
end

-- ---- the same car for everybody ----
local function cars_of(g) local n = 0 for _ in pairs(g.cars) do n = n + 1 end return n end
local function drives(g) return g.car and g.cars[g.car].model end
do -- the list is the one of the settings page
  local g = new_game("list")
  run(0.1)
  local cars, l = g.env.require("cars"), {}
  for _, kind in ipairs(cars.KINDS) do for _, car in ipairs(kind) do l[#l + 1] = car[1] end end
  local ini = readText(ROOT .. "/examples/mods/multiplayer-race/mod.ini")
  check(ini:match("car%.options = ([^\r\n]+)") == table.concat(l, ", ") and ini:match("car%.default = (%a+)") == cars.name(cars.first()), #l .. " cars, the same as in mod.ini")
  check(not cars.name(425) and not cars.name(560.0) and not cars.name(0 / 0) and not cars.name(nil) and not cars.name("560"), "nothing else is one of them")
end
do -- the default, a change right before the start, a wreck, and everything back afterwards
  local a, b, c = three()
  a.cars[7], a.car = { model = 420, x = 0, y = 0, z = 10, h = 45 }, 7 -- Ann drives a taxi; Bob got out of his car and stands beside it; Cid is on foot
  b.cars[7], b.car = { model = 475, x = 2500, y = 2500, z = 10, h = 90 }, 7
  run(1.5)
  b.car, b.x = nil, 2503
  local cx, cy = c.x, c.y
  pick(a, "Ready-made tracks", "Los Santos", "Grove")
  run(0.5)
  check(sees(a, "Car for everybody: Sultan") and sees(b, "Car for everybody: Sultan") and sees(c, "Car for everybody: Sultan") and sees(a, "[R] Change the car"), "a car is set, nobody has to choose; all see it")
  press(b, "Y") run(0.3)
  check(sees(b, "You are in") and sees(b, "Car for everybody: Sultan"), "who has joined sees it too")
  press(a, "R")
  check(a.env.ui.isOpen() and sees(a, "The car for everybody") and a.race.phase == "asking", "the maker's menu")
  local function choose(g, ...) for _, want in ipairs{ ... } do local n = 0 while not (g.selected or ""):find(want, 1, true) and n < 15 do press(g, "Down") n = n + 1 end press(g, "Enter") run(0.2) end end
  choose(a, "Muscle", "Phoenix")
  check(not a.env.ui.isOpen() and sees(a, "Car for everybody: Phoenix") and sees(b, "Car for everybody: Phoenix") and sees(c, "Car for everybody: Phoenix"), "changed: the others see it at once")
  check(a.env.settings.get("car") == "Phoenix" and b.env.settings.get("car") == "Sultan", "the maker's choice is remembered, the others' stays")
  press(c, "Y") run(1)
  check(a.race.phase == "asking", "all have answered: a moment for the car")
  press(a, "R") run(8)
  check(phases(a, b, c) == "asking joined joined", "no start while the maker looks at the cars")
  choose(a, "Off-road", "Sandking")
  check(until_(function() return phases(a, b, c) == "countdown countdown countdown" end, 20), "then it starts by itself")
  local colours = {}
  for _, g in ipairs{ a, b, c } do colours[g.cars[g.car].colour or 0] = true end
  check(drives(a) == 495 and drives(b) == 495 and drives(c) == 495 and count(colours) == 3 and not colours[0], "the last choice for all three, each in another colour")
  check(a.cars[7].hidden and b.cars[7].hidden and b.cars[7].z > 800, "the own cars are out of the way, also the one beside its owner")
  until_(function() return phases(a, b, c) == "racing racing racing" end, 5)
  b.cars[b.car].dead = true b.health = 0 local wreck = b.car b.car = nil
  run(2) b.health, b.x, b.y = 100, 1500, 1500 run(4)
  check(drives(b) == 495 and b.car ~= wreck and not b.cars[wreck] and cars_of(b) == 2, "a wreck: the same car again, and the wreck is gone")
  c.keys.Y = true run(1.2) c.keys.Y = nil run(1)
  check(drives(c) == 495 and c.cars[c.car].repaired and cars_of(c) == 1, "back to the checkpoint: the same one, repaired")
  for _, g in ipairs{ a, b, c } do g.drive = 80 end
  until_(function() return a.race.over and b.race.over and c.race.over end, 120)
  for _, g in ipairs{ a, b, c } do g.drive = nil press(g, "N") end
  run(4)
  check(a.car == 7 and a.x == 0 and a.y == 0 and not a.cars[7].hidden and not a.cars[7].frozen and not a.cars[7].keeps and a.cars[7].h == 45 and cars_of(a) == 1, "Ann is back in her taxi, where it stood, and no other car is left")
  check(not b.car and b.x == 2503 and b.cars[7].x == 2500 and b.cars[7].y == 2500 and b.cars[7].z < 12 and not b.cars[7].hidden and cars_of(b) == 1, "Bob beside his")
  check(not c.car and c.x == cx and c.y == cy and cars_of(c) == 0 and a.control and b.control and c.control, "Cid on foot")
end
do -- two races in a row, a lost car, somebody else's car at the old place, another game loaded
  local a, b, c = three()
  a.cars[7], a.car = { model = 420, x = 0, y = 0, z = 10, h = 0, parts = { [4] = 1014, [7] = 1077 }, job = 2 }, 7
  local function again(...) pick(a, ...) run(0.5) press(b, "Y") press(c, "N") press(a, "Y") until_(function() return phases(a, b) == "racing racing" end, 15) end
  again("Ready-made tracks", "Los Santos", "Grove")
  a.drive, b.drive = 80, 80
  until_(function() return a.race.over and b.race.over end, 120)
  a.drive, b.drive = nil, nil
  again("Ready-made tracks", "San Fierro", "Down Mount")
  check(drives(a) == 468 and drives(b) == 468 and cars_of(a) == 2 and a.cars[7].hidden, "another race from the list of results: the bike of the mountain, the own car still waits")
  a.cars[9] = { model = 400, x = 0, y = 0, z = 10, h = 0 }
  pick(a, "Leave the race") run(4) press(a, "N") run(4)
  check(a.car == 7 and a.x == 0 and math.abs(a.y) == 8, "something stands at the old place: the own car comes down beside it")
  a.cars[9] = nil
  b.race.leave() run(4)
  again("Ready-made tracks", "Los Santos", "Grove")
  a.cars[7] = nil
  pick(a, "Leave the race") run(4) press(a, "N") run(4)
  local new = a.cars[a.car]
  check(drives(a) == 420 and cars_of(a) == 1 and new.job == 2 and new.parts[4] == 1014 and new.parts[7] == 1077 and new.colour == 3, "the own car was lost: one like it, with its parts and paint")
  b.race.leave() run(4)
  again("Ready-made tracks", "Los Santos", "Grove")
  a.cars, a.car, a.x, a.y = { [3] = { model = 500, x = 5, y = 5, z = 10, h = 0 } }, nil, 700, 700
  run(3)
  check(a.x == 700 and a.y == 700 and cars_of(a) == 1 and a.race.phase == "finished" and a.race.people[1].out, "another game was loaded in the race: nothing of the old one is brought there")
end
do -- the bike track, old copies, and what is sent
  local a, b, c, d = three()
  a.env.settings.set("car", "Infernus")
  pick(a, "Ready-made tracks", "San Fierro", "Down Mount")
  run(0.5)
  check(sees(a, "everybody: Sanchez") and sees(b, "everybody: Sanchez"), "the mountain begins with a bike, whatever was chosen before")
  local id = a.race.id
  press(b, "Y")
  a.race.choose(522) run(0.5)
  check(sees(b, "everybody: NRG-500") and b.race.phase == "joined", "and can be changed")
  local from_a, ch = a.env.multiplayer.channel("multiplayer-race 1"), d.env.multiplayer.channel("multiplayer-race 1")
  for _, bad in ipairs{ 425, 520, 0, -1, 560.5, 560.0, 0 / 0, 1e30 } do from_a.send("car", id, bad) end
  from_a.send("car", id) from_a.send("car", id + 1, 560) ch.send("car", id, 560) c.env.multiplayer.channel("multiplayer-race 1").send("car", id, 560)
  run(0.5)
  check(b.race.car == 522, "only a car of the list, only from the maker, only for this race")
  press(a, "R") press(a, "Down") press(a, "Down") press(a, "Down") press(a, "Down") press(a, "Enter") run(0.2) press(a, "Enter") run(0.3)
  check(a.race.car == 468 and a.env.settings.get("car") == "Infernus", "the bike of the mountain is not remembered for the next race")
  press(a, "Y")
  until_(function() return phases(a, b) == "racing racing" end, 15)
  from_a.send("car", id, 411) run(0.5)
  check(b.race.car == 468 and drives(a) == 468 and drives(b) == 468, "nothing changes after the start")

  a, b, c, d = three() -- the maker has an older copy: it never says a car
  ch = d.env.multiplayer.channel("multiplayer-race 1")
  local track = a.env.require("track")
  for n, want in pairs{ [1] = 560, [4] = 468 } do
    local t = track.from_road(a.env.map.route(0, 0, nil, 500, 300))
    ch.send("invite", 50 + n, #t.points, 1, track.sum(t), n, t.start.x, t.start.y, t.start.z, t.start.h)
    for i, p in ipairs(t.points) do ch.send("points", 50 + n, i, p.x, p.y, p.z) end
    run(0.5)
    check(a.race.phase == "asked" and a.race.car == want, "an older copy asks: the default of track " .. n)
    ch.send("stop", 50 + n) run(0.5)
  end
end
do -- by finger and by controller
  for _, device in ipairs{ "touch", "pad" } do
    local a, b = three()
    a.device = device run(0.1)
    local function row(text)
      if device == "touch" then return tap_row(a, text) end
      for _ = 1, 15 do if (a.selected or ""):find(text, 1, true) then break end a.pads.down = true run(0.1) a.pads.down = nil run(0.1) end
      a.pads.cross = true run(0.1) a.pads.cross = nil run(0.3)
    end
    local t = a.env.require("track").from_road(a.env.map.route(0, 0, nil, 900, 700)) t.code = 1
    a.race.propose(t) run(0.5)
    if device == "touch" then tap(a, "asking menu") else a.pads.select = true run(0.1) a.pads.up = true run(0.2) a.pads = {} run(0.2) end
    row("Fast") row("Turismo") run(0.3)
    check(a.race.car == 451 and b.race.car == 451 and sees(a, "everybody: Turismo"), "the car changed by " .. device)
  end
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
  check(not next(a.buttons) and not next(b.buttons), "nothing on the screen while nobody races: a finger goes by Settings > Multiplayer")
  from_page(a)
  no_keys(a, "the menu")
  tap_row(a, "Ready-made tracks") tap_row(a, "Los Santos")
  tap(a, "Los Santos back")
  check(sees(a, "Las Venturas"), "the arrow goes one menu back")
  tap_row(a, "Los Santos") tap(a, "Los Santos close")
  check(not a.env.ui.isOpen(), "the X closes them all")
  from_page(a) tap_row(a, "Ready-made tracks")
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
  check(sees(a, "Leave") and sees(b, "Leave or end the race"), "both read how to get out")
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
  a.no_ground = true
  chord(b, "left") tap(a, "results no")
  check(phases(a, b) == "free free", "closed by controller and by finger")
  a.drive, b.drive = nil, nil
  run(0.2)
  check(sees(a, "Back to your own place"), "on the way back")
  a.no_ground = nil
  run(4)
  check(not a.car and a.x == 100 and a.y == 0, "on foot again, where it all began")
  from_page(a) tap_row(a, "Make a track")
  no_keys(a, "making a track")
  tap(a, "editing yes") a.x = a.x + 50 run(0.1) tap(a, "editing yes") a.x = a.x + 50 run(0.1) tap(a, "editing yes") tap(a, "editing no")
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
  for _, l in ipairs{ "de", "es", "fr", "pt_BR", "tr" } do WORDS[l] = load(readText(MOD .. "words_" .. l .. ".lua"), l, "t", {})() -- and what all modes share
    for k, v in pairs(load(readText(ROOT .. "/modes/lib/words_" .. l .. ".lua"), l, "t", {})()) do WORDS[l][k] = v end
  end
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
  local old, new = new_game("old"), new_game("new") -- an older game: no modes/lib
  old.env.game.api = "0.7"
  connect(old, new)
  press(old, "R")
  check(told(old, "needs a newer version") and not sees(old, "Ready-made tracks"), "an older game: one sentence and nothing else")
end

-- ---- the fights ----
local function fights(...) local l = {} for i, g in ipairs{ ... } do l[i] = g.env.require("fight").phase end return table.concat(l, " ") end
local function number(g) for i = 1, 8 do if line[i] == g then return i end end end
local function hit(a, b) -- a's bullets, as the engine would let them count
  local x, y = number(a), number(b)
  if not (a.fight and b.fight and a.fight >> (y - 1) & 1 == 1 and b.fight >> (x - 1) & 1 == 1) or b.beaten or clock < (b.safe or 0) then return false end
  b.beaten = x
  return true
end
local function score(g) local l = {} for _, e in ipairs(g.env.require("fight").standing()) do l[#l + 1] = e.id .. ":" .. e.p.kills .. "/" .. e.p.deaths end return table.concat(l, " ") end
local function group(n)
  fresh()
  local l = {}
  for i = 1, n do l[i] = new_game(({ "Ann", "Bob", "Cem", "Dee", "Eve", "Fay", "Gus", "Hal" })[i], true, i * 30, 5) end
  run(0.1)
  connect(table.unpack(l))
  return l
end
local function as_before(g) return g.money == 500 and #g.arms == 2 and g.arms[1][1] == 22 and g.arms[1][2] == 17 and g.arms[2][1] == 1 and not g.fight and not g.empty and g.control end
local function begin(l, goal)
  l[1].env.settings.set("goal", goal or 1)
  pick(l[1], "Fight each other", "Ask the others")
  until_(function() return l[2].env.require("fight").phase == "asked" end, 3)
  for i = 2, #l do press(l[i], "Y") end
  return until_(function() for _, g in ipairs(l) do if g.env.require("fight").phase ~= "fighting" then return false end end return true end, 30)
end
do
  local l = group(3)
  local a, b, c = l[1], l[2], l[3]
  a.cars[7], a.car = { model = 420, x = a.x, y = a.y, z = 10, h = 45 }, 7 -- Ann drives a taxi; Bob got out of his car and stands beside it
  b.cars[7], b.car = { model = 475, x = b.x, y = b.y, z = 10, h = 90 }, 7
  run(2)
  b.car, b.x = nil, b.x + 3
  local ax, bx, by = a.x, b.x, b.y
  pick(a, "Fight each other", "Ask the others")
  run(0.5)
  check(sees(b, "Ann invites you to a fight") and sees(b, "First to 5 kills") and sees(a, "Bob: asked"), "asked, with the rules")
  press(b, "Y") run(0.5)
  check(sees(a, "Bob: joins"), "who joins is seen")
  press(c, "N")
  check(until_(function() return fights(a, b) == "fighting fighting" end, 30), "who says no is left out: " .. fights(a, b, c))
  run(0.2)
  check(fights(c) == "free" and not c.fight and #c.arms == 2, "and nothing changes for them")
  check(not a.car and a.cars[7].hidden and a.cars[7].z > 800 and b.cars[7].hidden, "on foot, the own cars are out of the way")
  check(#a.arms == 5 and #b.arms == 5 and a.arms[1][1] == b.arms[1][1], "the same weapons for both")
  local function far(p, q) return math.sqrt((p.x - q.x) ^ 2 + (p.y - q.y) ^ 2) end
  check(far(a, b) >= 39 and far(a, b) <= 61, "apart from each other, not too far: " .. far(a, b) // 1 .. " m")
  check(a.fight == 2 and b.fight == 1 and a.empty and b.empty, "only those two can hurt each other, the streets are empty")
  pick(c, "Race to my map marker") c.marker = { 900, 700 } pick(c, "Race to my map marker") run(0.5)
  check(a.race.phase == "free" and b.race.phase == "free" and fights(a, b) == "fighting fighting", "a race asked for meanwhile is declined")
  c.env.require("race").leave() run(0.3)
  a.money, b.money = 900, 20
  check(hit(a, b), "a hit") run(0.5)
  check(sees(b, "Ann got you") and score(a) == "1:1/0 2:0/1" and score(a) == score(b), "one point, the same list in both: " .. score(a))
  check(not b.control, "down")
  local t = clock
  until_(function() return not b.beaten end, 10)
  check(clock - t >= 2500 and clock - t < 5500 and #b.arms == 5, "up again after " .. (clock - t) // 100 / 10 .. " s, with weapons")
  check(far(a, b) >= 34 and far(a, b) <= 61 and b.x <= a.x and b.looked, "near the other, out of sight: " .. far(a, b) // 1 .. " m")
  run(0.1)
  check(not hit(a, b) and sees(b, "Protected"), "nobody can be hurt right after it, and they know")
  run(0.2)
  check(a.guarded == 2, "the other sees the shield")
  b.safe = 0 run(0.3) -- has shot
  check(a.guarded == 0 and not sees(b, "Protected"), "gone with the first shot")
  local seen = {}
  for _ = 1, 30 do a.env.thread(function() local p = a.env.require("arena").away(a.env.require("fight")) seen[p.x // 1 .. " " .. p.y // 1] = true check(far(p, b) >= 25, "never beside somebody") end) run(0.1) end
  local n = 0 for _ in pairs(seen) do n = n + 1 end
  check(n >= 4, "not foreseeable: " .. n .. " places in 30")
  a.beaten = 0 run(0.5)
  check(score(b) == "1:1/1 2:0/1", "down without a killer: no points for anybody: " .. score(b))
  run(8)
  check(c.env.require("fight").phase == "free", "the third is still out of it")
  pick(c, "Fight each other", "Join a fight") run(0.5)
  check(sees(c, "A fight goes on"), "a fight that goes on can be joined") press(c, "Y")
  check(until_(function() return fights(c) == "fighting" end, 10), "in") run(0.5)
  check(score(a) == "1:1/1 2:0/1 3:0/0" or score(a) == "1:1/1 3:0/0 2:0/1", "with no points: " .. score(a))
  check(score(a) == score(b) and score(b) == score(c) and c.fight == 3 and a.fight == 6, "the same list for all three, all against all")
  run(3)
  for _ = 1, 4 do until_(function() return hit(c, b) end, 15) run(0.5) end
  check(score(a):find("3:4/0", 1, true) and fights(a) == "fighting", "four for the third")
  until_(function() return hit(c, a) end, 15) run(0.6)
  check(fights(a, b, c) == "over over over" and sees(c, "You have won") and sees(a, "Cem has won") and score(a) == score(b) and score(b) == score(c), "the fifth ends it, for all: " .. score(a))
  run(8)
  check(as_before(a) and as_before(b) and as_before(c) and math.abs(b.x - bx) < 1 and math.abs(b.y - by) < 1, "weapons, money and place as before")
  check(a.car == 7 and not a.cars[7].hidden and a.cars[7].z < 20 and math.abs(a.cars[7].x - ax) < 1 and not b.car and not b.cars[7].hidden and b.cars[7].z < 20, "Ann sits in her taxi again, Bob stands beside his car")
  press(b, "Y") run(1)
  check(fights(a, b, c) == "asked asking asked", "again: " .. fights(a, b, c))
  press(a, "Y") press(c, "Y")
  until_(function() return fights(a, b, c) == "fighting fighting fighting" end, 30) run(0.5)
  drop(a) run(1)
  check(fights(a, b, c) == "over fighting fighting" and b.fight == 4, "somebody leaves: the others go on") run(8)
  check(as_before(a), "who left has everything back")
  pick(b, "Leave the fight") run(6)
  check(fights(b, c) == "free over" and as_before(b) and as_before(c), "left alone: it is over, everything back")
end
do -- by time; messages that lie
  local l = group(4)
  check(begin(l, 4), "four, by time") run(1)
  local a, b, c, d = table.unpack(l)
  check(score(a) == "1:0/0 2:0/0 3:0/0 4:0/0", "nobody has anything")
  local id = a.env.require("fight").id
  local ch = d.env.multiplayer.channel("multiplayer-fight 1")
  for _, v in ipairs{ { "died", id, 1, 4 }, { "died", id, 5, 1 }, { "died", id, 1, 9 }, { "died", id, 1.5, 2 }, { "died", id + 1, 1, 2 }, { "go", id }, { "stop", id }, { "enter", id }, { "score", id, 900, 0 }, { "lineup", id, 4 }, { "died", id } } do ch.send(table.unpack(v)) end
  run(0.5)
  check(score(a) == "1:0/0 2:0/0 3:0/0 4:0/0" and fights(a, b, c) == "fighting fighting fighting", "what cannot be true changes nothing: " .. score(a))
  hit(a, b) run(0.5)
  for _ = 1, 5 do ch.send("died", id, 1, 1) end run(0.5)
  check(score(a) == score(c) and score(a):find("1:2/0", 1, true), "nobody falls five times at once: " .. score(a))
  d.env.multiplayer.channel("multiplayer-fight 1").send("invite", 7, 99, 1, 0, 0, 0, 0) run(0.2)
  check(until_(function() return fights(a, b, c) == "over over over" end, 310), "the time is up") run(0.3)
  check(sees(a, "You have won"), "the most kills win") run(8)
  check(as_before(a) and as_before(b) and as_before(c), "everything back")
end
do -- eight; the maker goes before it begins; a load in the middle
  local l = group(8)
  check(begin(l, 2), "eight")
  local apart = 1000
  for i = 2, 8 do for k = 1, i - 1 do apart = math.min(apart, math.abs(l[i].x - l[k].x) + math.abs(l[i].y - l[k].y)) end end
  check(apart > 4, "eight places at the start, the nearest two " .. apart // 1 .. " m apart")
  l[3].fight, l[3].arms = nil, { { 30, 5 } } run(1) -- another game was loaded: the engine ended it
  check(fights(l[3]) == "free" and #l[3].arms == 1 and l[3].arms[1][1] == 30, "another game loaded: nothing of the old one is put into it")
  pick(l[1], "End the fight") run(0.5)
  check(fights(l[1], l[2], l[8]) == "over over over", "the maker ends it for everybody") run(8)
  for _, i in ipairs{ 1, 2, 4, 5, 6, 7, 8 } do if not as_before(l[i]) then check(false, l[i].name .. " has everything back") end end
  l = group(3)
  pick(l[1], "Fight each other", "Ask the others") run(0.3) press(l[2], "Y") press(l[3], "Y")
  until_(function() return fights(l[2]) == "placing" end, 5) drop(l[1]) run(8)
  check(fights(l[2], l[3]) == "free free" and as_before(l[1]) and as_before(l[2]) and as_before(l[3]), "the maker has gone before it began: no fight, everything back")
end

do -- part of the game: there while connected, gone afterwards
  built_in = true
  local a, b, c = three()
  a.device = "pad"
  c.device = "touch"
  run(5)
  check(told(b, "Press [R] for races") and told(a, "Press [SELECT + UP] for races") and told(c, "Races: tap the two people at the top"), "it says once how to open it, for the keyboard, the controller and a finger")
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

 -- one game of several players at a time (multiplayer.begin)
do
  fresh()
  local a, b = new_game("Ann", true, 0, 0), new_game("Bob", true, 50, 50)
  connect(a, b)
  b.game_of = "capture-the-flag"
  press(a, "R") from_page(b)
  check(told(b, "No race: not now") and not b.env.ui.isOpen(), "another game goes on: no race menu")
  press(a, "Escape") run(0.3)
  pick(a, "Ready-made tracks", "San Fierro", "Down Mount") run(0.6)
  check(b.race.phase == "free" and a.game_of == a.env.mod.name, "who plays another game is not asked, and the race holds the place")
  b.game_of = nil
  press(a, "N") run(0.5)
  check(a.race.phase == "free" and a.game_of == nil, "given back when there is no race")
end

print(failed .. " failed")
return failed > 0 and 1 or 0

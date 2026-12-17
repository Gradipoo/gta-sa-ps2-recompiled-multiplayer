-- The rules of capture the flag, played by made-up players (tools/mode_check.py runs this after its own checks; what it offers: the top of
-- tests/race_mod/mode_check.lua).
local HOME, LYING = 0, 9
local function base(g, team) local s = g.race.state return s["bx" .. team], s["by" .. team] end
local function team(g) return g.race.people[slot(g)].team end
local function sides(l) -- { the players of team 1 }, { those of team 2 }
  local t = { {}, {} }
  for _, g in ipairs(l) do table.insert(t[team(g)], g) end
  return t[1], t[2]
end
local function far_away(l) for i, g in ipairs(l) do put(g, 60 + i * 5, 300) end run(0.3) end -- nobody near a flag
local function flag(g, t) return g.race.state["flag" .. t] end
local function points(g, t) return g.race.state["points" .. t] end

local l = group(4)
check(begin(l), "four begin")
local red, blue = sides(l)
check(#red == 2 and #blue == 2, "two and two")
local x1, y1 = base(l[1], 1)
local x2, y2 = base(l[1], 2)
local far = math.sqrt((x1 - x2) ^ 2 + (y1 - y2) ^ 2)
check(far >= 90 and far <= 180, string.format("the bases are %.0f m apart", far))
for _, g in ipairs(l) do
  local x, y = base(g, team(g))
  if math.abs(g.x - x) > 32 or math.abs(g.y - y) > 32 then check(false, g.name .. " starts at their own base") end
end
check(#l[1].signs >= 2, "both bases can be seen")

far_away(l)
put(blue[1], x1, y1) run(0.5)
check(flag(l[1], 1) == slot(blue[1]) and flag(red[2], 1) == slot(blue[1]), "touch their flag: you have it, and everybody knows")
check(sees(blue[1], "Bring the flag to your base") and sees(red[1], "has your flag") and sees(blue[2], "has their flag"), "everybody reads what to do")
check(sees(blue[1], "Drop the flag") and not sees(red[1], "Drop the flag"), "the one who has it can drop it")
put(red[1], x2, y2) run(0.5) -- both flags are away
put(blue[1], x2, y2) put(red[1], 200, 300) run(0.5)
check(points(l[1], 2) == 0 and flag(l[1], 1) == slot(blue[1]), "no point while the own flag is away")
press(red[1], "N") run(0.2)
check(flag(l[1], 2) == LYING, "dropped with the button")
run(1) put(blue[2], 200, 300) run(0.4)
check(flag(l[1], 2) == HOME, "touched by its own team: home again")
run(0.3)
check(points(l[1], 2) == 1 and points(red[2], 2) == 1 and flag(l[1], 1) == HOME, "now it counts: a point, and the flag is home")
check(told(red[1], "A point for team Blue"), "everybody is told")

far_away(l)
put(blue[1], x1, y1) run(0.4)
put(blue[1], 10, 200) run(0.1)
shot(blue[1], red[1]) run(0.5)
check(flag(l[1], 1) == LYING and math.abs(l[1].race.state.y1 - 200) < 1, "who falls loses the flag there")
run(1) put(blue[2], 10, 200) run(0.4)
check(flag(l[1], 1) == slot(blue[2]), "another one of the team takes it up")
blue[2].cars[77] = { model = 411, x = 10, y = 200, z = 10, h = 0 } blue[2].car = 77 run(0.4)
check(flag(l[1], 1) == LYING, "nobody carries it in a car")
blue[2].car = nil
put(blue[2], 60, 320) run(25)
check(flag(l[1], 1) == LYING, "it lies there for a while")
run(6)
check(flag(l[1], 1) == HOME, "after 30 seconds it goes home")
run(3)
check(blue[1].beaten == nil and math.abs(blue[1].x - x2) < 35 and math.abs(blue[1].y - y2) < 35, "who fell stands at their own base again")

far_away(l)
put(blue[1], x1, y1) run(0.4)
local alone = blue[1]
put(alone, 20, 250) run(0.2)
drop(alone) run(0.5)
local left = {} for _, g in ipairs(l) do if g ~= alone then left[#left + 1] = g end end
check(flag(left[1], 1) == LYING and same_state(left), "who has it loses the connection: it lies there")
put(red[1], 20, 250) run(0.4)
for _ = 1, 3 do
  put(red[1], x2, y2) run(0.4)
  put(red[1], x1, y1) run(0.4)
  far_away(left) run(0.2)
end
check(until_(function() return all(left, "over") end, 3) and left[1].race.winner == 1, "three points: it is over, and team 1 has won")
run(0.1)
check(not left[1].big and not left[2].big, "no large words over the table")
check(points(left[1], 1) == 3, "3 : 1")
run(10)
for _, g in ipairs(left) do check(as_before(g), g.name .. " has everything back") end

l = group(2)
check(begin(l), "two can play too")
local a, b = l[1], l[2]
drop(b) run(1)
check(a.race.phase == "over", "a team is empty: it is over")

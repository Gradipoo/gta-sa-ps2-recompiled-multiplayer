-- Fights: what each phase of fight.lua does in the world, the menu, the buttons. main.lua calls press(), tick() and draw(); while no fight is asked
-- for or runs, they do nothing.
local fight, arena, paint = require("fight"), require("arena"), require("fight_screen")
local race, stage, screen, menu, words = require("race"), require("stage"), require("screen"), require("menu"), require("words")
local T, K = words.text, words.key
local M = {}
fight.places = #arena.PLACES

local DOWN, TABLE = 3000, 30000 -- ms: to lie there; the table at the end
local before, moving = "free", false -- the phase a moment ago; a thread moves this player about
local fallen, over, against           -- { by =, at = } while down; when the table goes away; whom this player can hurt, as a text
local health, hurt = 0, 0             -- as of the last picture; when it last went down
local streets = 0
local protected = false               -- the others were told that nobody can hurt this player now

local function place_name(n) return n == fight.HERE and T"Here" or T(arena.PLACES[n].name) end
function M.busy() return fight.phase ~= "free" or moving or arena.kept() end
function M.other() return false end -- main.lua: another mode is the game that goes on
function M.phase() return fight.phase end
M.leave = fight.leave
function M.refuse() if fight.phase == "asked" then fight.answer(false) elseif fight.phase == "asking" then fight.cancel() end end
function fight.elsewhere() return M.other() or race.phase ~= "free" and (race.phase ~= "finished" or race.bound()) end
function M.taken() -- no time for a race; the table of a fight that is over is no reason
  if fight.phase == "over" and not M.held() then fight.leave() end
  return M.busy()
end

-- ---- the menu ----
function M.menu(at)
  if ui.isOpen() then return end
  if moving then return end
  if fight.phase ~= "free" and fight.phase ~= "over" then
    local rows = { { T"Go on", function() end }, { T"Leave the fight", fight.give_up } }
    if fight.owner == fight.me then rows[3] = { T"End the fight for everybody", fight.cancel } end
    return menu.show(T"Fight", rows)
  end
  if race.phase ~= "free" then
    if race.phase ~= "finished" or race.bound() then return end
    race.leave()
  end
  local goal, arms, place = settings.get("goal"), settings.get("arms"), settings.get("place")
  menu.show(T"Fight", {
    { T"Ask the others", function() M.propose(goal, arms, place) end },
    { T"Until", function() settings.set("goal", goal % #fight.GOALS + 1) M.menu(2) end, nil, fight.goal_text(goal) },
    { T"Weapons", function() settings.set("arms", arms % #fight.ARMS + 1) M.menu(3) end, nil, T(fight.ARMS[arms]) },
    { T"Place", function() settings.set("place", (place + 1) % (#arena.PLACES + 1)) M.menu(4) end, nil, place_name(place) },
    { T"Join a fight that goes on", function()
      fight.hello()
      timer.after(2000, function() if fight.phase == "free" then hud.toast(T"No fight goes on") end end)
    end },
  }, nil, at)
end
function M.propose(goal, arms, place)
  local why = stage.busy() or (M.held() or M.other()) and K"not now"
  if why then return hud.toast(T("No fight: %s", T(why))) end
  local x, y, z = player.position()
  fight.propose(goal, arms, place, x, y, z - 1) -- the ground below them
end

function M.press(what) -- true: it was for a fight
  local phase = fight.phase
  if phase == "free" then return moving end
  if what == "menu" then
    if phase == "asked" then hud.toast(T"Answer the invitation first") elseif phase == "fighting" or phase == "joined" or phase == "asking" then M.menu()
    elseif phase == "over" and not M.held() then fight.leave() return not multiplayer.active() end
  elseif phase == "asked" then
    local why = what == "yes" and (stage.busy() or M.held() and K"not now")
    if why then hud.toast(T("You cannot join: %s", T(why))) else fight.answer(what == "yes") end
  elseif phase == "asking" then
    if what == "yes" then fight.start_now() else fight.cancel() end
  elseif phase == "joined" then
    if what == "no" then fight.give_up() end
  elseif phase == "over" then
    if what == "no" then fight.leave()
    elseif what == "yes" and not M.held() and multiplayer.active() then
      M.propose(fight.goal, fight.arms, fight.place)
    end
  end
  return true
end
function M.held() return moving or arena.kept() end -- this player is not yet back where they were

-- ---- what each phase does ----
local function thread_of(fn) -- one at a time; the rest waits in `before`
  moving = true
  thread(function() fn() moving = false end)
end
local function same(id) return fight.id == id and (fight.phase == "placing" or fight.phase == "fighting") end

local enter = {}
function enter.asked()
  menu.close()
  if race.phase == "finished" then race.leave() end -- its table; the player is back where they were before the answer
  stage.sound(stage.PASS)
end
function enter.placing()
  menu.close()
  against, fallen, over = nil, nil, nil
  local id, late = fight.id, fight.late
  thread_of(function()
    local why = stage.busy() -- since the answer they may have died, or gone in somewhere
    if not why then
      arena.keep()
      if multiplayer.fight({}) then stage.keep() else why = K"not now" arena.forget() end
    end
    if why then
      hud.toast(T("You cannot fight: %s", T(why)))
      return fight.give_up()
    end
    local all = 0
    for _ in pairs(fight.people) do all = all + 1 end
    local slot = fight.people[fight.me] and fight.people[fight.me].slot
    arena.arm(fight.arms)
    if not same(id) then return end -- tick() gives everything back
    arena.go(fight, late and arena.away(fight) or arena.first(fight, slot or 1, all))
    multiplayer.revive(late and fight.SAFE or 0)
    protected = late or false
    if not same(id) then return end
    if late then player.setControl(true) end
    fight.in_place()
  end)
end
function enter.countdown() player.setControl(false) end
function enter.fighting()
  health = 100
  player.setControl(true)
  stage.sound(stage.GO)
end
function enter.over()
  menu.close()
  over = game.ms() + TABLE
  player.setControl(false)
  stage.sound(stage.GO)
end

local function stand_up(id)
  thread_of(function()
    arena.arm(fight.arms)
    if not same(id) then return end
    arena.go(fight, arena.away(fight))
    fallen, health = nil, 100
    multiplayer.revive(fight.SAFE)
    protected = true
    fight.protected(true)
    if same(id) then player.setControl(true) end
  end)
end

local ACTIVE = { placing = true, ready = true, countdown = true, fighting = true }
local ticked, wait_until = nil, 0
function M.tick(now)
  if fight.phase == "free" and before == "free" and not arena.kept() then return end
  fight.tick(now)
  local phase = fight.phase
  if phase ~= before then
    if enter[phase] then enter[phase]() end
    before, wait_until = phase, phase == "over" and now + 4000 or 0 -- a moment to see how it ended
  end
  if phase == "countdown" then
    local n = math.ceil((fight.goAt - now) / 1000)
    if n ~= ticked and n > 0 then ticked = n stage.sound(stage.TICK) end
  else
    ticked = nil
  end
  if not arena.kept() then
    if phase == "over" and over and now > over then fight.leave() end
    return
  end

  if multiplayer.active() and now > streets then streets = now + 1000 multiplayer.emptyStreets(true) end
  if not moving and not multiplayer.fighting() then -- another game was loaded: nothing of this one is left
    arena.forget()
    stage.forget()
    multiplayer.emptyStreets(false)
    return fight.give_up()
  end
  if phase == "fighting" then
    local l = fight.others()
    local safe = fight.safe(now)
    local text = table.concat(l, " ") .. "/" .. table.concat(safe, " ")
    if text ~= against then against = text multiplayer.fight(l, safe) end
    if protected and not moving and multiplayer.protected() == 0 then
      protected = false
      fight.protected(false)
    end
    local by = multiplayer.fallen()
    if by and not fallen then
      fallen = { by = by, at = now }
      menu.close()
      fight.down(by)
      thread_of(arena.lie_down)
    elseif fallen and not moving and now > fallen.at + DOWN then
      stand_up(fight.id)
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

function M.draw(now) -- true: the screen is the fight's
  local phase = fight.phase
  if phase == "free" then return false end
  if phase == "asked" then paint.asked(fight, place_name(fight.place), fight.time_left(now))
  elseif phase == "asking" then if not ui.isOpen() then paint.asking(fight, place_name(fight.place), fight.time_left(now)) end
  elseif phase == "joined" then screen.waiting(T"You are in. The fight starts soon ...", { { "no", T"Leave" } })
  elseif phase == "placing" or phase == "ready" then screen.waiting(T"To the fight ...")
  elseif phase == "countdown" then screen.count(fight.goAt - now)
  elseif phase == "fighting" then
    local own = multiplayer.active() and multiplayer.player(multiplayer.id())
    local h = own and own.health or health
    if h < health then hurt = now end
    health = h
    if not (fallen and screen.view()) then paint.fighting(fight, now, math.max(0, 1 - (now - hurt) / 350)) end -- (with fingers both are in one place)
    if fallen then paint.down(fight, fallen.by, fallen.at + DOWN - now) elseif now - fight.goAt < 1000 then screen.count(fight.goAt - now)
    elseif multiplayer.protected() > 0 then paint.protected(multiplayer.protected() / fight.SAFE) end
  elseif not ui.isOpen() then
    paint.results(fight, not M.held() and multiplayer.active())
  end
  return true
end

-- ---- people come and go ----
M.hello, M.left = fight.hello, fight.left
function M.connected() fight.has = {} fight.hello() end
M.disconnected = fight.disconnected

return M

-- King of the hill: the smallest complete multiplayer mode. Copy this folder, give it a new name, and change it.
-- The game asks the others, brings everybody there, counts down, shows points and time, and gives everybody back what they had. You write only the rules.

local mode = require("lib/mode")
local K = mode.K                -- K"..." marks a text that can be translated (see words_de.lua)
local SIZE = 8                  -- metres: how large the hill is

-- 1. What your game is.
local hill = mode.new{
  name = K"King of the hill",
  about = K"Stand on the hill alone to get points",
  points = { 30, 60, 120 },     -- choices in the menu: who has so many points first has won
  minutes = { 5, 10 },          -- or whoever has the most when the time is up
  arms = true,                  -- the players can hurt each other, and the weapons can be chosen. Without this line nobody can hurt anybody

  -- What everybody has to know: name = { at the start, lowest, highest }. Whole numbers, or with .0 for numbers such as places.
  state = {
    king = { 0, 0, 8 },         -- the number of the player on the hill, 0: nobody
    x = { 0.0, -3500.0, 3500.0 },
    y = { 0.0, -3500.0, 3500.0 },
    z = { 0.0, -500.0, 1500.0 },
  },
}

-- 2. One player's game is the referee: only there run prepare() and referee(). What the referee sets, all the others get.
function hill.prepare()         -- once, before the start
  local x, y, z = mode.centre() -- where the player stood who started the game
  mode.set{ x = x, y = y, z = z }
end

local next_point = 0
function hill.referee(now)      -- ten times a second; now: milliseconds
  if now < next_point then return end
  next_point = now + 1000
  local s = mode.state
  local there = {}
  for _, n in ipairs(mode.people()) do -- the numbers of all who play
    if mode.near(n, s.x, s.y, s.z, SIZE) then there[#there + 1] = n end
  end
  local king = #there == 1 and there[1] or 0 -- two of them: nobody is king
  mode.set{ king = king }
  if king > 0 then mode.add_points(king, 1) end
end

-- 3. In everybody's game.
function hill.changed(name, new) -- the referee has changed something
  if name == "king" and new == mode.me() then mode.sound(true) end
end

function hill.lines()            -- what stands at the top of the screen
  local king = mode.state.king
  if king == 0 then return { mode.T"Nobody is king" } end
  return { mode.T("King: %s", mode.name(king)) }
end

function hill.draw()             -- for every picture: only drawing in here
  local s = mode.state
  hud.mark(s.x, s.y, s.z + 2, mode.T"The hill", mode.GOLD)
  mode.dot("hill", s.x, s.y, s.z, mode.GOLD)
end

mode.run()

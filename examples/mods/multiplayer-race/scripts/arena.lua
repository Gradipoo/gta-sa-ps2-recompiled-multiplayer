-- The places of the fights. Weapons, standing up again and what the player carried before: modes/lib/arena.lua.
local K = require("words").key
local M = require("lib/arena")

-- The ready places. All of them have streets or yards between walls; the spots to stand up are found on the game's own road map (spots()), so a
-- place is one point. Every player sends the number, so add new ones at the end.
M.PLACES = {
  { name = K"Los Santos docks", 2490, -2490, 13.6 },
  { name = K"San Fierro docks", -1720, 20, 3.5 },
  { name = K"Dillimore, a small town", 700, -520, 16.3 },
}

return M

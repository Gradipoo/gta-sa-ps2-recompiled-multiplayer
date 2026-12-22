-- The cars of a race: everybody gets the same one, and who makes the race chooses it. Only vehicles of the game itself, so that everybody has them.
-- Between the games travels the number of the model, and what is not in this list is not taken. The names are also in mod.ini (the setting `car`).
local ready, K = require("tracks"), require("words").key
local M = {}

M.KINDS = {
  { name = K"Fast", { "Infernus", 411 }, { "Turismo", 451 }, { "Cheetah", 415 }, { "Bullet", 541 }, { "Banshee", 429 } },
  { name = K"Sport", { "Sultan", 560 }, { "Elegy", 562 }, { "Jester", 559 }, { "Comet", 480 } },
  { name = K"Muscle", { "Buffalo", 402 }, { "Phoenix", 603 }, { "Sabre", 475 }, { "Clover", 542 } },
  { name = K"Off-road", { "Sandking", 495 }, { "Mesa", 500 }, { "Rancher", 489 }, { "BF Injection", 424 } },
  { name = K"Bikes", { "Sanchez", 468 }, { "NRG-500", 522 }, { "PCJ-600", 461 }, { "FCR-900", 521 } },
  { name = K"Fun", { "Kart", 571 }, { "Caddy", 457 }, { "Hotknife", 434 }, { "Monster", 444 } },
}
local names, models = {}, {}
for _, kind in ipairs(M.KINDS) do
  for _, car in ipairs(kind) do names[car[2]], models[car[1]] = car[1], car[2] end
end

function M.name(model) return math.type(model) == "integer" and names[model] or nil end -- nil: not one of the list
local function own(code) return ready[code] and ready[code].car end -- a track that wants its own: the mountain goes down by bike
M.of_track = own
-- what a race on this track begins with; chosen: the name this player chose last, nil for somebody who was told nothing
function M.first(code, chosen) return models[own(code) or chosen] or models.Sultan end

return M

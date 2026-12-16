-- The texts in the player's language: the one the game's menus use (game.language), asked each time, so a change shows at once. The English
-- text is the key; what a language lacks, a language without a file, and a game without game.language show English. Only for the screen:
-- nothing that goes to the other players passes through here.
local M = {}
local IN = { de = require("words_de"), es = require("words_es"), fr = require("words_fr"), ["pt-BR"] = require("words_pt_BR"), tr = require("words_tr") }

-- text("%s of %d", "1st", 8): the translation, with the values put in. A text without a translation (a player's name) comes back as it is
function M.text(english, ...)
  local words = game.language and IN[game.language()]
  local s = words and words[english] or english
  return select("#", ...) > 0 and string.format(s, ...) or s
end
-- marks a text that is kept and shown later with text(); tools/race_mod_check.py looks for both
function M.key(english) return english end

return M

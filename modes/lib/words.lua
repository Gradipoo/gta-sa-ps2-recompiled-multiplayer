-- The texts in the player's language: the one the game's menus use (game.language), asked each time, so a change shows at once. The English
-- text is the key; what a language lacks, and a language without a file, show English. First the game's own words_de.lua (es, fr, pt_BR, tr ...),
-- then the words that all games share (lib/words_de.lua). Only for the screen: a message to the other players is numbers, never a text.
local M = {}

local function file(name) -- a list of words, or an empty one: not every game has every language
  local ok, words = pcall(require, name)
  if ok then return words end
  if not tostring(words):find("not found", 1, true) then error(words, 0) end -- it is there, with a mistake in it
  return {}
end
local lists = {}
local function words_of(code)
  if not lists[code] then
    local name = "words_" .. code:gsub("%-", "_")
    lists[code] = { file(name), file("lib/" .. name) }
  end
  return lists[code]
end

-- text("%s of %d", "1st", 8): the translation, with the values put in. A text without a translation (a player's name) comes back as it is
function M.text(english, ...)
  local code, s = game.language(), english
  if code ~= "en" then
    local l = words_of(code)
    s = l[1][english] or l[2][english] or english
  end
  return select("#", ...) > 0 and string.format(s, ...) or s
end
-- marks a text that is kept and shown later with text(); tools/mode_check.py looks for both
function M.key(english) return english end

return M

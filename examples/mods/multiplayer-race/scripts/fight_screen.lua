-- What a fight writes on the screen, in the races' style (modes/lib/screen.lua has the boxes, the buttons and the keys). Only drawing in here.
local screen, words = require("screen"), require("words")
local T, K = words.text, words.key
local M = {}
local GOLD, WHITE, GREY, RED = 0xFFB45C, 0xF7F2EC, 0xB0A69F, 0xFF6A5A

local function me(fight) return fight.me or multiplayer.id() or 1 end
local function clock(ms) return string.format("%d:%02d", ms // 60000, ms // 1000 % 60) end
local function about(fight, place) return fight.goal_text(fight.goal) .. "   " .. T(fight.ARMS[fight.arms]) .. "   " .. place end

function M.asked(fight, place, left)
  screen.box("fight asked", {
    { fight.late and T"A fight goes on: you can still join" or T("%s invites you to a fight", fight.name(fight.owner)), 18, GOLD },
    { about(fight, place), 14 },
    { T"You get everything back afterwards", 12, GREY },
    { T("%d s", left // 1000), 12, GREY },
  }, { { "yes", T"Join" }, { "no", T"No" } })
end
function M.asking(fight, place, left)
  local l = { { about(fight, place) .. "   " .. T("%d s", left // 1000), 16, GOLD } }
  for n = 1, fight.MOST do
    local p = fight.people[n]
    if p and n ~= me(fight) then l[#l + 1] = { p.waiting and T("%s: asked ...", fight.name(n)) or T("%s: joins", fight.name(n)), 14, p.waiting and GREY or WHITE } end
  end
  screen.box("fight asking", l, { { "yes", T"Start now" }, { "no", T"Cancel" } })
end

-- The list: on the right below the money; with touch controls one line at the top, a tap on it opens the menu. flash: 0 to 1, just been hit
function M.fighting(fight, now, flash)
  if flash > 0 then hud.tint({ 200, 20, 10, 70 * flash }) end
  local touch = screen.view()
  local order, mine, place = fight.standing(), nil, nil
  for i, e in ipairs(order) do if e.id == me(fight) then mine, place = e.p, i end end
  if not mine then return end
  local left = fight.clock(now)
  local most = fight.limit()
  if touch then
    local first = order[1].id == me(fight) and order[2] or order[1]
    return screen.line(T("Kills: %d", mine.kills) .. (most and " / " .. most or ""), (left and clock(left) .. "   " or "") .. (first and fight.name(first.id) .. " " .. first.p.kills or ""), "fighting")
  end
  local rows = {}
  for i, e in ipairs(order) do
    local p = multiplayer.player(e.id)
    rows[i] = { fight.name(e.id), tostring(e.p.kills), p and p.colour or GREY, e.p.out and GREY or e.id == me(fight) and GOLD or WHITE }
  end
  screen.list(left and clock(left) or fight.goal_text(fight.goal), rows, screen.key("menu") .. " " .. T"Leave or end the fight")
end
function M.down(fight, by, left)
  local l = { { by > 0 and T("%s got you", fight.name(by)) or T"You are down", 20, RED } }
  if left > 0 then l[2] = { T("Back in %d s", math.ceil(left / 1000)), 14 } end
  screen.box("fight down", l)
end

M.protected = screen.protected

function M.results(fight, can_again)
  local order = fight.standing()
  local first = order[1].id
  local l = { { fight.draw() and T"A draw" or first == me(fight) and T"You have won" or T("%s has won", fight.name(first)), 20, GOLD }, { T"Kills / deaths", 12, GREY } }
  for i, e in ipairs(order) do
    l[#l + 1] = { string.format("%d   %s   %d / %d", i, fight.name(e.id), e.p.kills, e.p.deaths) .. (e.p.out and "   " .. T"(out)" or ""), 16, e.id == me(fight) and WHITE or GREY }
  end
  screen.box("fight results", l, can_again and { { "yes", T"Again" }, { "no", T"Close" } } or { { "no", T"Close" } })
end

return M

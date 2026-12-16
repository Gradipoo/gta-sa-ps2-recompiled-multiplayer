-- "Make a track": drive, and drop a checkpoint with a key.
local track, store, screen, words = require("track"), require("store"), require("screen"), require("words")
local T, K = words.text, words.key
local M = { on = false }
local NEAR, ROUND = 15, 80 -- metres: closer than this to the last one is a slip; a last checkpoint this near to the start can be a lap

local start, points, dots = nil, {}, {}

function M.count() return start and #points or -1 end -- -1: not even a start line

local function dot(p, colour) dots[#dots + 1] = map.addBlip(p.x, p.y, p.z, colour, 2) or false end
local function undot() local d = table.remove(dots) if d then map.removeBlip(d) end end

function M.begin() M.on, start, points = true, nil, {} end
function M.close()
  M.on, start, points = false, nil, {}
  while #dots > 0 do undot() end
end

function M.add()
  local car = player.vehicle()
  local x, y, z
  if car then x, y, z = vehicle.position(car) else x, y, z = player.position() end
  if not x then return end
  if player.interior() ~= 0 then return hud.toast(T"A track must be outdoors") end
  local p = { x = x, y = y, z = world.groundZ(x, y, z + 1) }
  if p.z == 0 or math.abs(p.z - z) > 5 then p.z = z - 1 end
  if not start then
    p.h = (car and vehicle.heading(car) or player.heading()) % 360
    start = p
    return dot(p, 0x60FF60)
  end
  if track.flat(points[#points] or start, p) < NEAR then return hud.toast(T"Too close to the last one") end
  if #points >= track.MAX_POINTS - 1 then return hud.toast(screen.how("menu", K"That is enough: press %s to save", K"That is enough: tap %s", K"Save")) end
  points[#points + 1] = p
  dot(p, 0xFFC040)
end

function M.undo()
  if #points > 0 then table.remove(points) elseif start then start = nil else return end
  undot()
end

function M.can_save() return start ~= nil and #points > 0 end
function M.can_go_round() return #points > 1 and track.flat(points[#points], start) < ROUND end
function M.save(round)
  local t = { start = start, points = points, laps = 1, closed = round or nil }
  if round then
    if track.flat(points[#points], start) < NEAR then table.remove(points) end
    points[#points + 1] = { x = start.x, y = start.y, z = start.z }
  end
  local why = track.wrong(t)
  if why then return hud.toast(T("Not saved: %s", T(why))) end
  local n
  n, why = store.save(t)
  if not n then return hud.toast(T("Not saved: %s", T(why))) end
  hud.toast(T("Saved as My track %d", n))
  M.close()
  return n
end

return M

-- The player's own tracks and best times, in the mod's save/ folder. A track is a small text file (save/track1.txt ...), so it can be
-- given to a friend, and a line "name Harbour run" in it gives it a name.
local track, words = require("track"), require("words")
local T, K = words.text, words.key
local M = { PLACES = 20 }

local function path(n) return "save/track" .. n .. ".txt" end

function M.write(t)
  local l = { "track 1", "closed " .. (t.closed and 1 or 0), string.format("start %.1f %.1f %.1f %.1f", t.start.x, t.start.y, t.start.z, t.start.h) }
  for _, p in ipairs(t.points) do l[#l + 1] = string.format("point %.1f %.1f %.1f", p.x, p.y, p.z) end
  return table.concat(l, "\n") .. "\n"
end

function M.parse(text) -- a track, or nil and why
  if not text:find("^track 1%s") then return nil, K"not a track" end
  local t = { points = {}, laps = 1 }
  for line in text:gmatch("[^\r\n]+") do
    local word, rest = line:match("^(%a+)%s+(.-)%s*$")
    local v = {}
    for s in (rest or ""):gmatch("%S+") do v[#v + 1] = tonumber(s) end
    if word == "closed" then t.closed = v[1] == 1 or nil
    elseif word == "name" then t.name = rest:sub(1, 30)
    elseif word == "start" then t.start = { x = v[1], y = v[2], z = v[3], h = v[4] }
    elseif word == "point" and #t.points <= track.MAX_POINTS then t.points[#t.points + 1] = { x = v[1], y = v[2], z = v[3] } end
  end
  local why = track.wrong(t)
  if why then return nil, why end
  return t
end

function M.load(n)
  local text = fs.read(path(n))
  if not text or text == "" then return nil end -- an empty file is a place that was cleared
  local t, why = M.parse(text)
  if not t then log("track " .. n .. ": " .. why) return nil end
  t.number = n
  return t
end
function M.title(t) return t.name or T("My track %d", t.number) end

function M.all()
  local l = {}
  for n = 1, M.PLACES do l[#l + 1] = M.load(n) end
  return l
end

function M.save(t) -- the number it got, or nil and why
  for n = 1, M.PLACES do
    local there = fs.read(path(n))
    if not there or there == "" then
      local ok, why = fs.write(path(n), M.write(t))
      if not ok then log("a track was not saved: " .. tostring(why)) return nil, K"the file could not be written" end
      return n
    end
  end
  return nil, T("all %d places are taken", M.PLACES)
end

function M.clear(n) return fs.write(path(n), "") end

-- best times: "checksum laps milliseconds" a line
local BEST = "save/best.txt"
local function key(t) return track.sum(t) .. " " .. t.laps end
local function times()
  local all, order = {}, {}
  for k, ms in (fs.read(BEST) or ""):gmatch("(%d+ %d+) (%d+)") do
    if not all[k] then order[#order + 1] = k end
    all[k] = math.tointeger(tonumber(ms))
  end
  return all, order
end
function M.best(t) return (times())[key(t)] end
function M.note(t, ms) -- true: a new best time
  local all, order = times()
  local k = key(t)
  if all[k] and all[k] <= ms then return false end
  if not all[k] then order[#order + 1] = k end
  all[k] = ms
  local l = {}
  for i = math.max(1, #order - 199), #order do l[#l + 1] = order[i] .. " " .. all[order[i]] end
  fs.write(BEST, table.concat(l, "\n") .. "\n")
  return true
end

return M

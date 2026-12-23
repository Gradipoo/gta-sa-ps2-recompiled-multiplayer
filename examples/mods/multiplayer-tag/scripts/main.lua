-- multiplayer-tag: the host decides who is "it" and tells everybody; every game only draws what it was told.
local REACH, SAFE = 2.5, 3000 -- metres; ms nobody can be tagged after a change
local it, since, mine = 0, 0, 0 -- it: a player's number, 0: no round

local function set(n)
  if it ~= n then since = game.ms() end
  if it == 0 then mine = 0 end
  it = n
end

-- the host's word; from anybody else it is not believed
multiplayer.on("it", function(from, n)
  if from ~= 1 or math.type(n) ~= "integer" or n < 0 or n > 4 then return end
  set(n)
end)

local function tell(n)
  set(n)
  multiplayer.send("it", n)
end

keys.on("Keypad 7", function()
  if not multiplayer.active() then return hud.toast("Tag: start a multiplayer game first") end
  if not multiplayer.isHost() then return hud.toast("Tag: the host starts the round") end
  if it ~= 0 then return tell(0) end
  local all = multiplayer.players()
  if #all < 2 then return hud.toast("Tag: nobody else is here") end
  tell(all[math.random(#all)].id)
end)

events.on("player_joined", function(n)
  if multiplayer.isHost() then multiplayer.sendTo(n, "it", it) end
end)
events.on("player_left", function(n)
  if multiplayer.isHost() and n == it then tell(0) end
end)
events.on("multiplayer_ended", function() set(0) end)

-- the host looks four times a second who was touched
timer.every(250, function()
  if it == 0 or not multiplayer.isHost() or game.ms() - since < SAFE then return end
  local a = multiplayer.player(it)
  if not a or not a.x then return end
  for _, b in ipairs(multiplayer.players()) do
    if b.id ~= it and b.x and b.interior == a.interior and world.distance(a.x, a.y, a.z, b.x, b.y, b.z) < REACH then
      return tell(b.id)
    end
  end
end)

local before = game.ms()
events.on("frame", function()
  local now = game.ms()
  local me = it ~= 0 and it == multiplayer.id()
  if me then mine = mine + (now - before) end
  before = now
  if it == 0 then return end
  local p = multiplayer.player(it)
  hud.text(320, 24, me and "You are it!" or (p and p.name or "?") .. " is it", 20, 0xFFFFFF, { align = "center" })
  hud.text(320, 46, string.format("your time: %.0f s", mine / 1000), 13, 0xFFFFFF, { align = "center" })
end)

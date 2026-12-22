-- photo-camera (API 0.7): P puts a fixed camera in front of the player looking at them, P again gives it back.
-- U lifts the camera a metre each press while it is on. Controller: Select + Left and Select + Right; touch controls: two buttons at the top.
local on, lift = false, 0

local function place()
  local px, py, pz = player.position()
  local cx, cy, cz = world.offsetFromPlayer(0, 6, 1.5 + lift)
  if not cx then return end
  camera.setFixed(cx, cy, cz, px, py, pz + 0.6) -- look at about chest height
end

local function toggle()
  on = not on
  if on then lift = 0; place() else camera.restore() end
  hud.toast(on and "photo camera on" or "photo camera off")
end

local function raise()
  if not on then return end
  lift = (lift + 1) % 5
  place()
end

keys.on("P", toggle)
keys.on("U", raise)
local held = {}
events.on("frame", function()
  for button, act in pairs({ left = toggle, right = raise }) do
    local now = pad.chord(button)
    if now and not held[button] then act() end
    held[button] = now
  end
  local device = pad.device()
  if device == "touch" then
    local finger, top = hud.finger()
    hud.button(325, top + 6, 90, finger, on and "Camera off" or "Camera", toggle, { id = "camera" })
    if on then hud.button(425, top + 6, 90, finger, "Raise", raise) end
  elseif on then
    local exit, up = "P", "U"
    if device == "pad" then
      local select = pad.label("chord") .. " + "
      exit, up = select .. pad.label("left"), select .. pad.label("right")
    end
    hud.text(320, 20, "PHOTO CAMERA   " .. exit .. ": exit   " .. up .. ": raise", 16, 0xFFFFFF, { align = "center" })
  end
end)

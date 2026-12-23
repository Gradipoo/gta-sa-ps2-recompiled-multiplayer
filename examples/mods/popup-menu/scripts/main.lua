-- popup-menu: O opens a list menu (ui.menu). Up / Down and Enter choose, Backspace closes.
-- With a controller Select + Down opens it, with touch controls the "Menu" button at the top (API 0.7).
-- No .fxt is needed: the menu is drawn by the port. The same menu works with the D-pad and Cross / Circle, and with a finger.
local weather_id = 0

local actions = {
  function() world.spawnVehicle(411) end,                                  -- Infernus in front of you
  function() player.giveWeapon(31, 200); player.giveWeapon(22, 100) end,  -- M4 and pistol
  function() weather_id = (weather_id + 1) % 8; weather.set(weather_id) end, -- next weather type
  function() player.setHealth(100); player.addArmour(100) end,             -- full health and armour
}

local items = { "Spawn an Infernus", "M4 and pistol", "Next weather", "Full health and armour" }

local function open()
  if ui.isOpen() then return end
  ui.menu("Menu", items, function(i)
    actions[i]()
    hud.print("Done.", 1500) -- free text, no text key needed
    return i == 3            -- the weather entry keeps the menu open so you can step through the types
  end)
end

keys.on("O", open)
local held = false
events.on("frame", function()
  local now = pad.chord("down") -- asked in every frame, so the game does not get the two buttons
  if now and not held then open() end
  held = now
  if pad.device() == "touch" and not ui.isOpen() then
    local finger, top = hud.finger()
    hud.button(225, top + 6, 90, finger, "Menu", open)
  end
end)

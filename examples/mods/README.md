# Example mods

Small Lua mods that use only the public script API (docs/MODS.md "Scripts"). `multiplayer-race` needs API 0.8 (modes); `popup-menu` and `photo-camera` need API 0.7 (controller and touch buttons); `multiplayer-tag` needs API 0.6 (`multiplayer`); `stunt-timer` needs API 0.5 (`vehicle.isInAir`, timers); `settings-gauge` needs API 0.4; `speedometer` needs API 0.3
(drawing); the others run on 0.2 too. Copy a folder into your mods folder, then
`mods reload` and `lua reload` (or restart). Each folder has its own README.

- `hello-lua`: spawn a car, give a pistol, speed toast, `require`, a save file.
- `lua-events`: what happens to the player (vehicle, weapon, wanted level, money, death) as events, plus a status hotkey.
- `popup-menu`: O opens a list menu (`ui.menu`), Up / Down and Enter choose; with a controller Select + Down, with touch controls a button.
- `car-cycler`: `[` `]` pick a car model, Home spawns it, End removes it.
- `saved-spot`: `,` saves your position to a file, `.` teleports back.
- `speedometer`: a speed gauge (number and bar) drawn on the HUD while driving, km/h or mph.
- `stunt-timer`: air time of every jump and the best one (API 0.5: `vehicle.isInAir`, `timer.every`, `timer.after`).
- `multiplayer-tag`: tag for two to eight players over the network (API 0.6: `multiplayer.send`, `multiplayer.on`, `player_joined`).
- `multiplayer-race`: the races that are built into multiplayer, as a mod to read and change; nobody has to install it. Street races for one to eight players: to the map marker, on ready-made tracks or your own (API 0.7: `map.route`, `map.addBlip`, `world.addCheckpoint`).
- `photo-camera`: a fixed camera in front of you (`camera.setFixed`), P on and off, U higher; with a controller Select + Left / Right, with touch controls two buttons.
- `weapon-loadout`: cycle four weapon sets and give them.
- `wanted-lock`: hold the wanted level at a fixed value.
- `time-weather`: step the clock and the weather by key.
- `ped-escort`: an armed ped that stays near you (moved by script, no AI).
- `custom-hotkeys`: `keys.on`, modifiers, chords, the `key` event, choosing free keys.
- `white-infernus`: a data-only mod (no Lua).
- `trash-talk`: CJ Trash Talk for online co-op (a settings page only: the switch and options of a feature built into the game, [docs/TRASH_TALK.md](../../docs/TRASH_TALK.md)). Off until Enabled is turned on; the host's switch counts.
- `wingman`: Wingman: people on the street follow you, and a rhythm game for two CJs online (a settings page only: the switch and options of a feature built into the game, [docs/mods/wingman.md](../../docs/mods/wingman.md)). Off until Enabled is turned on; the host's switch counts.
- `open-map`: every part of the map open from the start (a settings page only: the switch of a feature built into the game, [docs/mods/open-map.md](../../docs/mods/open-map.md)). Off until Enabled is turned on; online the host's choice counts.
- `settings-gauge`: a speed gauge with a settings page (API 0.4: `[settings]` in `mod.ini`, `settings.register`, `settings.get`, `on_setting_changed`).
- `settings-for-ini`: a settings page for a mod that keeps its options in its own ini (`settings.json` with `file` and `ini_key`).

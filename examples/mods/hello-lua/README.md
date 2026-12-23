# hello-lua

The first script to read. F1 spawns a white Infernus in front of you, F9 gives a pistol with 60 rounds, and F3 switches a speed
message on and off: while you drive it shows km/h every three seconds.

How it works: three `keys.on` handlers, and one `thread` that loops with `wait(3000)`, so the game goes on between two messages. A call
that fails returns `nil` and the reason, which the script shows as a toast. `require("util")` loads the second file, `scripts/util.lua`.
The number of starts is kept in `save/runs.txt` (a script may write only below `save/`) and goes to the log with `log`
(`lua log hello-lua`).

Change `main.lua` while the game runs: the mod reloads by itself. The comment in `mod.ini` names the options a mod can set there.

Needs a running game with a loaded save. If F3 or F9 also opens one of the game's own tools, set *Tool keys* to Chord
([Mod keys](../../../docs/MODS.md#mod-keys-f5--mods--mod-keys)).

# multiplayer-tag

Tag for two to eight players, as an example of the `multiplayer` calls (API 0.6, docs/MODS.md "Multiplayer").

Everybody installs the mod in a folder of the same name. Start a game together (F2 > Multiplayer), then the host presses
**Keypad 7**. Whoever is "it" passes it on by coming within two and a half metres of somebody else, on foot or by car. The HUD
shows who is it, and how long you have been it. Keypad 7 again ends the round.

What it shows:

- one side decides: only the host looks who touched whom, and tells the others (`multiplayer.send`);
- a late guest is told the state when it joins (`player_joined`);
- a message is only believed when it comes from the host (`from ~= 1`), because any player could send one.

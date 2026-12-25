# Open map

The story keeps San Fierro, Las Venturas, the desert and the countryside closed until you get there in its missions: concrete
roadblocks stand on the bridges, and the police send four stars after anybody who crosses anyway. With this mod on, all of it is
open from the start.

The mod is the folder [`examples/mods/open-map`](../../examples/mods/open-map/README.md); the code is built into the game
(`src/game/sa_openmap.cpp`, `src/game/sa_net_map.cpp`).

## Switching it on

The game puts the folder into your mods folder at start when it is missing, switched off. Turn on **Open map** at the top of F5 > Mods,
or F5 > Mods > Open map > Settings > **Enabled**. It works at once; no restart.

Turned off while you are in a part that is closed for you, you read it and have three minutes to drive back before the police
come. The roadblocks return once you are home.

## What it changes, and what not

- No roadblocks and no police for being in a closed part. Stars for what you do there come as always.
- It stays open during missions.
- Your story does not move on, and a save made meanwhile still has the roadblocks and the closed map. Without the mod it
  loads as it always would.
- These follow your story as before: which shops and save houses are open, where trains stop, which flights are sold, and who drives on
  the Gant Bridge.
- Using it on a map that is still closed turns [achievements](../ACHIEVEMENTS.md) off until the game is started again.

## Online

| You are | The map is open when |
|---|---|
| alone | your Open map mod is on |
| the host | your mod is on, or the rule *Whole map open* is (F2 > Multiplayer; on at the start) |
| a guest | the host's map is open; your own mod waits until you leave |

A host with the mod on sends the rule as on, so guests need nothing installed. The rule alone pauses while the host plays a story
mission; the mod does not.

## Tests

- `python3 tools/openmap_check.py`: who decides, without the game.
- `python3 tools/coopmods_bundled_check.py`: the built-in copy of `mod.ini`.
- `python3 tools/openmap_live.py --save SAVE`: in hidden games, alone and with a guest. SAVE is a story save that has opened nothing yet.
- Control channel: `openmap`, `openmap force on|off|auto`, `net map`.

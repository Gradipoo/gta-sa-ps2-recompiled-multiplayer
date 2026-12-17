# Player chaos: vehicles, RC cars, deaths, interiors

What real players do that the planned probes did not: drive every kind of vehicle near friends (bikes, helicopters, planes, tanks, boats, trams, RC cars, the hovercraft), get out of them, all die at once, go into interiors, pause, spam emotes, jump into a friend's car, quit from a passenger seat, and join in the middle of a police chase. `tools/mp/chaos.py` drives them with 3 or 4 hidden games and checks that every game keeps running and sees every player where that player is.

## Sub-features

- Vehicle types: every other game's puppet boards a copy of the vehicle and gets out again when its player does. RC cars: the puppet is warped out, never by the triangle, since the game's leave-car task never ends for an RC car and every other game hung (GSC-14a).
- Everyone dies at once, then respawns: puppets get back up.
- Interiors: a player in an interior (CJ's house, interior 3) is followed by the others' view of them (the interior id itself is not synced).
- Pause menu: the paused player stays listed.
- Emote spam with NPCs around (the script sets SA_EMOTES=1 when the emotes scenario runs).
- Passenger quits without a bye; a late joiner during a wanted level.
- Teleport storms (tpstorm) and joiners leaving and returning to the host's streets (pedclear) as stress checks.

## How to get to it (user POV)

A friend steals any vehicle (or spawns one from the F5 trainer), drives past the others and gets out. Everyone dies in the same shootout. Someone walks into CJ's house. Someone opens the pause menu mid-game.

## Driving it with chaos.py

```bash
python3 tools/mp/chaos.py                                   # all scenarios, 4 games (c3 joins mid-chase)
CHAOS_N=3 SCEN=vehicles CHAOS_VEH=449,441 CHAOS_HOLD=15 python3 tools/mp/chaos.py   # GSC-14a regression: get out of an RC Bandit
CHAOS_N=3 SCEN=vehicles CHAOS_VEH=464,465,501,564,539 CHAOS_HOLD=10 python3 tools/mp/chaos.py  # the other RC models and the hovercraft
SCEN=alldie,alldie,alldie python3 tools/mp/chaos.py         # everyone dies at once, three times
CHAOS_OFFLINE=1 SCEN=tpstorm python3 tools/mp/chaos.py      # control run without the network
```

Knobs: `CHAOS_N` games (3-4), `SCEN` comma list (vehicles, door, chase, interior, menu, emotes, alldie, passquit, pedclear, tpstorm), `CHAOS_VEH` models, `CHAOS_HOLD` seconds in and after each car (each phase checked for new crash reports), `CHAOS_CYCLES`, `CHAOS_FOLLOW` metres, `CHAOS_PUPLOG=1` (the driver's puppet list around each exit), `CHAOS_NODELETE=1` (keep each car), `CHAOS_OFFLINE=1` (no network: control run). Each scenario prints PASS or ISSUES with reasons; new crash reports under `c<i>/crashes/` are reported in the scenario that made them. Ends in `PASS run: <dir>` or `FAIL: ...`; exit 0 / 1 / 2.

## Gotchas

- The door scenario's `press F` never boarded anyone in hidden runs (ctx stays foot): it only checks that nothing breaks, not that the race resolves.
- A tram (449) made with CREATE_CAR off the tracks can freeze the game that made it; trams in the vehicles list test the puppet side only.
- Open (GSC-14c): a guest fault at 0x461d10 (task-chain walker 0x461CF0, JALR to a freed task) was seen 4 times in long mixed runs, 3 times with a puppet ped in a3 and the trainer return pad 0x59eb78 on the stack. Not reproduced in isolation (alldie x5, tpstorm 240 hops, door+tpstorm, pedclear 8 cycles all passed). Keep running the full list and match a3 against `puppet list`.
- Interiors: the puppet goes to the interior's coordinates, but other games draw it with area 0; whether two players inside the same interior see each other is not checked yet.

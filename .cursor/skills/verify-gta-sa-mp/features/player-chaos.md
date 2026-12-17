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
CHAOS_N=3 SCEN=vehicles CHAOS_VEH=501,564,539,441 CHAOS_HOLD=6 python3 tools/mp/chaos.py  # GSC-14d regression: RC Goblin then RC Tiger (puppets freed, then 0x461d10)
CHAOS_N=3 SCEN=aipass python3 tools/mp/chaos.py              # GSC-14e regression: a player rides in a car an AI ped drives
```

Knobs: `CHAOS_N` games (3-4), `SCEN` comma list (vehicles, door, chase, interior, menu, emotes, alldie, passquit, pedclear, tpstorm, aipass), `CHAOS_VEH` models, `CHAOS_HOLD` seconds in and after each car (each phase checked for new crash reports), `CHAOS_CYCLES`, `CHAOS_FOLLOW` metres, `CHAOS_PUPLOG=1` (the driver's puppet list around each exit, plus every game's own position and ctx at each vehicles step), `CHAOS_SHOTS=1` (a screenshot per game at those steps), `CHAOS_NODELETE=1` (keep each car), `CHAOS_OFFLINE=1` (no network: control run). Each scenario prints PASS or ISSUES with reasons; new crash reports under `c<i>/crashes/` are reported in the scenario that made them. Ends in `PASS run: <dir>` or `FAIL: ...`; exit 0 / 1 / 2.

## Gotchas

- The door scenario's `press F` never boarded anyone in hidden runs (ctx stays foot): it only checks that nothing breaks, not that the race resolves.
- A tram (449) made with CREATE_CAR off the tracks can freeze the game that made it; trams in the vehicles list test the puppet side only.
- Fixed (GSC-14c/14d): the 0x461d10 / 0x4c0eec guest faults. Puppets were spawned as random peds (m_nCreatedBy 1, CPed +0x4BC); the game sweep of nearby random peds while a player drives an RC car (0x1A5CD0, from 0x1559ac) flagged them bRemoveFromWorld (CPed::FlagToDestroyWhenNextProcessed 0x19D2C0), CWorld::Process freed them (0x288C50 -> CPopulation::RemovePed) and the puppet code kept using the freed peds. Puppets are now created by script (CPed::SetCharCreatedBy 0x190DA0, 2): `puppet list` shows `by=2`. `SA_PUPPET_REMOVELOG=1` names the function that sets a puppet bRemoveFromWorld (it wraps every writer of entity flag byte 0x1D) and logs who removes a player ped.
- RC cars: puppets never board a copy of an RC model (441, 464, 465, 501, 564, 594); the driver puppet stands where its player got in. GET_CHAR_COORDINATES of an RC driver gives the RC car, so the vehicles check leaves the driver out for those models.
- Fixed (GSC-14e): a player riding as a passenger of an AI-driven car (story missions, CREATE_CHAR_INSIDE_CAR) froze for everyone else where it got in. Its puppet now follows on foot (sa_net, driverId -1). On a new game the story intro mission ("Walk in to the red marker") can put every CJ in a scripted ride about 140 s in: that is what exposed it in vehicles runs.
- Interiors: the puppet goes to the interior's coordinates, but other games draw it with area 0; whether two players inside the same interior see each other is not checked yet.

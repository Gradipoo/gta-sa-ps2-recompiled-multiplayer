# Puppet sync and far trips

Each player sees the other players as puppets. A puppet stays alive, visible and at the right height when its player goes
far away, falls from height, or climbs somewhere high.

## Sub-features

- `puppet-count` every client sees N-1 puppets.
- `puppet-far` a puppet stays alive at its player's height after a ~1 km trip and back.
- `puppet-drop` a puppet comes down with its player after a 25 m drop instead of hanging in the air.
- `puppet-roof` a puppet follows its player up to a roof-height spot and back down.
- `puppet-visible` player and environment models stay visible in busy areas (checked from screenshots).

## How to get to it (user POV)

- Friends meet at Grove Street and see each other.
- One friend drives or runs far away and comes back.
- One friend jumps off a roof or bridge.

## Driving it with tools/mp

Preconditions:

- Baseline preconditions from the README hold.

- **Counts with 3 clients.** Run `taskpolicy -b python3 tools/mp/mp.py -n 3`. In `summary.json` every client has
  `puppets` equal to 2 and no failure mentions dead puppets.
- **Far trips and drop.** Run `taskpolicy -b python3 tools/mp/farprobe.py 2>&1 | tee /tmp/farprobe.txt`. Output ends with
  `PASS run: <run>`. The `far +Ns` lines show the host seeing the joiner's puppet alive, the drop lines show it at the
  joiner's height.
- **Look at it.** Check the screenshots in `<run>/shots/` where present.

## Gotchas

- `farprobe.py` starts 2 games (host + joiner). Pair it with `mp.py -n 3` for multiplayer coverage.
- An older copy of farprobe crashed with `UnboundLocalError: hp`; that was a script bug. The repo copy is fixed.

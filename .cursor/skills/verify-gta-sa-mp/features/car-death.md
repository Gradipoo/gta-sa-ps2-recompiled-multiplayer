# Car death

A friend who dies while sitting in a car is shown dead to the others, and after respawning is alive and walking again.

## Sub-features

- `cardeath-enter` the joiner gets into a car.
- `cardeath-die` the joiner dies in the car; the host's puppet shows it dead.
- `cardeath-respawn` the joiner respawns and walks; the puppet follows.

## How to get to it (user POV)

- A friend gets in a car, is killed (blown up, shot), and respawns.

## Driving it with tools/mp

Preconditions:

- Baseline preconditions from the README hold.

- **Die in a car.** Run `taskpolicy -b python3 tools/mp/cardead.py 2>&1 | tee /tmp/cardead.txt`. The `veh:` line shows the
  joiner in a car, the `+Ns` lines show the host's puppet of the joiner after death, and `respawned:` / `after walk:`
  show it alive again.
- **Look at it.** Check `<run>/shots/before.png`, `dead_*.png`, `respawned.png`, `after_walk.png`.

## Gotchas

- Starts 2 games.
- cardead prints observations; judge from the printed puppet state and the screenshots.
- Not run in the GSC-2 sweep; its first run from the repo copy is still to be done.

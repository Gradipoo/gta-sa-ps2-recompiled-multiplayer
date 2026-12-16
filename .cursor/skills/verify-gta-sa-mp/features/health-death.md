# Health, death and revive

Other players see a friend's real health. When a friend dies, their puppet stays dead until they respawn, and after the
respawn the puppet is alive, at full health, and follows them.

## Sub-features

- `health-sync` the host's puppet shows the joiner's real health (within 2).
- `health-no-hp0` no puppet reads hp 0 while its player is alive, including after a mid-cutscene join.
- `death-stays-dead` after the joiner dies the puppet stays dead (ped state 54/55) until the joiner respawns.
- `revive-respawn` after respawn the puppet is alive at full health and moves with the player.
- `death-view` what the host sees while the joiner is dead (screenshots).

## How to get to it (user POV)

- A friend takes damage and others see their health drop.
- A friend dies, lies dead, then respawns at the hospital and walks away.

## Driving it with tools/mp

Preconditions:

- Baseline preconditions from the README hold.

- **Health sync, death, respawn.** Run `taskpolicy -b python3 tools/mp/farprobe.py 2>&1 | tee /tmp/farprobe.txt`. Output
  ends with `PASS run: <run>`. The `deadseq +1s` to `+5s` lines show owner hp 0 and puppet hp 0 in state 54/55; later the
  owner respawns at hp 100; the `respawned walk` line shows the puppet moved with the joiner.
- **Set health 37.** Same run: the "set 37" check shows the puppet matching.
- **hp 0 after cutscene join.** Run `taskpolicy -b python3 tools/mp/hp0probe.py`, and `--late` as the control. Output ends
  with `PASS`.
- **Host view.** Run `taskpolicy -b python3 tools/mp/deadstate.py`; look at `<run>/shots/dead_*.png`.

## Gotchas

- farprobe, hp0probe and deadstate start 2 games. Pair with `mp.py -n 3`.
- `deadstate.py` and `cardead.py` print observations and screenshots; read the output, do not rely on an exit code alone.

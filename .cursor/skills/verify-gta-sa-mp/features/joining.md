# Joining and cutscene join

A friend hosts, the others join, and everyone sees everyone else as a CJ standing nearby, even when someone joins while
their intro cutscene is still playing. Nobody freezes.

## Sub-features

- `join-host` the host starts a session and gets a join code.
- `join-3-4` 3 or 4 clients connect and each sees the others.
- `join-cutscene` a joiner joins during its intro cutscene; held-back looks are applied after the cutscene.
- `join-no-freeze` no client stops advancing frames, calls missing code, or hits a disc-read retry loop.
- `join-no-portmap` harness hosts skip router port mapping.

## How to get to it (user POV)

- The host picks Host in the multiplayer menu and shares the code.
- A friend picks Join, enters the code, and lands in the world.
- A friend launches the game and joins while the intro cutscene is still running.

## Driving it with tools/mp

Preconditions:

- Baseline preconditions from the README hold.
- `-n 3` while Sean is on the Mac; `-n 4` only when he is away.

- **Host and join, 3 clients.** Run `taskpolicy -b python3 tools/mp/mp.py -n 3 2>&1 | tee /tmp/mp-n3.txt`. The output ends
  with `PASS summary: <run>/summary.json`; exit code 0.
- **Check the result.** Read `<run>/summary.json`: `pass` true, `failures` and `errors` empty, `crash_files` empty, each
  client `alive` and `frames_advancing`, `puppets` 2 and `remote_players_active` 2.
- **Look at it.** Open `<run>/shots/c0_host.png` and the joiner shots: the other CJs are visible.
- **Repeat.** Run the `-n 3` command 16 times (or `loop.sh` when 4 instances are allowed). Every run passes.
- **Cutscene join.** Run `taskpolicy -b python3 tools/mp/lookdrain.py 2>&1 | tee /tmp/lookdrain.txt`. Output ends with
  `PASS run: <run>`; the "posted again" count is above 0 and no puppet hp is 0.
- **Port mapping skipped.** `grep -h 'port mapping skipped\|port_map:' <run>/c0/game.log <run>/c0/logs/*.log`: the skip
  line is present, no `port_map:` line.

## Gotchas

- `lookdrain.py` starts 2 games by design (host + mid-cutscene joiner). It is a targeted check, not the sweep.
- Exit code 2 means the harness or setup failed (missing binary or disc image, boot timeout); read the traceback.
- A run takes about 2 minutes; boot can be slower when the Mac is busy.

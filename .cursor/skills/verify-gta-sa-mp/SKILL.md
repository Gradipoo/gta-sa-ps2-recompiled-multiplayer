---
name: verify-gta-sa-mp
description: Drive and prove the GTA San Andreas PS2-recompiled multiplayer fork with the repo's hidden multi-client harness in tools/mp (join, cutscene join, puppet sync, health/death, car death, overlay visibility, story save). Use before merging a multiplayer change, when reproducing a friend's bug, or for the weekly sweep.
---

# Verify GTA SA multiplayer

The app is a native game (build/sa) that friends play together: one player hosts, the others join. The verification
surface is the hidden multi-client harness in `tools/mp/`: 1 host + N-1 joiners, all hidden (`PS2X_HIDDEN=1`, set by
`gamectl.HiddenGame`), each with its own control port (the harness uses 47800+ and per-probe ranges, not the
single-game default 47615), driven through `tools/gamectl.py` commands (`net host`, `net join`, `net`,
`coopstory`, `trainer ticks`, `native ...`, `screenshot`). Everything runs on Sean's Mac, where the game files live.
Feature recipes: [features/README.md](features/README.md).

## Rules (read first)

- **MAC_BUSY.lock**: before any build or harness run, check `~/Documents/projects/gta-sa-mp-harness/MAC_BUSY.lock`. If it
  exists and is not yours, wait. Create it (`echo "<task> (who) $(date)" > ~/Documents/projects/gta-sa-mp-harness/MAC_BUSY.lock`)
  while you work and delete it when done, only if it is yours. Also run
  `pgrep -fl 'mp.py|loop.sh|lookdrain|farprobe|cardead|hp0probe|deadstate|ovlcheck|savecheck'` and never run two harnesses at once.
- **Client counts**: never make a 2-client run the multiplayer sweep; aim for 3-4 (`mp.py -n 3` / `-n 4`). While Sean is
  on the Mac, at most 3 instances (`-n 3`), everything under `taskpolicy -b`, and no fps measurements before 3 PM PT.
  The targeted probes (lookdrain, farprobe, cardead, deadstate, hp0probe) start 2 games by design; fine as a targeted
  check, but not a replacement for the 3-4 client sweep.
- **Never** touch `~/Documents/projects/gta-sa-multiplayer` (Sean's main checkout) and never copy game files, the disc
  image, or saves off the Mac. Work in a separate worktree.
- Harness hosts set `SA_NET_NO_PORTMAP=1` (via `paths.no_portmap()`), so test hosts never ask the router to open a port.
  Players' hosting is unchanged unless it is set. Do not unset it in harness runs.
- `MP_FPS_CAP=<n>` optionally caps hidden games at n fps; unset means no change. Not for fps measurement.

## Launch

For more than one look at a build, keep one set of games open with `tools/mp/stage.py` (tools/mp/README.md). The drives below each
boot their own hidden clients and shut them down. Launch = get a built
binary and a disc image for this checkout.

```bash
cd <your worktree>                         # e.g. ~/Documents/projects/gta-sa-mp-verify
taskpolicy -b python3 tools/build.py      # incremental; writes build/sa
```

A fresh worktree has no `build/` and no `build/sa.ini`. Either build there, or reuse a binary built from the same commit
in another worktree with `MP_EXE=<other worktree>/build/sa` (add `MP_EXE_ALLOW_FOREIGN=1`: an `MP_EXE` outside the checkout the harness runs from is refused otherwise), and point at the disc image with
`SA_ISO="$(sed -n 's/^iso=//p' <other worktree>/build/sa.ini)"` (never write that path into the repo). Each client gets a
fresh data dir under its run folder, so there is no save or seed state to prepare.

Ready = the drive's own boot: every client answers its control port, has a player ped, and skipped its cutscenes
(`mp.py` prints `client i boot ok`). A full `-n 3` run takes about 2 minutes.

## Doctor

```bash
.cursor/skills/verify-gta-sa-mp/helpers/doctor.sh
```

Read-only. Reports the lock owner, other running harnesses, running games, the commit, whether the binary and disc image
resolve (paths come from `tools/mp/paths.py`), and whether the harness control/net ports are free. Exit 0 = worth
driving. Run it first whenever anything looks off, and before every drive. A lock held by you is reported, not failed.

## Drive

From the repo root, with the lock held:

```bash
taskpolicy -b python3 tools/mp/mp.py -n 3          # 1 host + 2 joiners staged at Grove St; join, puppets, freezes, hp 0
for i in $(seq 1 16); do taskpolicy -b python3 tools/mp/mp.py -n 3; done   # repeat sweep at 3 instances
taskpolicy -b tools/mp/loop.sh 16                 # alternating n=3/n=4; only when 4 instances are allowed
taskpolicy -b python3 tools/mp/lookdrain.py       # joiner joins during its intro cutscene (freeze A, held-back looks)
taskpolicy -b python3 tools/mp/hp0probe.py [--late]
taskpolicy -b python3 tools/mp/farprobe.py        # ~1 km trips, 25 m drop, health sync, death/respawn sequence
taskpolicy -b python3 tools/mp/cardead.py         # joiner dies in a car
taskpolicy -b python3 tools/mp/deadstate.py       # host screenshots while the joiner is dead
taskpolicy -b python3 tools/mp/ovlcheck.py        # each clothes rebuild loads clothes.nm and unloads it again (1 game)
taskpolicy -b python3 tools/mp/savecheck.py --mutate-demo   # co-op never changes the story save: autosave, online save, crashes, rejoin (3 games)
taskpolicy -b python3 tools/mp/chaos.py                    # real-player chaos: vehicle types / RC cars, all die, interiors, pause, emotes (4 games; CHAOS_N=3 while Sean is on)
```

Exit codes: 0 pass, 1 assertion failure, 2 harness error (a 2 is usually the script or setup, not the game; read the
traceback before blaming the game). Common overrides: `--repo`, `MP_REPO`, `MP_EXE`, `SA_ISO`, `MP_RUNS`,
`MP_PORT_OFFSET`. Manual driving of one client: `python3 tools/gamectl.py --port <port> "<command>"`.

## Evidence

Each drive writes `tools/mp/runs/<YYYYmmdd-HHMMSS>-<kind>/` (git-ignored, stays on the Mac):

- `mp.py`: `summary.json` (`pass`, `failures`, `errors`, `commit`, per-client `alive`, `frames_advancing`, `puppets`,
  `remote_players_active`, `log_counts`, `crash_files`) and `shots/c<i>_<role>.png`.
- Probes: per-client `c<i>/game.log`, `shots/` where taken. Save their stdout yourself:
  `python3 tools/mp/farprobe.py 2>&1 | tee tools/mp/runs/farprobe-stdout.txt`; it ends in `PASS run: <dir>` or `FAIL: ...`.
- Every client: `c<i>/game.log` with the `[sa-net]`, freeze, overlay and cdread lines.

Proof standard: the run exercised the real join path (`net host` / `net join`), the verdict comes from the script's own
assertions plus the exit code, and side effects are checked in logs (no crash files, no `read request failed`,
`router port mapping skipped` present and no `port_map:` lines in harness hosts). Record the command, exit code, commit
and run folder. `tools/mp/runs/` is the evidence location; this skill never deletes it.

## Cleanup

Every harness script stops its own games in a `finally` block (`net leave`, `HiddenGame.stop`, then kills leftovers whose
command line contains its run dir). After a drive, confirm:

```bash
pgrep -fl 'tools/mp/runs'      # expect nothing from your run
```

If a script was killed mid-run, stop only the pids whose command line contains your run folder
(`pgrep -f <your run dir>`); never kill by process name, since other agents or Sean may run games. Probes keep each
client's copied binary (~140 MB per run); delete only `c*/game` inside your own run folders to reclaim space, never the
logs, shots or summary. Delete your MAC_BUSY.lock last. Cleanup never deletes `tools/mp/runs/<run>/`.

## Helpers

- `.cursor/skills/verify-gta-sa-mp/helpers/doctor.sh`: the read-only doctor above. Honours `MP_EXE`, `SA_ISO`,
  `MP_REPO`. Prints `DOCTOR OK` or `DOCTOR NOT OK: <reasons>`.

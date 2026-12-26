# tools/mp: multiplayer test harness

Hidden multi-client runs of the co-op build, with the regression checks from the freeze, puppet hp 0 and health-sync fixes.
Everything is relative to the repository: the repo root is two folders up, the game is REPO/build/sa, and the disc image is
SA_ISO, or iso= in REPO/build/sa.ini (or REPO/sa.ini). No disc path is stored here. Run output goes to tools/mp/runs/
(git-ignored). Build first with python3 tools/build.py.

## Keep the games open: stage.py
    python3 tools/mp/stage.py up -n 3      # once per build: games from the test save, connected, Story together on
    python3 tools/mp/stage.py mission 17   # a mission at its marker, for everybody; `abort`, and again
    python3 tools/mp/stage.py wait 60      # a minute of game time without a frame limit (for waiting only)
    python3 tools/mp/stage.py check | times | down

Before a test plays a mission: `python3 tools/mission_steps.py 17` prints what it waits for (from your own disc; no game runs).
stage.py needs the test save "outside" once (`tools/make_test_save.py`). If your shell ends its programs with itself, run `up --stay` in the
background. How to spend the time: "How to test fast" in [the build and test loop](../../.claude/skills/build-test-loop/SKILL.md).
The tools themselves are tested without a game: `python3 -m unittest tests/tools/test_mp_tools.py`.

## Run
    python3 tools/mp/mp.py -n 3                  # 1 host + 2 joiners, staged at Grove St
    tools/mp/loop.sh 16                          # mp.py alternating -n 3 / -n 4 until a run fails or 16 pass
    python3 tools/mp/lookdrain.py                # mid-cutscene join (freeze A) + dead puppet check
    python3 tools/mp/hp0probe.py [--late] [--rebuild]
    python3 tools/mp/farprobe.py                 # far trips, 25 m drop, health sync and dead-state checks
    python3 tools/mp/cardead.py                  # a player dying in a car
    python3 tools/mp/deadstate.py                # screenshots of the host while the joiner is dead
    python3 tools/mp/ovlcheck.py                 # clothes rebuilds load clothes.nm and unload it again

Overrides: --repo / MP_REPO (another checkout), MP_EXE or FAR_EXE (another binary; an MP_EXE outside this checkout is refused unless MP_EXE_ALLOW_FOREIGN=1), MP_RUNS (output folder),
MP_PORT_OFFSET (added to every port below). Exit codes: 0 pass, 1 assertion failure, 2 harness error.

## What each check catches
- mp.py: a client that died or stopped advancing frames; wrong puppet / remote player counts; duplicate ids; crash reports;
  a call into code that is not loaded (freeze A) or a dormant main thread (freeze B); CPlayerInfo::Process left unfinished;
  held-back looks never applied after a cutscene; a puppet with hp 0 while its player is alive (hp 0 bug);
  any "read request failed" disc-read line (boot freeze, GSC-9).
- lookdrain.py: the joiner joins during its intro cutscene; held-back looks must be posted again and applied after it,
  the game must keep running, and 10 s later no puppet may be dead (hp 0 bug).
- hp0probe.py: samples puppet hp and each player's own health around a mid-cutscene join; fails on a dead puppet at +30/+60 s.
- farprobe.py: puppet stays alive and at its player's height after ~1 km trips and a 25 m drop; the host's puppet shows the
  joiner's real health; when the joiner dies the puppet stays dead (ped state 54/55) until the joiner respawns.
- cardead.py, deadstate.py: death in a car, and what the other player sees while someone is dead.
- ovlcheck.py: each clothes rebuild the probe triggers logs a clothes.nm load and leaves no overlay loaded.

## Ports
Control ports (one per client): stage.py 48900+, mp.py 47800+, lookdrain 47960+, hp0probe 47970+, farprobe 47990+, deadstate 48400+,
cardead 48410+, ovlcheck 47900. Net ports: stage.py 7860, mp.py 7780, lookdrain/hp0probe 7780, farprobe 7790, deadstate 7796, cardead 7797.
Harness hosts set SA_NET_NO_PORTMAP=1, so they never ask the router to open a port (UPnP, NAT-PMP, PCP). Players' hosting is
unchanged: the switch is off unless set.

## Rules on the shared Mac
- MAC_BUSY.lock: before any harness run or build, check ~/Documents/projects/gta-sa-mp-harness/MAC_BUSY.lock and wait while it
  exists. Create it (your name and a timestamp inside) while you run, and delete it when done.
- Never run two harnesses at once: also check with pgrep -fl 'mp.py|loop.sh|lookdrain|farprobe|cardead'.
- When Sean may be using the Mac, run at background priority: taskpolicy -b tools/mp/loop.sh 16. Full priority only while he is
  away (3 PM to 3 AM PT), since 3-4 game instances make the fanless Mac lag.
- chaos.py: what real players do (vehicle types incl. RC cars, all die, interiors, pause, emotes, passenger quit, mid-chase join) with 3-4 games; see .cursor/skills/verify-gta-sa-mp/features/player-chaos.md

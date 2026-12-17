# GTA SA multiplayer verification map

This directory is the maintained source for verifying the multiplayer behavior friends see. Read this index, then use the
matching feature file as the recipe. The harness is `tools/mp/`; the skill is [../SKILL.md](../SKILL.md).

## Baseline preconditions

- You are on Sean's Mac, in a separate worktree (never `~/Documents/projects/gta-sa-multiplayer`).
- You hold `~/Documents/projects/gta-sa-mp-harness/MAC_BUSY.lock` and no other harness is running.
- The binary (`build/sa` or `MP_EXE`) and disc image (`SA_ISO` or `build/sa.ini`) resolve.
- `.cursor/skills/verify-gta-sa-mp/helpers/doctor.sh` prints `DOCTOR OK`.
- While Sean is on the Mac: `taskpolicy -b`, at most 3 instances, no fps measurements before 3 PM PT.

## Driving conventions

- Start every recipe from freshly booted hidden clients; each run makes its own data dirs.
- Multiplayer proof uses 3-4 clients. Never report a 2-client run as the sweep. Targeted probes that start 2 games are
  listed as such in their feature file.
- Treat commands as literal.
- Exit 0 pass, 1 assertion failure, 2 harness error.
- Do not remove run folders during cleanup.

## Proof and skip reporting

- Record the command, exit code, commit and run folder under `tools/mp/runs/`.
- Keep the script's verdict line and `summary.json` (mp.py), the screenshots, and the client logs.
- Report an unreachable path with the attempted command and the unmet precondition.
- Do not report a skipped entry point as verified through a different path.

## Feature entry contract

Each feature file starts with an H1 title and one paragraph. It then uses exactly four H2 sections in this order:
`Sub-features`, `How to get to it (user POV)`, `Driving it with <harness>`, `Gotchas`.

## Features

- [Joining and cutscene join](./joining.md) covers hosting, friends joining, and a friend joining during the intro cutscene.
- [Puppet sync and far trips](./puppet-sync.md) covers other players staying visible and in the right place when far away or falling.
- [Health, death and revive](./health-death.md) covers health shown for other players, dying, and respawning.
- [Car death](./car-death.md) covers a player dying inside a car.
- [Overlay and stream visibility](./overlay-visibility.md) covers player and character looks staying loaded when overlays swap.
- [Story save untouched by co-op](./story-save.md) covers co-op sessions never changing a player's story save.
- [Player chaos](./player-chaos.md) covers vehicle types and RC cars, everyone dying at once, interiors, pause, emote spam, passenger quits and mid-chase joins (chaos.py).

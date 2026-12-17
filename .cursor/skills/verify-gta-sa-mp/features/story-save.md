# Story save untouched by co-op

Going online for co-op never changes a player's story save (the normal memory card, <data>/mc0 and <data>/mc1).
Online, the host plays on <data>/coop/card-host and a guest on <data>/coop/card-guest, and the co-op profile is
<data>/coop/profile.txt.

## Sub-features

- save-autosave: about 90 s online (profile autosave) plus coopprofile save and a normal quit leave the normal card byte-identical.
- save-ingame: an in-game save at CJ's house save pickup while online goes to the co-op card, not the normal card.
- save-crash: kill -9 of a joiner and then the host mid-session leaves every normal card byte-identical.
- save-rejoin: relaunching and rejoining after those crashes, then quitting, leaves every normal card byte-identical.

## How to get to it (user POV)

- A friend hosts or joins co-op, plays, saves, crashes or quits, and later loads their story save as before.

## Driving it with tools/mp

Preconditions:

- Baseline preconditions from the README hold.
- Never read or write ~/Library/Application Support/GTASARecomp or any real save. The script refuses a seed inside it.

- All four scenarios. Run: taskpolicy -b python3 tools/mp/savecheck.py --mutate-demo 2>&1 | tee tools/mp/runs/savecheck-stdout.txt (add --seed DIR to reuse a story card; without it the script makes one in a scratch run). 1 host + 2 joiners, about 6 minutes. Output ends in PASS run: <dir>, with scenarios a-d PASS and mutate demo: FAIL as expected.
- Evidence. <run>/summary.json: per scenario and client normal_card_changes (empty), coop_card_exists, profile_exists, outside_changes_game (empty); final_vs_seed empty for every client; scenario b in_game_save_written_to_coop_card true; mutate_demo.failed_as_expected true.

## Gotchas

- The repo has no save fixtures. The seed is a real save made in a scratch run: teleport into CJ's house (interior 3), stand on the kitchen save pickup at 2495.5, -1711.3, 1014.2, then press Shift, Up, Shift, Down, Shift. Return does not confirm these menus; Shift (Cross) does.
- Slot 8 is already used on the seed card, so an online save overwrites the same .b file on the co-op card. Scenario b compares file content, not just names.
- The outside-write check lists the repo, /tmp, ~/Library/Preferences, ~/Library/Logs, ~/Library/Application Support and ~ (one level). Other apps (Claude, Cursor, Grok Bot) change their own caches constantly, so only changes in the repo or on game-named paths count. lsof of the games also shows /tmp/sa_slots instance locks and Metal caches, which are not saves; only save paths open outside the run fail.
- A failing normal card changed stops the later scenarios and keeps the run folder as evidence. Do not fix a real story-save change without reporting it first.

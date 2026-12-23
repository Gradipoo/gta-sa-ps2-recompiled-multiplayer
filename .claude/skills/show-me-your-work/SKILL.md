---
name: show-me-your-work
description: "Keep a reviewable log of decisions (what, why, evidence, result) for long or unattended work, and catch the person up from it. Use for /show-me-your-work, 'what did you do last night', or any run a person reviews after stepping away."
---

# Show me your work

Keep one log per run.

## The format

A TSV file, one row per decision, every cell on one line. Evidence is a pointer, not prose.

- **ts**: time in UTC.
- **phase**: the phase or feature.
- **decision**: what was chosen or done, one line.
- **why**: the reason in plain words.
- **evidence**: what proves it: a commit, a pull request number, `file:line`, or a run folder.
- **result**: `3 games pass`, `reverted`, `INCONCLUSIVE`, `open`.

```
ts	phase	decision	why	evidence	result
2026-05-24T09:02:00Z	horn	reproduced the bug before touching code	wanted to know the test can fail	runs/20260524-090011-n3	joiner hears no horn, as reported
2026-05-24T09:40:00Z	horn	sent the horn with the car's state	one flag, no new message	commit 3a9f1c2	3 games pass
2026-05-24T10:15:00Z	horn	threw out the longer resend time	it changed nothing we could measure	runs/20260524-101002-n3	reverted
```

## Logging a row

```sh
bash .claude/skills/show-me-your-work/scripts/log.sh <logfile> <phase> <decision> <why> <evidence> <result>
```

The script stamps the time, writes the header on first use and keeps cells on one line. On Windows run it from Git Bash.
Write each entry the way you would tell a teammate. Log decisions and checkpoints, not every action: a path chosen, a piece
finished with its test result, a revert and what caused it, a blocker. In a loop, one row per iteration.

When a run adds to a log that already has rows, its first row has phase `start` and names this run and the rows before it that
it did not write. Read the last rows first.

## Where it lives

- In a Claude project: `/mnt/project-files/loops/<task>/decisions.tsv`. A cloud container's own disk does not last.
- Otherwise: `.audit/<task>.tsv` in the repository. Git ignores that folder.

Do not commit the log. This repository is public, and rows can hold private paths. When a reviewer needs it, put a short table
in the pull request with private details removed.

## Rules

- Append only. A wrong call gets a new row that replaces it. Never edit or delete a row.
- Prefer evidence from committed test scripts over one-offs.
- Never log addresses of players, join codes, or anything read from the disc image.

## Check the log before handing back

Walk this run's rows against what really happened: the commits, the run folders, the command output in this conversation.

- Every row matches a real action, and its evidence exists and shows what the row says.
- A change of direction or a dropped approach that is missing gets a row now.
- A row that is wrong gets a new row that corrects it.

Then start one read-only subagent on a different Claude model than the one that did the work. Give it the log, the diff and
the run folders it can reach, and ask only for what deserves the person's attention: weak or missing evidence, tests skipped or
claimed without proof, choices that look risky in hindsight. If no subagent can be started, say that nobody else checked it.

## Catching the person up

Lead with what now works and what does not, then what needs them. End with **Attention**: who reviewed the log
(`reviewed by <model>`, or `not reviewed`), and each flag with the row it points at, or "no flags". Attach the log.

_Adapted from pstack ([licence](../LICENSE-pstack), [what changed](../README.md))._

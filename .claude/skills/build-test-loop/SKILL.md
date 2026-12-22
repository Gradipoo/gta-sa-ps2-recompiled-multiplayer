---
name: build-test-loop
description: "Build, test with real games, fix and repeat until a finish line is met, without asking the person between steps. Stops before merging. Use for /build-test-loop, 'keep going until it works', 'work through this list overnight', or a queue of co-op features and bugs."
---

# Build and test loop

You own the finish line. Say what "done" is, then drive to it. The person may be away for hours, so a question that did not
need asking costs a night.

## 1. Set the finish line

Write it as checks that pass or fail, before the first change. "Work on the horn" is not one. This is:

> Done means: with 3 games, both other players hear a driver's horn within a second, 3 runs in a row; the multiplayer sweep
> still passes with 3 games; the gates report nothing the base branch does not.

- If the person gave no finish line, write one from their request, tell them in a line, and start.
- A list of features gets one finish line each. Order them so that each can be tested alone. Put a feature on its own branch and
  pull request, and stack one on another only when it builds on it.
- Never loosen the finish line to reach it. If it turns out to be wrong, say so and why.

## 2. What needs the person

**Go ahead without asking:** edit code, commit, push your own branch, open pull requests, build and start hidden test games in
your own folder on the computer the project uses for tests, fix flaky tests and stale recipes you run into (in a pull request
of their own).

**Stop and ask:**

- merging to `main`, or into any branch that is not yours;
- changing the person's computer: installing or updating programs, system or router settings, closing their programs, restarting;
- touching their installed game, their saves or their main checkout;
- tags, releases, and anything sent to people outside the project;
- deleting what you did not make;
- a choice that changes what the feature is. When it is only "keep ours or drop it", keep ours.

Ask once, recommend an answer, and carry on with everything that does not depend on it. Permission for one of these covers
what the person named and nothing more. "Keep going" is not permission to merge.

## 3. Get ready

1. Read the project's notes on testing: which computer, which folder, which disc image, what already fails. Read
   [the verification skill](../../../.cursor/skills/verify-gta-sa-mp/SKILL.md). Where they differ, the newer note wins.
2. Use a clone or worktree of your own and a data folder of your own (`SA_HOME`). Never the person's.
3. Check that nobody else is using the test computer: other threads, a lock file, running games or builds. One build or harness at
   a time. If it is busy, do the work that needs no game, and come back.
4. Run the tests once **before** changing anything. That is the baseline. A check that already fails there is not yours, and for a
   bug the test must fail now, or it proves nothing later.
5. Start a log with [show-me-your-work](../show-me-your-work/SKILL.md).

## 4. Each round

1. **Pick** the one thing most likely to move the finish line, from evidence: a log line, a failed check, a screenshot.
2. **Change** as little as that evidence justifies.
3. **Test**, cheapest first, and stop at the first failure:
   1. the feature's own `tools/<name>_check.py`, or a compile check of the changed file (seconds, no disc);
   2. `sh tools/hooks/pre-merge-gates.sh` (under a minute), compared with the baseline;
   3. a build;
   4. the targeted live test for this feature, 2 or 3 hidden games;
   5. before the feature counts as done: the multiplayer sweep with 3 games. Never report a 2-game run as the sweep.
4. **Keep or throw away.** It helped: commit. It did not: take your own change back out. "Might help" does not stay in.
5. **Log one row**, then go to 1.

Look at the evidence yourself: exit code, `summary.json`, the game logs, the screenshots. A helper's "it passed" is not evidence.
A timing or sync fix needs 3 passes in a row. After a failure, run again only what failed; run the sweep again when the fix is in.
Do not repeat a run when nothing has changed since it passed.

New behaviour needs a check that stays: `tests/<name>/` with `tools/<name>_check.py` when it can be tested without the game,
otherwise a live script. Never skip, loosen or delete a test to get a pass.

### When the games run on another computer

A cloud session reaches the person's computer through a Remote Control session. Give that session everything in one go, because
you may not be able to talk to it afterwards: the folder, the commit, the exact commands, the environment variables, how long a
build takes, what to bring back (exit codes, failing lines, the run folder), and "stop only the games you started".

Then end the turn. Its report wakes you; set one reminder as a fallback, a little later than the run should take. Do not wait in a
sleep. Meanwhile, prepare the next change, but do not push it into the folder that is being tested.

## 5. When it does not move

- **No progress for two rounds:** change the approach, not the numbers. Go back to the evidence, and measure before you guess.
- **Three different approaches failed on one feature:** park it. Write down what you tried, what you ruled out and what you would try
  next, and take the next feature.
- **The same long test started five times:** ask the person once whether to go on, and work on something else meanwhile.
- **A failed step on the computer** (disc full, driver crash, blue screen): stop using it, save the evidence, tell the person.
- **Everything left is parked or waits for the person:** stop and say so. Do not invent work.

## 6. Before you call a feature done

1. Run [blast-radius](../blast-radius/SKILL.md) on the whole diff.
2. For a change to the network, saves, or a crash fix, also run [interrogate](../interrogate/SKILL.md). Fix what it proves, and test
   again.
3. When the change made a test recipe wrong, correct the recipe under
   [maintain-verification-skill](../maintain-verification-skill/SKILL.md)'s edit scope.
4. When you made the same mistake twice, use [correct](../correct/SKILL.md).
5. Open the pull request, or mark it ready: what changed, the finish line with the proof for each part, what was not tested. No
   pictures of the game and no private paths. **Do not merge.**

A new commit after the last test means that test no longer counts. Run what the commit could affect again.

## 7. Hand back

Report when the finish line is met, when only the person can unblock you, or when nothing is left to try. In between, keep the
progress list current and stay quiet.

Lead with what works now, then what needs the person: each pull request with its result, parked features with the reason, and the
decision log. Say plainly what was not tested.

**To pause:** finish or take back the current change, commit what is worth keeping, stop your games, release the lock, and log a row
that says where to pick up.

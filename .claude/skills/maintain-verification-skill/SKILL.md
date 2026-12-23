---
name: maintain-verification-skill
description: "Keep the multiplayer verification skill and its feature recipes true to the game: read the source behind every feature, drive every feature live, fix only what is proven wrong. Use for /maintain-verification-skill, 'audit the verify skill', or after a merge that changes the network code or test tools."
---

# Maintain the verification skill

The target is [.cursor/skills/verify-gta-sa-mp](../../../.cursor/skills/verify-gta-sa-mp/SKILL.md): its `SKILL.md`, `features/`,
`helpers/`, and the harness it drives in `tools/mp/`. Recipes go wrong the moment the game changes. Cover every feature file from
the source and exercise every feature live; you do not have to prove every sentence.

## Outcomes

Say which one it is:

- **clean**: every feature got source and live coverage, nothing to change. No branch, no pull request.
- **changed**: one pull request with proven corrections.
- **blocked**: coverage could not finish, or a proven fix could not ship safely. Say exactly what blocked it.

## Edit scope

Only the verification skill's folder and `tools/mp/`. Never edit game code during a pass. When the game no longer does what a
recipe describes, that is either a stale recipe (fix it) or a broken game (report it, do not hide it in the recipe).

If another branch is changing the same test tools, work on top of it or wait for it. Do not edit somebody else's branch.

## Pass

1. **Index.** Compare the list in `features/README.md` with the files next to it. Fix missing, extra and dead entries.
2. **Source.** For each feature file, read how the feature works now and note: a summary, where it starts in the source, what looks
   stale with `file:line`, and one short live recipe. Do this yourself; use one read-only Explore agent per feature only when the
   person asks for agents. Those never drive the game and never edit files.
3. **Reconcile.** Merge the recipes into as few game starts as practical. Check recent commits for things players see that have no
   feature file, and name the source file before you call one missing. Look for:
   - commands the harness sends that the game no longer has, or whose answer changed;
   - test tools that replaced ours. Upstream's multiplayer has its own `net_*_check.py` tools with real games: use one where it
     covers the feature, and keep ours for what only this fork has;
   - steps that hold on one system only. The skill was written for a Mac (`taskpolicy`, `pgrep`, `/tmp`, the lock file); live runs
     may be on Windows now. The project's notes say which computer to use.
4. **Live.** Required even when the source looks clean. One driver only, under the verification skill's rules for the shared
   computer. Exercise every feature at least once, and all along:
   - run `helpers/doctor.sh` before the first drive and after any failed one;
   - check that the evidence is in its run folder before you clean anything up;
   - stop every game you started, and only those.

   If doctor fails because the skill is stale, fix that and try once more before you call the pass blocked. A feature you cannot
   reach is `verified-unreachable` only with the exact missing thing and the way you tried.
5. **Sort.** Wrong or missing description: fix the recipe. The game works but the harness cannot drive it: fix the harness, then
   drive it again. The game is broken: tell the person, and keep it out of this pull request.
6. **Ship or stop.** For changed: read every changed file again, then one pull request. For clean or blocked: report the outcome
   and what was really covered.

Keep run notes (features covered, what could not be reached, what was stale) out of git.

_Adapted from pstack ([licence](../LICENSE-pstack), [what changed](../README.md))._

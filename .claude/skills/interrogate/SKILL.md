---
name: interrogate
description: "Separate reviewers on different Claude models try to break a change or a design, and only failures shown by a run survive. Starts subagents, so use it when asked (/interrogate, 'tear this apart', 'try to break this') or when build-test-loop calls for it."
---

# Interrogate

Reviewers try to break a change or a design. A finding survives only when a run proves it. Report the findings; do not apply
fixes. When [build-test-loop](../build-test-loop/SKILL.md) called this skill, the loop fixes them afterwards.

## Frame

The scope is what the person names. Otherwise it is the branch's diff from its merge base with the base branch, including
uncommitted changes. Say in your own words what the change is meant to do, from the person's message, the commits and the pull
request. If the intent is unclear and nobody is there to ask, write down the reading you chose.

## Fan out

Start two reviewers with the Agent tool, in one message, with `subagent_type: "general-purpose"` and
`isolation: "worktree"`. Give them two different values of `model`, at least one of them not the model that wrote the change.
All of them are Claude models, so they can share blind spots; say so in the result. Use a third only when the person asks.

A new worktree holds committed work only. Commit first, or give each reviewer the diff as a patch file to apply. Give each the
scope, the intent and this brief:

> Break this change. Prove each finding with a run against the real code, such as a failing test, a repro script, or command
> output that shows the wrong behaviour. For a design or plan, run a prototype or probe the current tree. Stay in your own
> worktree. Do not push, do not post anywhere, and do not start the game or a build on the person's computer. Report each
> finding with a title, the exact command, the output it printed, and the output the intent requires. Leave out anything you
> did not run: style, naming, structure, and risks that need a future change to matter. If a finding needs the real game to
> prove, list it apart as "needs a live run" with the steps. No findings is a valid result.

Good places to push here: damaged, cut-off and out-of-order network messages; a player who joins late or vanishes; a seat used
again; eight players; an older build on the other end.

If a reviewer returns nothing usable, go on with the other one and say so.

## Verify

Run each finding's command again yourself. Keep it when the output shows the failure and the failure breaks the intent. Drop
the rest. Merge findings with the same cause. Try a "needs a live run" item with real games if you may use the computer that
has them; until then it is unproven, not a finding.

## Output

- **Intent**: the restatement.
- **Findings**: for each, the command, its output, how it breaks the intent, and which reviewer found it. Say "no verified
  findings" when none survive.
- **Needs a live run**: what could not be proven here, with the steps.
- **Dropped**: for each reviewer, how many and why.

_Adapted from pstack ([licence](../LICENSE-pstack), [what changed](../README.md))._

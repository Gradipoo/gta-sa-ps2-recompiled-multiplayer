---
name: correct
description: "Find the mistakes agents keep repeating in this repo and make each one impossible, by design first, then types, then a check that names the fix, then a test, and docs last. Use for /correct, or when the person corrects the same mistake a second time."
---

# Correct

The person keeps correcting agents here for the same mistakes. Change the repository so the next agent cannot make them.

Assume every contributor is an agent that sees only the files it opened, copies the nearest example, and takes the shortest
path that compiles. A change that looks right from one file should be right for the whole repository.

## Find the mistakes

Read recent commits, reverts, review comments, comments that explain workarounds, and the project's notes. Group the mistakes.
A group counts once it has happened twice.

Not everything belongs in the code. How the person likes to work (which computer, when to ask) goes in the project's memory or
notes, not in this public repository.

## Fix each one at the highest level that works

1. **Design it away.** One owner for each piece of state, one supported way for each task. Replace lists kept in step by hand
   with one source. Delete old ways and dead code that an agent would copy.
2. **Make it not compile**: types, `static_assert`, `enum class`. A table of message numbers can refuse a duplicate this way.
   If bad code still compiles, add a check whose error names the file, type or function to use instead. If the pattern is
   already common, fail only when a change adds more, as `tools/check_duplicates.py` does with its baseline.
3. **Test the behaviour**: `tests/<name>/` with `tools/<name>_check.py`, or `tests/tools/` for the Python tools. Fix or delete a
   test that still passes when the behaviour breaks, or that fails when only the internals change.
4. **Write it down last**, and only for judgment calls. Nothing fails when an agent skips a document.

## Fix and prove

Fix the most frequent groups first, one commit each, in a pull request of their own. Prove that each new check fails on a real
past mistake: put the old code back, run it, show the failure. Add new checks to `tools/hooks/pre-merge-gates.sh`, so one command
runs them all. An exception goes on the offending line with a reason, and only a person approves one.

Before you call a failing gate your fault or somebody else's, run it on the base branch too: some already fail there.

## Keep the rule table

Keep a table in `CLAUDE.md` at the top of the repository that pairs each rule with what enforces it. Create the file with the
first rule. When the person corrects you, fix the mistake and add the rule. If the rule was already there and nothing enforces
it, fix it at the highest level in the same change. Drop a rule once its mistake cannot happen.

**Reply:** each group with its evidence, the level you picked, why a higher level did not work, and the proof that the check
fails on the old mistake.

_Adapted from pstack ([licence](../LICENSE-pstack), [what changed](../README.md))._

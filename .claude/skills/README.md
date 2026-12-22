# Skills for Claude

Claude Code reads these when it works in this repository. Type `/<name>`, or ask for the job in your own words.

| Skill | What it does |
|---|---|
| [build-test-loop](build-test-loop/SKILL.md) | builds, tests with real games, fixes and repeats until a finish line is met; stops before merging |
| [blast-radius](blast-radius/SKILL.md) | finds what a change could break elsewhere and proves why it is safe |
| [interrogate](interrogate/SKILL.md) | separate reviewers try to break a change; only failures shown by a run count |
| [show-me-your-work](show-me-your-work/SKILL.md) | a log of every decision in a long run |
| [correct](correct/SKILL.md) | turns a repeated mistake into a check, so it cannot come back |
| [maintain-verification-skill](maintain-verification-skill/SKILL.md) | keeps the multiplayer test recipes true to the game |

The multiplayer test recipes themselves are in [.cursor/skills/verify-gta-sa-mp](../../.cursor/skills/verify-gta-sa-mp/SKILL.md).

`build-test-loop` was written for this project. The other five are adapted from pstack by Lauren Tan
(https://github.com/cursor/plugins, folder `pstack`, commit 559923e0c8236ab1ca43d0ccf56a634248053548), MIT licence:
[LICENSE-pstack](LICENSE-pstack). Changed here: Cursor features, other vendors' models and links to other pstack skills are
replaced by what Claude Code has, and this project's test tools and risks are added.

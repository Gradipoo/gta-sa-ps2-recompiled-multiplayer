# Contributing with an AI coding agent

You can use an AI agent to work on this project. One person reviews every pull request by hand, so the goal is a few small
changes that are easy to check. The rules in [Contributing](../CONTRIBUTING.md) apply to everyone; this page adds what matters when
an agent writes the code. Want to make a mod instead? Use [the modding map](AGENT_MODDING.md).

You are the author of what you send. Read every line, try it, and answer questions about it yourself.

## Start

1. Pick **one** task from [What we need people for](TASKS.md): the table says where an agent helps. Look at the open pull requests first, in case somebody has it already. You need no
   permission for a task on the list. For anything else, ask first under
   [Ideas](https://github.com/batinium/gta-sa-ps2-recompiled/discussions/categories/ideas).
2. Fork the repository, clone your fork and make a branch.
3. Open your agent in that folder and paste this, with the task's title filled in:

```text
Work on one task in this repository: "<title>" from docs/TASKS.md.

First read CONTRIBUTING.md, docs/AI_CONTRIBUTING.md, docs/PLATFORM_RULES.md and the task's entry. Check in the
current code that the task is still open. If it is not, or if it is bigger than described, stop and tell me.

Rules:
- Do only this task. No other fixes, no renaming, no reformatting, no new dependencies.
- Search before you write a helper: python3 tools/find_helper.py <words>.
- Never open, copy or quote my disc image, files extracted from it, or generated*/ folders. Never add them to git.
- Do not use code from other projects, or from leaked or decompiled game sources.
- Run the check named in the task and `sh tools/hooks/pre-merge-gates.sh`. Show me the real output. If something
  fails or could not run, say so. Do not weaken a check to make it pass.
- Commit on my branch and stop there. Do not push, open a pull request or write comments.

Before you change anything, tell me your plan in a few lines. At the end, list the changed files, what you ran,
what you could not check, and how I can try it myself.
```

For a problem nobody has solved yet (10 to 15 on the list), ask for the cause before any code. Add this to the prompt:

```text
Do not write a fix yet. List the possible causes, and for each one a measurement or a test that would rule it out.
Run them one at a time and show me the numbers. Keep what you know apart from what you guess. If my computer cannot
show the problem, stop and tell me.
```

## Without a disc

These checks need no disc and no game build, only Python 3, git and sometimes a C++ compiler.

| What you changed | Run |
|---|---|
| Anything | `sh tools/hooks/pre-merge-gates.sh` |
| Documentation | `python3 tools/check_docs.py` |
| Texts and translations | `python3 tools/i18n.py check-all` |
| Python tools | `python3 -m unittest discover -s tests/tools -p test_<name>.py` |
| C++ with a check of its own | its `tools/<name>_check.py`, for example `python3 tools/lua_hud_check.py` |

Some checks need a built launcher or a game; the text at the top of each `tools/*_check.py` says so. More about testing, also on
Windows: [Contributing, Testing](../CONTRIBUTING.md#testing).

## With your own disc

Changes you can see or feel in the game need a run in the game. Use an image of your own disc
([which one, and how to make it](DISC.md)) and keep it **outside** the repository folder.

```sh
python3 tools/sa_disc.py check /path/to/your/sa.iso         # is it the right disc
python3 tools/build.py --check-deps                         # what your computer still needs
python3 tools/build.py --recompile /path/to/your/sa.iso     # the first build
build/sa /path/to/your/sa.iso                               # play
```

After a change in `src/`, `python3 tools/build.py` is enough. Test with a copy of your saves ([where they are](SAVES.md)).
An agent can start the game without a window through `tools/gamectl.py`: one game at a time, and stop it afterwards. Then play the
changed part yourself. A hidden run does not replace that.

The build writes translated game code into `generated*/` folders. Keep your agent out of them: that code comes from the disc and must
not end up in a commit, a pull request or a chat.

## The pull request

- **One task, one pull request**, and one open pull request per person at a time. As small as it can be.
- **Say what you ran and paste the real output.** Also say what you did not run, and on which system you tried it.
- **Say that you used AI**, and for what.
- **A person has read all of it and tried it.** For a change in the game, that means in the game.
- Write the description yourself, in a few sentences. Long generated summaries take longer to read than the change.
- No pictures of the game in the commit. Describe what you saw.

A review can take a while, and a "no" can come without a long reason. Accepted changes are tested again before they go in.

## What is not accepted

- Anything from the game: disc images, files or text from the disc, ripped models, textures or sounds, translated or
  decompiled game code, disassembly listings.
- Code copied from other projects without asking first, and anything from leaked or decompiled sources, even if rewritten by an agent.
- Large refactors, formatting sweeps, renames, and "cleanups" nobody asked for.
- Claims about speed without a measurement: same place, same settings, before and after, with the numbers ([Performance](PERFORMANCE.md)).
- Generated files and build output. The exception is a file a tool in this repository writes and a check asks for, such as
  `docs/HELPERS.md`.
- Checks that were removed, skipped or loosened so that a change passes.
- Pull requests nobody ran.
- Releases, signing, updates and the security of multiplayer. The maintainer does these. Found a problem there? Report it, do not send a patch.

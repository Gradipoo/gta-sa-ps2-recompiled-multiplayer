---
name: blast-radius
description: "Find what a change could break somewhere else before it ships, and prove the one fact it is safe because of by running real code. Use for /blast-radius, 'what could this break', or a small crash, sync or save fix nobody fully trusts."
---

# Blast radius

Find what a change breaks somewhere else, before it ships. Listing the callers is not the job, a search does that. The job is
the breakage a search does not show.

## Don't trust your own writeup

A writeup that sounds right reads as convincing whether or not it is true. Find the one or two facts the whole thing depends
on and prove them by running code. For each, get as far down this list as is cheap, and say where it stopped:

1. You said so. Worthless on its own.
2. You pointed at the line: a real `file:line`.
3. You walked the failure step by step and it cannot happen.
4. You ran it: a test or script that calls the real code and fails loudly if you are wrong.
5. You reproduced it in the running game.

Step 4 is usually a small program in `tests/<name>/` with a runner `tools/<name>_check.py`, which needs no disc.

## Steps

1. **Read the change**: the diff, its commits, and what it now does differently, including what the diff does not spell out.
2. **Find the one fact it is safe because of**, such as "this runs only on the game thread" or "an old message still parses".
   If it holds, most risky cases are cleared at once. Spend the time here, not on a long list of maybes.
3. **Look where a search stops**:
   - **The wire.** Message numbers, sizes and field order; what a player on the older build does with the new message; whether
     the network version must go up (`kVersion` in `src/game/sa_net.cpp`, or `kProtocol` in the `protocol.h` under `src/net`
     where that file exists); damaged and cut-off messages.
   - **Every seat.** The host, a joiner, and a third player who only watches the other two. Late joins, joins during a
     cutscene, leaving mid-action, a seat used again by somebody else.
   - **Game memory.** Hard-coded game addresses, pools that move or reuse a slot, overlays that are not loaded, handles kept
     after the thing is gone.
   - **Threads and order.** What runs on the game thread, the network thread and the drawing thread; loading and shutdown.
   - **Saves.** Co-op must never change a player's story save.
   - **Single player.** With multiplayer off: no socket, no thread, nothing different.
   - **Other platforms and switches.** Windows, macOS, Linux and Android; settings and `SA_*` environment switches; Lua and
     CLEO mods that call the changed code.
4. **Be honest about each risk**: a real chance and a real cost. Keep confirmed risks apart from the ones you cleared. A search
   that finds nothing is still an answer. Never make up a caller or an API.
5. **Prove the one fact.** Run the real code and paste what happened. For a live run, follow
   [the verification skill](../../../.cursor/skills/verify-gta-sa-mp/SKILL.md) and its rules about the shared computer.

## What to hand back

- **What it does**, including the part that is not obvious.
- **The one fact it is safe because of**, the step you got it to, and the proof. If you could not prove it, write "unproven".
- **Risks**: how it breaks, `file:line`, how likely, how bad, how to check.
- **Cleared**: what you checked and why it is fine.
- **Before you merge**: the cheapest test that catches the real bug.

This repository is public: leave private paths, names and addresses out of anything that goes on GitHub.

_Adapted from pstack ([licence](../LICENSE-pstack), [what changed](../README.md))._

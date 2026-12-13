# Multiplayer (experimental)

Up to four people, each with their own copy of the game on their own device. One hosts, the others join by address. You see the
others walk, run, jump, carry a weapon and drive. That is all so far: this is a start for people who want to build on it, not a
finished mode. It is off unless you switch it on, and there is no menu for it yet.

Couch co-op (two controllers, one screen) is a different thing and works today: [Two players](CONTROLS.md#two-players).

## Try it

Both sides need the same version of the game. Load a save first or start a new game; you can be anywhere in the world.

| Who | Switch |
|---|---|
| the host | `SA_NET_HOST=7777` (any free port from 1 to 65535; `SA_NET_HOST=192.168.1.20:7777` listens on that address only) |
| everybody else | `SA_NET_JOIN=192.168.1.20:7777` (the host's address, in numbers) |
| the host, if you like | `SA_NET_PLAYERS=2` to `4`: how many may play, the host included (4 by default) |

Put the line into `env.txt` next to `sa.ini` ([how](ENV_OVERRIDES.md)) and restart the game, or set it in a shell. Take it out
again to switch multiplayer off. The log says `[net] hosting on UDP port 7777` and `[net] joined as player 1`.

Two copies on one computer, each with a data folder of its own:

```sh
SA_HOME=/tmp/player0 SA_NET_HOST=127.0.0.1:7777 build/sa /path/to/your/sa.iso
SA_HOME=/tmp/player1 SA_NET_JOIN=127.0.0.1:7777 build/sa /path/to/your/sa.iso
```

Good to know:

- Play with people you trust, at home or over a private network (VPN). Nothing is encrypted and there is no password: whoever
  knows the address can join while a seat is free, and somebody on the same network can read the traffic.
- The host's system may ask whether the game may accept connections. Over the internet, the host's router has to pass the UDP port on.
- Achievements are off from the moment you host or try to join until you close the game.
- Your save stays yours. Nothing is written to it by the other players, and nothing of theirs comes into it.

## What works, what does not

Tried so far: two and three games on one Mac and two on one Windows PC, also over an artificial bad line, and a Windows PC that joined a
Mac over a real network (one minute, both standing still). Not tried: Linux, Android and iOS (the same code is built there), four real games, long sessions, and playing a mission while connected.
Reports are welcome.

| Works | Does not exist yet |
|---|---|
| up to 4 players, joining and leaving at any time | a menu, player names, chat |
| the others as people: walk, run, sprint, jump, lie dead, the weapon in hand | aiming, shooting, fighting, crouching, swimming and climbing as such (they glide) |
| the others in cars and on motorbikes, with the right model, colours and tilt | passengers, doors, wheels that steer, lights, sirens, damage you can see; the driver of a train or of a car added by a mod is not shown |
| pausing: the others stay connected; somebody who pauses for over 10 s is not shown until they are back | hurting each other: a copy of a player cannot be hurt and does not shoot (being run over by somebody's car has not been looked at) |
| interiors: you see each other when both are in the same one | the same traffic, pedestrians, police, weather, time of day and pickups: every game has its own |
| | missions together, and the host's progress for everybody |

The others wear fixed bodies (player 0 looks like CJ, then green, purple, yellow). A car that bumps into another player's car moves only
the car of the person who is driving it; the copy stays on its track.

## How it is built

**Every device runs the whole game, and every person or car is simulated by exactly one device.** There is no server that runs the
world. Your game decides everything about you and tells the others about 30 times a second. In their games you are a *ghost*:
an ordinary pedestrian that is made with the game's own script commands, is told to walk, run or stand so that the game animates it,
and is put where you were a moment ago every frame. Other games cannot be kept in step by sending only button presses: the frame
rate is free, the streaming depends on the disc and the memory, and the game's random numbers depend on both.

Guests talk to the host only; the host passes their states on.

| File | What is in it |
|---|---|
| [`src/net/protocol.h`](../src/net/protocol.h) | every message, byte by byte, and all the checks. The one place that says what is on the wire |
| [`src/net/interp.h`](../src/net/interp.h) | turns the states that arrive into a smooth path: shown 100 ms late, carried on for up to 250 ms when nothing comes, a jump when two states are over 30 m apart |
| [`src/net/udp.h`](../src/net/udp.h), `udp.cpp` | the UDP socket (Windows, macOS, Linux, Android, iOS) and the artificial bad line for tests |
| [`src/net/session.h`](../src/net/session.h), `session.cpp` | host, join, seats, keep-alive, timeouts, limits. Knows nothing about the game |
| [`src/game/sa_net.h`](../src/game/sa_net.h), `sa_net.cpp` | the game's side: reads your player, makes and moves the ghosts, the `net` command |
| [`tests/net/net_test.cpp`](../tests/net/net_test.cpp) | the test without a game |
| [`tools/net_live_check.py`](../tools/net_live_check.py) | the test with real games |

There is no extra thread. The session is served once a frame on the game's thread, and from the window's loop while the game
stands (pause menu, loading). With multiplayer off that is one read of a flag per frame, and no socket exists.

### The protocol in short

Version 1. UDP, one message per datagram, little endian, fixed sizes, nothing longer than 76 bytes.

1. The guest sends `Hello` (64 bytes) with the protocol number and the game's version.
2. The host answers `Challenge` with a cookie made from the guest's address and a secret, and remembers nothing.
3. The guest repeats `Hello` with the cookie. The host gives it a seat and a random token (`Welcome`), or says why not (`Refuse`:
   full, other protocol, other version).
4. From then on every datagram carries the token and must come from the same address. `State` goes out 30 times a second, `Ping` every
   second; 10 seconds of silence end the connection. `Leave` is the polite way out.

One player sends about 3 kB/s, UDP headers included. A host with three guests sends about 28 kB/s.

### Rules for what comes in

A datagram is hostile until every byte has been checked. Please keep it that way:

- `decodeMessage()` is the only way in. It checks length, protocol, type, player number, model, weapon, flags, and that every float is
  finite and inside the world. A message is used whole or dropped whole.
- The host takes a state only from the seat it belongs to.
- There are limits per guest, for all strangers together, and per frame.
- Nothing that arrives is an address, a script, a command, a file name or a text. A ghost is made from checked numbers, and writes go
  only to a person or car this game made itself and still finds in its pool.
- The log names player numbers, never addresses. Problem reports show that `SA_NET_HOST` / `SA_NET_JOIN` are set, not their values.

## Limits of the game's code

The console game has room for two players. These are the places that stand in the way; the addresses are those of the one supported
disc (`SLUS_209.46`, v1.03). Look up more with `python3 tools/guestfn.py` and `tools/guestfield.py`.

| What | Where | Why it matters |
|---|---|---|
| two player records | `CWorld::Players`, `0x7095D0`, 2 x `0x1BC` bytes | a third "real" player has no record: ghosts are pedestrians instead |
| two pads | `CPad::Pads`, `0x700B40` | the same for input |
| who is the player | `FindPlayerPed`, `0x264040`, called from 677 places | most code asks for player 0; enemies, police and missions look at that one |
| the second player must stay close | `0x2A0410`: a message at 85 m, the end of co-op at 100 m | a reason not to build on the couch co-op player |
| one camera | `0x6FE530` | the world is loaded around one place: fine here, as everybody has their own game |
| one interior at a time | `CGame::currArea`, `0x66B868` | players in different interiors cannot be shown to each other |
| room for people and cars | pools at `0x66B918` and `0x66B91C`, 140 each by default, up to 220 | shared traffic has to fit in next to the game's own |

## Open tasks

In an order that makes sense. Each can be a pull request of its own; say in an issue which one you take.

0. **Try it on real devices** (small). Two computers, a computer and a phone, Wi-Fi with losses; iOS asks for permission to use the local
   network and may need a text for that in its `Info.plist`. Two people in the same spot, hours of play, saving, missions, cutscenes.
1. **Menu page** (small). Host / join / leave, the address, what went wrong. Start: `g_session` and `startSession()` in `sa_net.cpp`, the pages
   in `src/ui/`, texts through `tr()`.
2. **Markers and names** (small to medium). The other players on the radar and a name over their heads. The name is the first text on the wire: fixed
   length, letters checked, drawn and nothing else. New field, new protocol number.
3. **Clothes** (medium). Show the player's real clothes instead of a fixed body. Start: `kBodies` in `sa_net.cpp`.
4. **Crouch, swim, climb, aim** (medium). More flags and the aim direction in `State`, the matching tasks in `animateGhost()`.
5. **Better cars** (medium). Steering, lights, siren, doors, visible damage, passengers.
6. **Same time and weather** (small). The host's clock and weather, sent every few seconds, checked against the game's lists.
7. **Shots and damage** (large). The shooter's game says "I hit player n with weapon w"; the victim's game decides what it costs. Never let a
   packet set somebody's health. Needs a reliable message type (numbered, repeated until confirmed), which `session.cpp` does not have yet.
8. **Finding games at home** (small). A broadcast on the local network, sent only while the join page is open.
9. **Shared traffic and pedestrians** (large). Each car or person near several players belongs to one device, usually the closest; it hands
   over when that changes. Needs ids, a budget per second, and the game's own generation switched off around shared ones.
10. **Police** (large, after 7 and 9).
11. **The host's progress** (large). Guests get the host's world state (what is unlocked, which pickups are gone) without their own save being
    touched. No files over the network: a checked list of values.
12. **Missions** (very large). Only the host's script runs; guests are extra people in it. Start with one simple mission and a list of which
    commands ask for "the player". Do not start here.

## Tests

```sh
python3 tools/net_check.py          # seconds, no game: packets, broken packets, whole sessions on 127.0.0.1, a bad line, a flood

# two (or --players 3, 4) real games without a window; needs your disc and a build
python3 tools/net_live_check.py --exe build/sa --iso /path/to/your/sa.iso --data EMPTY_FOLDER
python3 tools/net_live_check.py --exe build/sa --iso /path/to/your/sa.iso --data EMPTY_FOLDER --link 50 20 5
```

`--link DELAY JITTER LOSS` makes every datagram 50 to 70 ms late and loses 5 %. The live test prints how far each ghost is from the path
the player took and from where the player is now. On a quiet computer the first is 0.03 m or less on
average; the second is what the 100 ms and the way cost, about 0.6 m for somebody running and 3 m for a car at 30 m/s. When a game stalls for
a moment, its car is shown up to 8 m too far ahead for that moment. Run the test on a computer that is not busy: with many other programs
running the games answer too rarely and it fails. In a running game with the control channel, the command `net` shows the session and
everybody's position, and `net link 50 20 5` makes the line bad.

## A pull request needs

- What [Contributing](../CONTRIBUTING.md) asks of every change, and `net_check.py` green. A new message or field: a test that it survives the round trip, and that
  cut-off, random and out-of-range versions are dropped.
- A new `kProtocol` when anything on the wire changes.
- With multiplayer off: no socket, no thread, nothing different.
- The numbers of `net_live_check.py` when the change touches movement. Say on which systems you tried it.
- Your own code. Other projects have solved many of these problems, and reading how they are designed helps:
  [MTA:SA](https://github.com/multitheftauto/mtasa-blue) (GPL-3.0), [open.mp](https://github.com/openmultiplayer/open.mp) (MPL-2.0),
  [CoopAndreas](https://github.com/Tornamic/CoopAndreas) (GPL-3.0), [SA:COOP](https://github.com/Karimov-Akbar/sa-coop) (MIT). They are made for the PC game, so their
  addresses and structures do not fit here, and nothing in this repository is taken from them. Do not bring code from leaked sources, or
  from a project whose licence does not allow it; if you do use code whose licence fits, name the source and keep its notice.

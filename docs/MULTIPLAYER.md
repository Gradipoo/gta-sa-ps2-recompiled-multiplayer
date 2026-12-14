# Multiplayer

Up to four people in one San Andreas, each with their own copy of the game on their own computer or phone. One starts a game, the
others join. You see each other in the same streets, drive, ride in each other's cars and shoot out of them. It is new and
experimental: expect rough edges, and please report them.

Couch co-op (two controllers, one screen) is a different thing: [Two players](CONTROLS.md#two-players).

## Play

Everybody needs the same version of the game. Load a save or start a new game first, then open **F2 > Multiplayer**.

- **To host:** *Start a game*, choose how many can play, press *Start the game for others*. The page shows your addresses and an
  eight-letter **join code**. Tell your friends the code, and the address that fits: *Your address* for the same Wi-Fi or cable network, *In
  another network* for a hotspot your phone or computer has opened, *In your VPN* for Tailscale, ZeroTier and the like.
- **To join:** games on the same Wi-Fi or cable network are listed by themselves. Choose one and type the code. *Join by
  address* is for a game that is not listed.
- **Your name** is made up at first, such as `pickle16`. Change it on the same page.
- **Over the internet:** use a VPN that puts you in one network, such as Tailscale or ZeroTier, and join by address. (Passing UDP port
  7777 on in the host's router works too, but opens the port to everybody. Keep the join code on then.)

Good to know:

- Your system may ask whether the game may accept connections or use the local network. Multiplayer needs a yes.
- Your save stays yours. Money, weapons and progress are your own, and nothing of the others gets into your save. You can save while
  you play together.
- Missions cannot be started while you are connected, and you have to finish or leave one before you host or join.
- Achievements are off from the moment you host or join until you close the game.

### What you share

| Shared | Everybody has their own |
|---|---|
| the other players: walking, running, jumping, crouching, aiming and shooting, their weapon, their car with its colours | the police and the wanted level |
| names over their heads, dots on the radar and the map | money, weapons, health, clothes, progress |
| the host's time of day and weather | pickups, parked cars of missions, garages |
| traffic and pedestrians, while you are within about 80 m of each other | traffic and pedestrians, when you are further apart |

**Riding along.** Stand next to a friend's car and press the button that enters cars. Press it again to get out. You have to be on foot: in a
car of your own the button gets you out of that one first. A car takes as many friends as it has seats; bicycles, tanks and toy cars take none.
With a pistol, a Micro
SMG or another small gun in your hand, the fire button or the look left / right buttons lean you out of the window; aim with the camera.

**How far apart?** As far as you like: the whole map. Beyond 200 m you do not see each other in the world any more, only on the map.

**The pause menu** stops only your own game. The others see you stand there, and your car keeps the friends who ride along.

**A car that blows up** blows up for everybody, and whoever sits in it dies.

**Rules.** The host chooses two things for everybody, before or during the game; the guests see them on the same page:

- *Trainer and cheats*: allowed, or off for everybody, the host included. Off covers the F5 trainer's actions, god mode and the other permanent
  switches, and the game's own cheat codes. Mods keep working, and a mod can still change the game. (New, not played yet.)
- *Players can hurt each other*: off at the start. On, bullets, fists, explosions and cars hurt the other players, and everybody reads who got
  whom. God mode protects whoever uses it, so a fair fight needs the trainer off. (New, not played yet.)

**Interiors.** You see each other when both are in the same one.

### Not there yet

- Missions together, and the host's progress for everybody.
- The others' real clothes: players 1 to 4 are CJ and three gang members.
- Swimming and climbing (they glide), steering wheels, opening doors, visible damage, trains.
- Chat.
- Grenades, rockets and fire thrown by another player.
- With the trainer allowed, everybody uses their own: god mode, money and weapons stay their own, a car they make and drive is seen by all, the
  time and the weather are always the host's.

What has been tried: a Windows PC and a Mac in different places, over the internet through Tailscale (about 50 ms); four games on one Mac, also
over an artificial bad line. Not yet: phones, Linux, a hotspot, a whole evening with real people.

## Who can join, who can read it

- **With the join code** (the default) only people who have it get in, and everything after the first greeting is encrypted. Somebody
  on the same Wi-Fi sees that you play, not what, and cannot change or repeat anything.
  Without the code they can still read that a game is there: the host's name, how many play, and how large each message is. Somebody who
  recorded your session and learns the code later can read the recording, so do not post the code.
- **With the code off**, anybody who can reach your computer can join while a seat is free, and somebody on the same network can read along.
- **The people you let in** can do what a player can: run into you, take a car from your street, cheat with their own money and health. They
  cannot reach your files, your save, your mods or anything else on your computer. No message can carry a command, a file name or a script;
  each one is a fixed list of numbers, and every number is checked before it is used.
- **Players see each other's network address**: the guests the host's, the host the guests'. Any direct connection works that way.
- Somebody who knows the address can send junk to it. The game limits what it reads and drops what does not fit. A real flood can still
  fill an internet line, as with any other program; end the game then.

No encryption makes a game safe from a mistake in its own code. Play with people you know, and keep the game up to date.

## For modders

Mods see the other players and can talk to the same mod in the other games: the `multiplayer` calls, [MODS.md](MODS.md#multiplayer-06). The example is
[`multiplayer-tag`](../examples/mods/multiplayer-tag), a game of tag in about 60 lines.

Mods are never sent over the network, and none is switched off. Everybody installs their own; the same ones for everybody is best.

| Mod | When the others do not have it |
|---|---|
| looks (textures, models, sounds, interface) | you see it, they see the normal game |
| a vehicle in place of one of the game's | each sees their own version |
| a vehicle added with a new number | they see the game's vehicle it is made from |
| houses and roads | you may stand in a wall that only they have. Both get a message when the map mods differ |
| scripts | work for the one who has them. The time and the weather are always the host's |

## Without the page

| Who | Switch |
|---|---|
| the host | `SA_NET_HOST=7777` (a free port; `SA_NET_HOST=192.168.1.20:7777` listens on that address only) |
| everybody else | `SA_NET_JOIN=192.168.1.20:7777` |
| both | `SA_NET_CODE=ABCD2345`: the join code. Without it the game is open to everybody who knows the address |
| the host | `SA_NET_PLAYERS=2` to `4` |

Put the lines into `env.txt` next to `sa.ini` ([how](ENV_OVERRIDES.md)), or set them in a shell. Two copies on one computer, each with a data
folder of its own:

```sh
SA_HOME=/tmp/player1 SA_NET_HOST=127.0.0.1:7777 build/sa /path/to/your/sa.iso
SA_HOME=/tmp/player2 SA_NET_JOIN=127.0.0.1:7777 build/sa /path/to/your/sa.iso
```

## How it is built

**Every device runs the whole game, and every person or car is simulated by exactly one device.** There is no server that runs the
world. Sending only button presses, as old strategy games do, cannot work here: the frame rate is free, the streaming depends on the disc and
the memory, and the game's random numbers depend on both. After a minute two games would show two different cities.

**Players.** Your game decides everything about you and tells the others 30 times a second. In their games you are a *ghost*: an ordinary
pedestrian made with the game's own script commands, told to walk, run, aim or stand so that the game animates it, and put where you were a
tenth of a second ago every frame. That tenth is what makes the movement smooth: there is nearly always a newer position to move towards.

**The streets.** Two players within 80 m share one traffic. The one with the lower number makes new cars and people, the other's
generators pause. Each car and person belongs to the game that made it; about 15 times a second that game sends the ones near the other
player, who shows copies 170 ms late. Up to 56 are sent, the nearest first. Beyond 110 m both make their own again; what is
already there stays visible to the other player up to about 180 m.

- You shoot a copy: your game tells the owner how much it lost, and the owner decides what happens.
- You get into a copy: it becomes your game's own car, and the old owner removes its one.
- A copy is never told on as one's own, also not in the moment it is being removed: with four players the others would copy the copy.

**Passengers.** A passenger is put into a seat of the driver's ghost car with the game's own command, so doors, camera and radio behave. Leaning out
and shooting is what the game's own drive-by missions use.

**Missions** are held back by the game's own "a mission is running" flag. It is taken back, with the dots on the map, right before a save
is written, so a save made while you play together is like any other.

Guests talk to the host only; the host passes their states on.

| File | What is in it |
|---|---|
| [`src/net/protocol.h`](../src/net/protocol.h) | every message, byte by byte, and all the checks. The one place that says what is on the wire |
| [`src/net/seal.h`](../src/net/seal.h) | the encryption |
| [`src/net/interp.h`](../src/net/interp.h) | turns the states that arrive into a smooth path: carried on for up to 250 ms when nothing comes, a jump when two states are over 30 m apart |
| [`src/net/udp.h`](../src/net/udp.h), `udp.cpp` | the UDP socket (Windows, macOS, Linux, Android, iOS) and the artificial bad line for tests |
| [`src/net/session.h`](../src/net/session.h), `session.cpp` | host, join, seats, keep-alive, timeouts, limits, messages that always arrive. Knows nothing about the game |
| [`src/net/finder.h`](../src/net/finder.h), `finder.cpp` | looks for games in the home network while the page is open |
| [`src/game/sa_net.h`](../src/game/sa_net.h), `sa_net.cpp` | the game's side: you, the ghosts, riding along, names, dots, time, weather, the `net` command |
| [`src/game/sa_net_crowd.h`](../src/game/sa_net_crowd.h), `sa_net_crowd.cpp` | the shared streets |
| [`src/ui/multiplayer_page.h`](../src/ui/multiplayer_page.h), `multiplayer_page.cpp` | the page |

There is no extra thread. The session is served once a frame on the game's thread, and from the window's loop while the game
stands (pause menu, loading). With multiplayer off that is one read of a flag per frame, and no socket exists.

### The protocol in short

Version 4. UDP, one message per datagram, little endian, nothing longer than 1200 bytes.

1. The guest sends `Hello` with the protocol number and the game's version.
2. The host answers `Challenge`: a cookie made from the guest's address and a secret, and a random salt. It remembers nothing, so forged
   sender addresses cost it next to nothing.
3. Both make a key from the join code and the salt (PBKDF2-HMAC-SHA256, 20000 rounds). The guest repeats `Hello` with the cookie and a proof that it has
   the key. The host answers `Welcome` with a seat, a token and its own proof, or `Refuse` with the reason.
4. From then on every datagram is encrypted with ChaCha20-Poly1305, with a key of its own for each guest and direction and a counter that
   makes a repeated one worthless.

| Message | How often | What |
|---|---|---|
| `State` | 30 a second | where a player is and what they do |
| `Crowd` | 15 a second, when streets are shared | cars and people near the other player |
| `Ping`, `Pong` | once a second | the names, the host's clock and weather, the delay |
| `Event`, `EventAck` | when something happens | numbered and repeated until confirmed: damage, a taken car, a mod's message |
| `Leave` | at the end | 10 seconds of silence end a connection too |

A `State` with everything around it is about 130 bytes, so a player sends about 4 kB/s. The streets add up to 35 kB/s for each player who is connected.

### Rules for what comes in

A datagram is hostile until every byte has been checked. Please keep it that way:

- `decodeMessage()` is the only way in. It checks length, protocol, type, player number, model, weapon, flags, and that every float is
  finite and inside the world. A message is used whole or dropped whole.
- The host takes a state only from the seat it belongs to.
- There are limits per guest, for all strangers together, and per frame.
- Nothing that arrives is an address, a script, a command or a file name. The only text is a player's name: 15 letters, digits, spaces and
  `. _ -`, drawn and nothing else.
- A packet never sets a player's health. It can report a hit, which counts only when the host lets players hurt each other. A mod gets numbers, and only for events it asked for.
- The log names player numbers, never addresses. Problem reports show that `SA_NET_HOST` / `SA_NET_JOIN` are set, not their
  values, and leave out the join codes, the address and the name that `sa.ini` keeps (`net.*`). Settings profiles leave out all of `net.*`.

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
| room for people and cars | pools at `0x66B918` and `0x66B91C`, 140 each by default, up to 220 | the shared cars and people have to fit in |

## Open tasks

Each can be a pull request of its own; say in an issue which one you take.

1. **Try it on real devices** (small). A computer and a phone, a hotspot, Wi-Fi with losses, hours of play. An iPhone asks every address of its
   network one by one, because Apple allows no question to all at once; that has not been tried on a device. Some Wi-Fi routers block the
   search; *Join by address* is for those.
2. **Clothes** (medium). Show the player's real clothes instead of a fixed body. Start: `kBodies` in `sa_net.cpp`.
3. **Swim, climb, fight** (medium). More flags in `State`, the matching tasks in `animateGhost()`.
4. **Better cars** (medium). Steering, doors, visible damage.
5. **Hurting each other** (small). It works like this: `hurtGhost()` in `sa_net.cpp` sees what a friend's copy lost, asks the game whether this player
   did it, and sends an `Event`; the friend's game takes it in `takeHit()`. Missing: which weapon it was, a score, teams.
6. **Chat** (medium). The first longer text on the wire: length, letters, how often, and a way to mute somebody.
7. **Police together** (large). Whose crime it was, and who is chased.
8. **The host's progress** (large). Guests get the host's world state (what is unlocked, which pickups are gone) without their own save being
   touched. No files over the network: a checked list of values.
9. **Missions** (very large). Only the host's script runs; guests are extra people in it. Start with one simple mission and a list of which
   commands ask for "the player".

## Tests

```sh
python3 tools/net_check.py          # seconds, no game: packets, broken packets, the encryption, whole sessions on 127.0.0.1, a bad line, a flood

# real games without a window; they need your disc and a build
python3 tools/net_echo_check.py --exe build/sa --iso /path/to/your/sa.iso --data EMPTY_FOLDER
python3 tools/net_play_check.py --exe build/sa --iso /path/to/your/sa.iso --data EMPTY_FOLDER --shots PICTURES
python3 tools/net_hard_check.py --exe build/sa --iso /path/to/your/sa.iso --data EMPTY_FOLDER
python3 tools/net_soak_check.py --exe build/sa --iso /path/to/your/sa.iso --data EMPTY_FOLDER --minutes 20
python3 tools/net_live_check.py --exe build/sa --iso /path/to/your/sa.iso --data EMPTY_FOLDER --link 50 20 5
```

`net_echo_check.py` runs four games: one player gets out of and into a car, and every game must hold exactly one of it.

`net_play_check.py` does what players do: host on the page, find the game, a wrong code, the right one, time and weather, the streets, a ride, a
drive-by, far apart and back, a third player.

`net_hard_check.py` tries what goes wrong easily: vehicles without a seat for a friend, two players at the same car, boats, aircraft, swimming, an
explosion, deaths, the pause menu, loading a save, houses, a host who stops, a line that is cut. It also works with a game on another computer (its first lines say how).

`net_soak_check.py` lets four games do random things on a bad line and asks after every round whether all still run and everybody is seen where they are.

`net_live_check.py` measures how exact the movement is. `--link DELAY JITTER LOSS` makes every datagram 50 to 70 ms late and loses 5 %. It prints
how far each ghost is from the path the player took (0.03 m or less on average on a quiet computer) and from where the player is now: what
the 100 ms and the way cost, about 0.6 m for somebody running and 3 m for a car at 30 m/s. Run it on a computer that is not busy.

In a running game with the control channel, the command `net` shows the session and everybody's position, and `net link 50 20 5` makes the
line bad.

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

#!/usr/bin/env python3
"""Who is in the session and where, read from the game's `net` answer (src/game/sa_net.cpp), for the multiplayer checks.

The answer is one long line of key=value words. For every other player N: pN = its copy here (away|foot|car|ride, x, y, z, gait,
weapon, health), gN = the copy's handles (person, car, weapon, firing), sN = made/loose/gliding and where the player says it is.
status() and puppets() give the same facts in the rows the older checks read (`| player 1 active=1 puppet=1 pos=...`,
`| 1 ped=... pos=... hp=... veh=...`), so those need no parser of their own. The number of a copy is its player's number.
The health is the one the player's own game reports."""
import re

from gamectl import reply_fields

CODE = "ABCD2345"  # host and joiners must give the same join code; a name in its place is a wrong code


def players(reply):
    """{number: {'body', 'at' (the copy here), 'says' (its own game), 'health', 'ped', 'car'}} of everybody else"""
    w, out = reply_fields(reply or ""), {}
    for key, value in w.items():
        m = re.fullmatch(r"p(\d)", key)
        if not m:
            continue
        n, p = int(m.group(1)), value.split(",")
        g = (w.get("g%d" % n) or "0,0,0,0").split(",")
        s = (w.get("s%d" % n) or "").split(",")
        at = tuple(float(v) for v in p[1:4])
        out[n] = {"body": p[0], "at": at, "says": tuple(float(v) for v in s[3:6]) if len(s) >= 6 else at,
                  "health": int(float(p[6])), "ped": int(g[0]), "car": int(g[1])}
    return out


def phase(reply):
    """off | hosting | joining | joined | looking | ended | "" """
    w = (reply or "").split()
    return w[1] if len(w) > 1 and w[0] == "ok" else ""


def not_together(replies):
    """what is missing until all these games (the host first) see each other: [] when nothing is"""
    bad = []
    for i, r in enumerate(replies):
        want, seen = "hosting" if i == 0 else "joined", players(r)
        if phase(r) != want:
            bad.append("game %d is %s, not %s%s" % (i, phase(r) or "silent", want, " " + r[r.index("("):] if "(" in (r or "") else ""))
        elif len(seen) != len(replies) - 1:
            bad.append("game %d sees %d players, not %d" % (i, len(seen), len(replies) - 1))
    return bad


def seat_rows(reply):
    w = reply_fields(reply or "")
    return "ok %s me=%s" % (phase(reply), w.get("id", "-1")) + "".join(
        " | player %d active=1 puppet=%d pos=%.1f,%.1f,%.1f veh=%d states=%s" % ((n, -1 if p["body"] == "away" else n) + p["says"] + (int(p["body"] in ("car", "ride")), w.get("received", "0")))
        for n, p in sorted(players(reply).items()))


def puppet_rows(reply):
    here = {n: p for n, p in players(reply).items() if p["body"] != "away"}
    return "ok %d" % len(here) + "".join(" | %d ped=%08x pos=%.2f,%.2f,%.2f hp=%d veh=%08x" % ((n, p["ped"] & 0xFFFFFFFF) + p["at"] + (p["health"], p["car"] & 0xFFFFFFFF))
                                         for n, p in sorted(here.items()))


def status(g, timeout=20):
    return seat_rows(g.send("net", timeout))


def puppets(g, timeout=20):
    return puppet_rows(g.send("net", timeout))

#!/usr/bin/env python3
"""A stand-in for the game in tests/tools/test_mp_tools.py: answers the control channel as src/game does, for the commands that
tools/mp/stage.py sends, and nothing else (an unknown word is an error, as in the game). Several of them share a session through a file.
FAKE_DIR: that file's folder. FAKE_FAULT: unshared (friends never hear of a mission), frozen (no frames), lost (a copy far off),
code (the host has another join code)."""
import json
import os
import socketserver
import sys
import time

PORT, DIR, FAULT = int(os.environ["PS2X_CONTROL_PORT"]), os.environ["FAKE_DIR"], os.environ.get("FAKE_FAULT", "")
S = {"step": 0, "frames": 0.0, "at": time.time(), "net": None, "seat": -1, "quest": -1, "cuts": 0, "code": ""}


def session(change=None):
    path = os.path.join(DIR, "session%s.json" % S["net"])
    try:
        with open(path) as f:
            d = json.load(f)
    except (OSError, ValueError):
        d = {"code": "", "seats": [], "mission": -1}
    if change:
        change(d)
        with open(path + ".%d" % PORT, "w") as f:
            json.dump(d, f)
        os.replace(path + ".%d" % PORT, path)
    return d


def frames():
    now = time.time()
    if FAULT != "frozen":
        S["frames"] += (now - S["at"]) * (3000 if S["step"] else 60)
    S["at"] = now
    return int(S["frames"])


def net(rest):
    w = rest.split()
    if not w:
        if S["net"] is None:
            return "ok off meet=off requests=0 card=0/0"
        d = session()
        if S["seat"] < 0:
            return "ok ended id=-1 players=0 meet=off (The join code is wrong)"
        out = "ok %s id=%d players=%d ping=1 received=5 meet=off me=foot,1.000,2.000,3.000,0.000,0.00 seat=0" % ("joined" if S["seat"] else "hosting", S["seat"], len(d["seats"]))
        for n in d["seats"]:
            if n != S["seat"]:
                out += " p%d=foot,%.3f,2.000,3.000,-1,0,100 g%d=%d,0,0,0 a%d=0 s%d=0,0,0,1.000,2.000,3.000,0.0000" % (n, 90.0 if FAULT == "lost" else 1.0, n, 256 + n, n, n)
        return out + " rules=0 radio=0"
    if w[0] == "host":
        S["net"], S["seat"] = w[1], 0
        session(lambda d: d.update(code="other" if FAULT == "code" else w[2] if len(w) > 2 else "", seats=[0], mission=-1))
        return "ok"
    if w[0] == "join":
        S["net"] = w[1].split(":")[1]
        if session()["code"] == (w[2] if len(w) > 2 else ""):
            S["seat"] = PORT % 100
            session(lambda d: d["seats"].append(S["seat"]))
        return "ok"
    return "error usage: net [host [ADDRESS:]PORT | join ADDRESS:PORT | leave]"


def quest(w):
    if w[0] == "start":
        if S["quest"] >= 0:
            return "error The game is already on a mission: finish it first"
        S["quest"], S["cuts"] = int(w[1]), 2
        session(lambda d: d.update(mission=S["quest"]))
        return "ok started %s x" % w[1]
    if w[0] == "abort":
        S["quest"] = -1
        session(lambda d: d.update(mission=-1))
        return "ok"
    return "ok lastdiff=0/0 state=%s idx=%d geom=1 onmission=%d" % ("running" if S["quest"] >= 0 else "idle", S["quest"], S["quest"] >= 0)


def reply_to(line):
    w = line.split()
    if w[0] == "ping":
        return "ok"
    if w[0] == "ctx":
        return "ok foot 00000100 00000000 menu=0"
    if w[0] == "press":
        S["cuts"] = max(0, S["cuts"] - 1)
        return "ok"
    if w[0] == "timing" and w[1] in ("step", "cap"):
        if w[1] == "step":
            frames()
            S["step"] = int(w[2])
        return "ok"
    if w[0] == "trainer" and w[1] == "ticks":
        return "ok %d" % frames()
    if w[0] == "trainer" and w[1] == "area":
        return "ok currArea 0"
    if w[0] == "trainer" and w[1] == "status":
        return "ok ped=100 pos=1.0,2.0,3.0"
    if w[0] == "trainer" and w[1] == "quest":
        return quest(w[2:])
    if w[0] == "net":
        return net(line[4:])
    if w[0] == "coopstory":
        host = S["seat"] == 0
        return "ok online=1 mission=%d inCut=%d cut=X cutSeq=%d | hostMission=%d" % (S["quest"], S["cuts"] > 0, S["cuts"], -1 if host or FAULT == "unshared" else session()["mission"])
    return "error unknown command '%s'" % w[0]


class Handler(socketserver.StreamRequestHandler):
    def handle(self):
        line = self.rfile.readline().decode().strip()
        if line == "quit":
            self.wfile.write(b"ok\n")
            self.wfile.flush()
            os._exit(0)
        self.wfile.write((reply_to(line) + "\n").encode())


class Server(socketserver.TCPServer):
    allow_reuse_address = True


print("[mapsave] SAVE LOADED", flush=True)
with Server(("127.0.0.1", PORT), Handler) as srv:
    srv.serve_forever()
sys.exit(0)

#!/usr/bin/env python3
"""A fake RetroAchievements server for the sign-in, network and session checks (docs/ACHIEVEMENTS.md "Tests").
Made-up everything: the user, the password, the token, the game, the set. Binds 127.0.0.1 only. Never talks to the real server.

    python3 tests/achievements/fake_ra_server.py [--port N] [--set FILE]   prints "PORT <n>" and serves until killed

Control (plain HTTP on the same port):
    POST /__ctl   body  api=<name or *>&mode=<mode>      the mode of one api call (or of every call with *)
    GET  /__log   the requests so far as JSON: api, method, user-agent, whether a password / token field was present, the achievement id
                  of an award (never a value of a password or a token)
    POST /__reset clears the log and the modes
Modes: ok, already (an award: the user already has it), refuse (an award: refused with a message), expired (a token login answers expired_token), bad (login says invalid_credentials), 429, 500, slow (waits 30 s), cut (the
connection is closed with no answer), notjson (HTML with 200), oversized (6 MB), redirect (302 to another host), redirect-same (307 to the
same server), 404, empty.
"""
import argparse
import json
import re
import struct
import sys
import threading
import time
import urllib.parse
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

USER, DISPLAY, PASSWORD, TOKEN = "FakePlayer", "FakePlayer", "fake-pass-9f3k-not-real", "FAKE0TOKEN7c1d0e"
KNOWN_HASH = "fe8b1b6c64c24e7eaaef6de8af1aeb9e"  # the project's disc (a public hash); another hash is "unknown game"
GAME_ID = 4242
STATE = {"modes": {}, "log": [], "awards": [], "lock": threading.Lock(), "set": None, "port": 0, "unlocked": []}


def png(w=16, h=16, name=""):
    # a badge picture whose colour follows its name (the page's pictures show different badges); a "_lock" name is grey
    n = zlib.crc32(name.encode()) & 0xFFFFFF
    rgb = [90, 90, 90] if name.endswith("_lock") else [60 + (n & 0xFF) % 160, 60 + ((n >> 8) & 0xFF) % 160, 60 + ((n >> 16) & 0xFF) % 160]
    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + bytes(rgb + [255]) * w for _ in range(h))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")


class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def handle_one_request(self):
        try:
            super().handle_one_request()
        except (BrokenPipeError, ConnectionResetError):
            self.close_connection = True  # the client gave up (a size limit, a timeout, a quit): not an error here

    def reply(self, code, body, ctype="application/json", extra=None):
        if isinstance(body, (dict, list)):
            body = json.dumps(body, separators=(",", ":"))
        if isinstance(body, str):
            body = body.encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def body(self):
        n = int(self.headers.get("Content-Length") or 0)
        return self.rfile.read(n).decode("utf-8", "replace") if n else ""

    def do_GET(self):
        p = urllib.parse.urlparse(self.path)
        if p.path == "/__log":
            with STATE["lock"]:
                return self.reply(200, STATE["log"])
        if p.path.startswith("/Badge/") or p.path.startswith("/UserPic/"):
            mode = STATE["modes"].get("badge", STATE["modes"].get("*", "ok"))
            with STATE["lock"]:
                STATE["log"].append({"api": "badge", "path": p.path, "method": "GET", "ua": self.headers.get("User-Agent", "")})
            if p.path.endswith("big.png"):
                return self.reply(200, b"\x89PNG\r\n\x1a\n" + b"\0" * 400000, "image/png")
            if p.path.endswith("notpng.png"):
                return self.reply(200, b"<html>no</html>", "image/png")
            return self.reply(200, png(64, 64, p.path.rsplit("/", 1)[-1][:-4]), "image/png")
        if p.path == "/dorequest.php":
            return self.api(dict(urllib.parse.parse_qsl(p.query)), "GET")
        self.reply(404, "")

    def do_POST(self):
        p = urllib.parse.urlparse(self.path)
        data = self.body()
        if p.path == "/__ctl":
            q = dict(urllib.parse.parse_qsl(data))
            with STATE["lock"]:
                STATE["modes"][q.get("api", "*")] = q.get("mode", "ok")
            return self.reply(200, {"ok": True})
        if p.path == "/__reset":
            with STATE["lock"]:
                STATE["modes"].clear()
                STATE["log"].clear()
                STATE["awards"].clear()
            return self.reply(200, {"ok": True})
        if p.path == "/dorequest.php":
            q = dict(urllib.parse.parse_qsl(p.query))
            q.update(dict(urllib.parse.parse_qsl(data)))
            return self.api(q, "POST")
        self.reply(404, "")

    def api(self, q, method):
        api = q.get("r", "")
        ua = self.headers.get("User-Agent", "")
        entry = {"api": api, "method": method, "ua": ua, "ctype": self.headers.get("Content-Type", ""), "has_password": "p" in q, "has_token": "t" in q}
        if api == "awardachievement":
            entry["a"] = q.get("a")
            entry["h"] = q.get("h")
            entry["o"] = q.get("o")  # seconds since the unlock (a resent unlock)
            entry["u"] = q.get("u")  # the made-up user the award is for
            entry["m"] = q.get("m")
        if api == "unlocks":
            entry["g"] = q.get("g")
            entry["h"] = q.get("h")
        if api in ("gameid", "achievementsets"):
            entry["hash_known"] = q.get("m") == KNOWN_HASH
        with STATE["lock"]:
            STATE["log"].append(entry)
            mode = STATE["modes"].get(api, STATE["modes"].get("*", "ok"))
        if mode == "429":
            return self.reply(429, "Too Many Requests", "text/plain")
        if mode == "500":
            return self.reply(500, "<html><title>Internal Server Error</title></html>", "text/html")
        if mode == "404":
            return self.reply(404, "<html><title>Not Found</title></html>", "text/html")
        if mode == "empty":
            return self.reply(200, "", "text/plain")
        if mode == "slow":
            time.sleep(30)
            return self.reply(200, {"Success": True})
        if mode == "cut":
            self.close_connection = True
            self.connection.shutdown(2)
            return
        if mode == "notjson":
            return self.reply(200, "<html><title>Maintenance</title><body>back soon</body></html>", "text/html")
        if mode == "oversized":
            return self.reply(200, "x" * (6 << 20), "text/plain")
        if mode == "redirect":
            return self.reply(302, "", "text/plain", {"Location": "http://localhost:%d/dorequest.php" % STATE["port"]})
        if mode == "redirect-same":
            with STATE["lock"]:
                STATE["modes"][api] = "ok"  # once: the follow-up request is answered normally
            return self.reply(307, "", "text/plain", {"Location": "/dorequest.php"})
        if api == "login2":
            if "p" in q:
                good = q.get("u") == USER and q.get("p") == PASSWORD and mode != "bad"
                if not good:
                    return self.reply(401, {"Success": False, "Error": "Invalid user/password combination. Please try again", "Code": "invalid_credentials", "Status": 401})
            else:
                if q.get("u") != USER or q.get("t") != TOKEN or mode in ("expired", "bad"):
                    return self.reply(401, {"Success": False, "Error": "The access token has expired. Please log in again.", "Code": "expired_token", "Status": 401})
            return self.reply(200, {"Success": True, "User": USER, "DisplayName": DISPLAY, "Token": TOKEN, "Score": 120, "SoftcoreScore": 33, "Messages": 0,
                                    "Permissions": 1, "AvatarUrl": "http://127.0.0.1:%d/UserPic/%s.png" % (STATE["port"], USER)})
        if q.get("t") != TOKEN and api not in ("gameid", "achievementsets"):
            return self.reply(401, {"Success": False, "Error": "bad token", "Code": "invalid_credentials", "Status": 401})
        if api == "gameid":
            return self.reply(200, {"Success": True, "GameID": GAME_ID if q.get("m") == KNOWN_HASH else 0})
        if api == "achievementsets":
            text = STATE["set"]
            return self.reply(200, text if q.get("m") == KNOWN_HASH else {"Success": False, "Error": "Unknown game", "Code": "not_found"})
        if api == "unlocks":  # the launcher's list: the ids this player has (casual, h=0); the hardcore list (h=1) is empty here
            return self.reply(200, {"Success": True, "UserUnlocks": [] if q.get("h") == "1" else list(STATE["unlocked"])})
        if api == "startsession":
            now = int(time.time())
            unlocks = [{"ID": i, "When": now - 86400 * (k + 1)} for k, i in enumerate(STATE["unlocked"])]  # --unlocked: ids the player already has (softcore)
            return self.reply(200, {"Success": True, "Unlocks": unlocks, "HardcoreUnlocks": [], "ServerNow": now})
        if api == "awardachievement":
            if mode == "already":  # the answer of the real server for an unlock it already has (rcheevos counts it as sent)
                return self.reply(200, {"Success": False, "Error": "User already has this achievement awarded.", "Code": "already_unlocked"})
            if mode == "refuse":   # an answer that is not a confirmation
                return self.reply(200, {"Success": False, "Error": "Made-up refusal.", "Code": "refused"})
            with STATE["lock"]:
                STATE["awards"].append(q.get("a"))
            return self.reply(200, {"Success": True, "Score": 121, "SoftcoreScore": 34, "AchievementID": int(q.get("a", "0") or 0), "AchievementsRemaining": 1})
        self.reply(200, {"Success": True})


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--set", default="")
    ap.add_argument("--unlocked", default="", help="comma separated achievement ids (or every=N: each Nth of the set) the player already has")
    a = ap.parse_args()
    if a.set:
        text = open(a.set).read()
        STATE["set"] = text.replace("9999999", str(GAME_ID))
    else:
        STATE["set"] = json.dumps({"Success": True, "GameId": GAME_ID, "Title": "Fake Game", "ConsoleId": 21, "ImageIconUrl": "", "RichPresenceGameId": GAME_ID,
                                   "RichPresencePatch": "", "Sets": [{"AchievementSetId": 1, "GameId": GAME_ID, "Title": "Fake Game", "Type": "core", "ImageIconUrl": "",
                                                                       "Achievements": [], "Leaderboards": []}]})
    if a.unlocked.startswith("every="):
        ids = [x["ID"] for x in json.loads(STATE["set"])["Sets"][0]["Achievements"]]
        STATE["unlocked"] = ids[:: int(a.unlocked[6:])]
    elif a.unlocked:
        STATE["unlocked"] = [int(x) for x in a.unlocked.split(",")]
    srv = ThreadingHTTPServer(("127.0.0.1", a.port), H)
    srv.daemon_threads = True
    STATE["port"] = srv.server_address[1]
    print("PORT %d" % STATE["port"], flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()

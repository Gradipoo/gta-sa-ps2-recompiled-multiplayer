#!/usr/bin/env python3
"""The meeting point (docs/MULTIPLAYER.md "Join with the code alone", server/meeting) on this computer alone: the server's own checks, then
tests/net/meet_test.cpp with the real server code: what is sealed, whole joins through stand-ins for every kind of router, a wrong code, a
server that is down, slow or hostile, a host that comes back, the limits. No disc, no game, nothing leaves the computer. About a minute.

    python3 tools/net_meet_check.py

Needs Node for the server. Exits non-zero on a failure. With two real games: tools/net_meet_live_check.py.
"""
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

SERVER = os.path.join(headless.ROOT, "server", "meeting")
SOURCES = ["tests/net/meet_test.cpp", "src/net/meet.cpp", "src/net/session.cpp", "src/net/udp.cpp", "src/util/https.cpp", "src/util/spawn.cpp"]


class MeetingPoint:
    """server/meeting/node.mjs as a child process; `url` is its address."""

    def __init__(self, port=0):
        env = dict(os.environ, PORT=str(port), HOST="127.0.0.1", PER_ADDRESS="1000")
        self.process = subprocess.Popen([shutil.which("node"), os.path.join(SERVER, "node.mjs")], env=env, stdout=subprocess.PIPE, text=True)
        line = self.process.stdout.readline()
        if "http://" not in line:
            self.stop()
            sys.exit("the meeting point did not start")
        self.url = line.split()[-1].rstrip("/")

    def stop(self):
        self.process.terminate()
        self.process.wait(10)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.stop()


def main():
    if not shutil.which("node"):
        print("SKIP: no Node on this computer (nodejs.org)")
        return 77
    if subprocess.call([shutil.which("node"), os.path.join(SERVER, "test.mjs")]):
        return 1
    sanitize = () if os.name == "nt" else ("-fsanitize=address,undefined", "-fno-sanitize-recover=undefined")
    with MeetingPoint() as point:
        headless.run_check(__doc__, "net_meet_check", SOURCES, args=(point.url,), deps=["src/net/*.h", "src/util/*.h"], flags=headless.FLAGS + ("-Wextra",) + sanitize,
                           libs=("-lws2_32", "-liphlpapi", "-lwinmm") if os.name == "nt" else ("-lpthread",))
    return 0


if __name__ == "__main__":
    sys.exit(main())

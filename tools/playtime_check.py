#!/usr/bin/env python3
"""The time played (src/core/session/play_time.cpp) and the report's own lines in one hidden game, about a minute.

    python3 tools/playtime_check.py --exe build/sa --iso DISC --data DATA [--port 48140]

With SA_PLAYTIME=1 the game adds its running time to <data>/playtime.json (here one that already holds 1000 s), the rest when it ends;
a hidden run without it writes nothing. `ach report`, `screen2 state` and `touch`, which a bug capture's state.txt carries, answer,
and the first never names the account. Exits non-zero on a failure.
"""
import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402


def seconds(path):
    try:
        with open(path) as f:
            return json.load(f)["seconds"]
    except OSError:
        return None


def main():
    a = gamectl.hidden_parser(__doc__, 48140).parse_args()
    check = gamectl.Checks()
    for counted in (True, False):
        g = gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, env={"SA_PLAYTIME": "1" if counted else "0"}, prefix="playtime_", start=False)
        path = os.path.join(g.data, "playtime.json")
        if counted:
            with open(path, "w") as f:
                f.write('{"version": 1, "seconds": 1000}\n')
        elif os.path.exists(path):
            os.remove(path)
        with g:
            g.start()
            check(g.wait(), "the game answers")
            t0 = time.time()
            if not counted:
                time.sleep(33)
                check(seconds(path) is None, "a hidden run without the switch writes no file")
                continue
            for cmd in ("ach report", "screen2 state", "touch"):
                answer = g.send(cmd)
                check(answer.startswith("ok"), "`%s` answers" % cmd)
                check('user="' not in answer, "`%s` names no account" % cmd)
            time.sleep(40)
            mid = seconds(path)
            check(mid is not None and 1025 <= mid <= 1000 + time.time() - t0 + 30, "written while it runs, on top of the old time: %r" % mid)
            g.send("quit")
            time.sleep(4)
            end = seconds(path)
            check(end >= mid + 5, "the rest is written when the game ends: %r" % end)
    print("FAILED" if check.fails else "all ok")
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())

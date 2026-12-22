#!/usr/bin/env python3
"""Hidden-run check: a bug capture's state.txt names the weather ("weather: old N new N forced N") and the clock.

    python3 tools/bugshot_weather_check.py --exe build/sa --iso ISO --data DATA [--port 47972]
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402


def main():
    g = gamectl.HiddenGame.from_cli(__doc__, 47972, "bugshot_weather_", save="outside", skip=("mods*", "recordings", "backups"), stop="kill", kept_note=None)
    check = gamectl.Checks("  ")
    with g:
        g.boot(600.0)
        prev = "-"
        for weather in (3, 8):
            g.send("trainer weather %d" % weather)
            time.sleep(2)
            g.send("bugshot")
            last = "-"
            for _ in range(60):
                time.sleep(1)
                m = re.search(r"last=(\S+)", g.send("bugshot status"))
                if m and m.group(1) != "-" and m.group(1) != prev and os.path.exists(os.path.join(m.group(1), "state.txt")):
                    last = prev = m.group(1)
                    break
            text = open(os.path.join(last, "state.txt")).read() if last != "-" else ""
            check("weather: old %d new %d" % (weather, weather) in text or "new %d" % weather in text,
                  "state.txt of weather %d says so (%s)" % (weather, re.search(r"weather:.*", text).group(0) if "weather:" in text else "no weather line"))
            check("clock:" in text, "the clock line is still there")
    print("FAILED: %d" % len(check.fails) if check.fails else "ok")
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""A made-up achievement set for the page checks: N achievements (default 300), a few with a progress counter, a few with hostile texts
(control characters, direction marks, a very long title, format specifiers, markup, a lone surrogate, a NUL). Nothing here is from
RetroAchievements; the game id is replaced by the fake server (tests/achievements/fake_ra_server.py).

    python3 tests/achievements/make_set.py [-n 300] > set.json
"""
import argparse
import json

HOSTILE = [
    ("Right-to-left ‮evil‬ override", "Direction marks ‮⁦⁩ and a zero width​ space"),
    ("Control\x07 chars\x00 inside\x7f", "Tab\there, new\nline, carriage\rreturn, C1 \x85 and a NUL \x00 end"),
    ("W" * 300, "Wide: " + "M" * 450),
    ("%s%s%s%n %d %x", "Format specifiers %s %p %n must stay text"),
    ("<script>alert(1)</script>", "<b>bold</b> {{template}} ${jndi:ldap://x} ../../etc/passwd"),
    ("Lone surrogate \ud800 here", "Another one \udfff and a valid pair \U0001F3AE game"),
    ("e" + "́" * 40 + " stacked", "Zalgo-ish combining marks " + "à́̂̃" * 30),
    ("   spaces   everywhere   ", "     "),
    ("Emoji \U0001F3C6 trophy and CJK テスト", "Arabic مرحبا and Thai ทดสอบ"),
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-n", type=int, default=300)
    a = ap.parse_args()
    ach = []
    for i in range(a.n):
        aid = 10001 + i
        title, desc = "Made-up achievement %d" % (i + 1), "Do the made-up thing number %d in the made-up place." % (i + 1)
        if i < len(HOSTILE):
            title, desc = HOSTILE[i]
        pts = [1, 2, 3, 5, 10, 25][i % 6]
        if i % 40 == 7:  # a progress counter: the page's "almost there" rows (the memory at 0x66b7b8 is poked by the test)
            mem = "M:0xH0066b7b8>=10"
            title = "Progress achievement %d" % (i + 1)
            desc = "Count to 10 (a made-up counter)."
        else:
            mem = "0xH0066b7c0=%d_0xH0066b7c1=%d" % (200 + i % 50, 100 + i % 100)
        ach.append({"ID": aid, "Title": title, "Description": desc, "Flags": 3, "Points": pts, "MemAddr": mem, "Author": "nobody",
                    "BadgeName": "%05d" % (i % 37 + 1), "Created": 1, "Modified": 1, "Type": "", "Rarity": 50.0 - (i % 50), "RarityHardcore": 10.0})
    print(json.dumps({"Success": True, "GameId": 9999999, "Title": "Made-up Set (%d)" % a.n, "ConsoleId": 21, "ImageIconUrl": "", "RichPresenceGameId": 9999999,
                      "RichPresencePatch": "", "Sets": [{"AchievementSetId": 1, "GameId": 9999999, "Title": "Made-up Set", "Type": "core", "ImageIconUrl": "",
                                                          "Achievements": ach, "Leaderboards": []}]}))


if __name__ == "__main__":
    main()

"""The multiplayer test tools without a game: tools/mp/stage.py from start to end against tests/mp_tools/fake_game.py, the reading of
the `net` answer (tools/netview.py), and that no tool sends the game a word it does not know. A tool that fails for its own reasons
costs a run with three games, and another one on main to show that the game was right."""
import glob
import os
import re
import struct
import sys
import tempfile
import time
import types
import unittest
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path[:0] = [os.path.join(ROOT, "tools"), os.path.join(ROOT, "tools", "mp")]
import cleo_survey  # noqa: E402
import gamectl  # noqa: E402
import mission_steps  # noqa: E402
import netview  # noqa: E402
import stage  # noqa: E402

NET = ("ok hosting id=0 players=3 ping=0 sent=1 received=42 meet=off requests=0 card=0/0 t=1.0 me=foot,1.000,2.000,3.000,90.000,0.00 seat=0 "
       "p1=car,10.500,-20.250,13.000,-1,24,87 g1=257,513,0,0 a1=0 s1=0,0,0,11.000,-20.000,13.000,1.5000 "
       "p2=away,0.000,0.000,0.000,-1,0,100 g2=0,0,0,0 a2=0 s2=0,0,0,900.000,5.000,6.000,0.0000 rules=0 radio=0")


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


class View(unittest.TestCase):
    def test_players(self):
        p = netview.players(NET)
        self.assertEqual((sorted(p), p[1]["body"], p[1]["at"], p[1]["says"][0], p[1]["health"], p[1]["car"]), ([1, 2], "car", (10.5, -20.25, 13.0), 11.0, 87, 513))

    def test_rows_of_the_older_checks(self):
        self.assertIn(" me=0 | player 1 active=1 puppet=1 pos=11.0,-20.0,13.0 veh=1 states=42 | player 2 active=1 puppet=-1 ", netview.seat_rows(NET))
        self.assertEqual(netview.puppet_rows(NET), "ok 1 | 1 ped=00000101 pos=10.50,-20.25,13.00 hp=87 veh=00000201")

    def test_together(self):
        self.assertEqual(netview.not_together([NET])[0], "game 0 sees 2 players, not 0")
        self.assertEqual(netview.not_together([NET, "ok ended id=-1 meet=off (The join code is wrong)", NET.replace("hosting", "joined")]), ["game 1 is ended, not joined (The join code is wrong)"])


class Words(unittest.TestCase):
    """what the tools send must be there in the source the build compiles (src/game/coop_legacy is left out of it)"""

    @classmethod
    def setUpClass(cls):
        runtime = os.path.join(ROOT, "third_party", "PS2Recomp", "ps2xRuntime", "src", "lib")
        source = "".join(read(f) for top in (os.path.join(ROOT, "src"), runtime) for f in glob.glob(os.path.join(top, "**", "*"), recursive=True)
                         if f.endswith((".cpp", ".h", ".inc", ".mm")) and "coop_legacy" not in f)
        control = read(os.path.join(runtime, "ps2_control.cpp"))
        cls.known = set(re.findall(r'addCommand\("(\w+)"', source)) | set(re.findall(r'verb == "(\w+)"', control))
        cls.known |= set(re.findall(r'\bPage \w+[({]"[^"]*", "(\w+)"', source)) | set(re.findall(r'\{"(\w+)", " \w+=", " \w+=", g_', source))  # the row pages, the aim switches
        body = source[source.index("void command(const std::string &args, ps2control::Reply reply)"):]
        cls.net = set(re.findall(r'verb == "(\w+)"', body[:body.index("static const char *const kMeeting")]))

    def test_the_tools_ask_for_what_the_game_knows(self):
        self.assertTrue({"net", "trainer", "coopstory", "timing"} <= self.known and {"host", "join", "leave"} <= self.net)
        wrong = []
        for f in glob.glob(os.path.join(ROOT, "tools", "mp", "*.py")) + glob.glob(os.path.join(ROOT, "tools", "net_*.py")) + glob.glob(os.path.join(ROOT, "tools", "*_live.py")):
            for i, line in enumerate(read(f).splitlines(), 1):
                for text in re.findall(r"""(?:send|send_ok|ask)\((?:\w+(?:\[\w+\])?, )?"([^"]*)""", line):
                    w = text.split()
                    if not w or "%" in w[0]:
                        continue
                    where = "%s:%d: " % (os.path.relpath(f, ROOT), i)
                    if w[0] not in self.known:
                        wrong.append(where + "the game has no command '%s'" % w[0])
                    elif w[0] == "net" and len(w) > 1 and "%" not in w[1] and w[1] not in self.net:
                        wrong.append(where + "`net` does not know '%s' (tools/netview.py reads its answer)" % w[1])
                    elif re.match(r"net (host|join) \S+ [a-z]+$", text):
                        wrong.append(where + "'%s' stands where the join code belongs (netview.CODE)" % w[-1])
        self.assertEqual(wrong, [], "\n".join(wrong))


class Steps(unittest.TestCase):
    """tools/mission_steps.py on a made-up script file with one mission"""

    def script(self, code):
        head, at = b"", 0
        parts = [b"\0" * 9, struct.pack("<BI", 0, 0), None, struct.pack("<BII", 2, 0, 0), b"\0" * 5]  # variables, names, missions, streamed, the rest
        size = sum(7 + (len(p) if p is not None else 21) for p in parts)
        for p in parts:
            p = struct.pack("<BIIIII", 1, size, len(code), 1, 0, size) if p is None else p
            at += 7 + len(p)
            head += b"\x02\x00\x01" + struct.pack("<i", at) + p
        return head + code

    def test_a_loop_that_waits(self):
        # 0: WAIT 0; 4: IF not 0256 $8; GOTO_IF_FALSE -> 0; PRINT_NOW 'HELLO' 3000 1; then a command nobody knows
        code = (b"\x01\x00\x04\x00" + b"\x56\x82\x02\x08\x00" + b"\x4d\x00\x01" + struct.pack("<i", 0) + b"\x02\x00\x01" + struct.pack("<i", -4)
                + b"\xbc\x00\x09HELLO\0\0\0\x05\xb8\x0b\x04\x01" + b"\x48\x0a\x04\x07\x02\x10\x00" + b"\x46\x0a\x04\x01")
        # the game's own operand table calls GOTO_IF_FALSE special and leaves its length open: the hand-written table has to win
        with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as f:
            f.write("# id kinds\n0001 n\n0256 n cond\n004D n special\n0002 n special\n00BC snn\n0A48 nN\n0871 n special\n0A47 n special\n")
        self.addCleanup(os.remove, f.name)
        ops = mission_steps.commands(f.name)
        d = self.script(code)
        rows, stop = mission_steps.listing(d, 0, ops, {0x0256})
        self.assertEqual(stop, len(code) - 4)
        self.assertEqual(mission_steps.show(rows), ["     0  WAIT 0", "L_4:", "     4  NOT IS_PLAYER_PLAYING $8", "    16  goto L_4   loop", "    23  PRINT_NOW 'HELLO' 3000 1"])
        with self.assertRaises(mission_steps.scm.Bad):
            mission_steps.listing(d, 1, ops)
        # a switch: value $8, one case, a default at 0, case 5 at 8; then a special command of unknown length in front of known ones
        word = lambda n: b"\x01" + struct.pack("<i", n)  # noqa: E731
        switch = b"\x71\x08\x02\x08\x00\x04\x01\x04\x01" + word(-4) + b"\x04\x05" + word(-8) + (b"\x04\xff" + word(0)) * 6
        rows, stop = mission_steps.listing(self.script(b"\x01\x00\x04\x00" * 3 + switch + b"\x47\x0a\x04\x01" + b"\x01\x00\x04\x00" * 3), 0, ops)
        self.assertIsNone(stop)
        self.assertEqual(rows[3][4][:6], ["$8", "1", "1", "L_4", "5", "L_8"])
        self.assertEqual([r[3] for r in rows[4:]], ["CMD_0A47" + mission_steps.GUESSED] + ["WAIT"] * 3)
        self.assertEqual(mission_steps.show(rows)[:5], ["     0  WAIT 0", "L_4:", "     4  WAIT 0", "L_8:", "     8  WAIT 0"])


@unittest.skipIf(os.name == "nt", "the stand-in game is a script, which Windows does not start as a program")
class Stage(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        saves = os.path.join(self.dir.name, "saves")
        os.makedirs(os.path.join(saves, "outside", gamectl.CARD_FOLDER))
        iso = os.path.join(self.dir.name, "game.iso")
        open(iso, "w").close()
        sleep = time.sleep
        port = 20000 + os.getpid() % 200 * 100
        for p in (mock.patch.dict(os.environ, {"MP_RUNS": self.dir.name, "FAKE_DIR": self.dir.name, "SA_ISO": iso, "MP_EXE_ALLOW_FOREIGN": "1", "FAKE_FAULT": "",
                                               "MP_PORT_OFFSET": "0", "MP_EXE": os.path.join(ROOT, "tests", "mp_tools", "fake_game.py")}),
                  mock.patch.object(gamectl, "TEST_SAVES", saves), mock.patch.object(stage, "PORT", port), mock.patch.object(stage, "NET", port + 50),
                  mock.patch.object(gamectl, "time", types.SimpleNamespace(time=time.time, sleep=lambda s: sleep(min(s, 0.02))))):
            p.start()
            self.addCleanup(p.stop)
        self.addCleanup(self.dir.cleanup)
        self.addCleanup(self.down)

    def down(self):
        if os.path.exists(os.path.join(stage.folder(), "stage.json")):
            stage.main(["down"])

    def test_a_whole_session(self):
        self.assertEqual(stage.main(["up", "-n", "3"]), 0)
        with self.assertRaises(SystemExit):  # one set of games at a time
            stage.main(["up"])
        self.assertEqual(stage.main(["check"]), 0)
        games = stage.attach()
        with mock.patch.object(stage.skip, "__defaults__", (0.6, 120.0)):
            self.assertEqual(stage.mission(games, 17), 2)
            self.assertEqual(stage.mission(games, 17), 2)  # again, without a restart
        self.assertGreater(stage.pass_time(games, 30), 5.0)
        first = stage.frames(games[1])
        time.sleep(0.3)
        self.assertLess(stage.frames(games[1]) - first, 100)  # real time again
        self.assertEqual(stage.main(["abort"]), 0)
        self.assertEqual(stage.main(["down"]), 0)
        self.assertFalse(any(gamectl.port_taken(g.port) for g in games))

    def test_a_mission_only_the_host_has_fails(self):
        with mock.patch.dict(os.environ, {"FAKE_FAULT": "unshared"}):
            self.assertEqual(stage.main(["up", "-n", "2"]), 0)
        real = stage.until
        with mock.patch.object(stage, "until", lambda test, limit: real(test, min(limit, 1))):
            self.assertEqual(stage.main(["mission", "17"]), 1)

    def test_check_sees_a_copy_far_off_and_a_game_that_stands(self):
        for fault in ("lost", "frozen"):
            with mock.patch.dict(os.environ, {"FAKE_FAULT": fault}):
                self.assertEqual(stage.main(["up", "-n", "2"]), 0)
            self.assertEqual(stage.main(["check"]), 1, fault)
            self.assertEqual(stage.main(["down"]), 0)

    def test_a_wrong_code_leaves_no_game_behind(self):
        real = stage.until
        with mock.patch.dict(os.environ, {"FAKE_FAULT": "code"}), mock.patch.object(stage, "until", lambda test, limit: real(test, min(limit, 1))):
            self.assertEqual(stage.main(["up", "-n", "2"]), 2)
        self.assertFalse(gamectl.port_taken(stage.PORT) or gamectl.port_taken(stage.PORT + 1))


if __name__ == "__main__":
    unittest.main()

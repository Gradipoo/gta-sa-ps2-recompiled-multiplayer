#!/usr/bin/env python3
"""The Multiplayer page without a keyboard (docs/MULTIPLAYER.md), with two real hidden games: the host is a phone (2400x1080, only fingers), the guest
has only a controller. Host, copy the invite, the rules, join with a typed code, join with a pasted invite, leave. Then the phone's game
stands still, as when another app is in front: first with the system letting it run on, then asleep (the whole program stopped).

    python3 tools/net_phone_check.py --exe build/sa --iso GAME.iso --data EMPTY_FOLDER [--shots FOLDER]

The keyboard that a phone shows, its clipboard and its share sheet are the system's: only a real phone shows those. Exits non-zero when a check fails.
"""
import os
import re
import signal
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
from net_play_check import DOORS, together, shownView, waitFor  # noqa: E402

PORT = 7777
PC_WORDS = re.compile(r"\bF\d\b|\bEnter\b|\bEsc\b|[Kk]eyboard|\bkey\b|\bpress F", re.A)
A, B, START, BACK, RB = 0x1, 0x2, 0x20, 0x10, 0x200
UP, DOWN, LEFT, RIGHT = 0x400, 0x800, 0x1000, 0x2000
LETTERS = ("abcdefghijklmnopqrstuvwxyz", "ABCDEFGHIJKLMNOPQRSTUVWXYZ", "0123456789", "./-_~:\\'()+,=@#")  # ui/pad_typer.cpp


def freeze(pid, on):
    """stops a process where it stands, as a phone does with a sleeping app, or lets it go on"""
    if os.name != "nt":
        return os.kill(pid, signal.SIGSTOP if on else signal.SIGCONT)
    import ctypes  # Windows has no such signals; its own calls do the same to all threads of the process
    from ctypes import wintypes
    kernel32, ntdll = ctypes.WinDLL("kernel32", use_last_error=True), ctypes.WinDLL("ntdll")
    kernel32.OpenProcess.restype, kernel32.OpenProcess.argtypes = wintypes.HANDLE, (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
    kernel32.CloseHandle.argtypes = (wintypes.HANDLE,)
    call = ntdll.NtSuspendProcess if on else ntdll.NtResumeProcess
    call.restype, call.argtypes = wintypes.LONG, (wintypes.HANDLE,)
    handle = kernel32.OpenProcess(0x0800, False, pid)  # PROCESS_SUSPEND_RESUME
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        if (status := call(handle)) < 0:
            raise OSError("%s: status 0x%08x" % ("suspend" if on else "resume", status & 0xFFFFFFFF))
    finally:
        kernel32.CloseHandle(handle)


def mppageRows(g):
    """the page's headline and its rows {label: (number, value)}"""
    head, *rows = g.send("mppage state").split(" | ")
    out = {}
    for r in rows:
        m = re.match(r"(\d+) (.*?)(?:: (.*))?$", r)
        out.setdefault(m.group(2), (int(m.group(1)), m.group(3) or ""))
    return head.split("head=")[-1], out


class Fingers:
    def __init__(self, g):
        self.g = g

    def tap(self, x, y):
        self.g.send("touch down 1 %.4f %.4f" % (x, y))
        time.sleep(0.12)
        self.g.send("touch up 1 %.4f %.4f" % (x, y))
        time.sleep(0.6)

    def places(self):
        return {k: tuple(float(v) for v in at.split(",")) for k, at in (p.rsplit(" ", 1) for p in self.g.send("mppage places")[3:].split(" | "))}

    def row(self, label):
        """a tap on the row, wherever it is: the header's arrow and the rows with a page behind them lead there"""
        if label in mppageRows(self.g)[1]:
            return self.tapRow(label)
        while "back" in self.places():
            self.tap(*self.places()["back"])
        for d in (None, *DOORS):
            if d and not (d in mppageRows(self.g)[1] and self.tapRow(d)):
                continue
            if label in mppageRows(self.g)[1]:
                return self.tapRow(label)
            if d:
                self.tap(*self.places()["back"])
        return False

    def value(self, label):
        """the value of a row on the page that is shown"""
        return mppageRows(self.g)[1].get(label, (None, ""))[1]

    def tapRow(self, label):
        """a tap on a row of this page, after as many strokes of the finger as it takes to see it"""
        for _ in range(12):
            n, at = mppageRows(self.g)[1].get(label, (None, ""))[0], self.places()
            if str(n) in at:
                self.tap(*at[str(n)])
                return True
            seen = [int(k) for k in at if k.isdigit()]
            if n is None or not seen:
                return False
            a, b = (0.7, 0.45) if n > max(seen) else (0.45, 0.7)
            self.g.send("touch down 1 0.5 %.3f" % a)
            for k in range(1, 9):
                self.g.send("touch move 1 0.5 %.3f" % (a + (b - a) * k / 8))
                time.sleep(0.03)
            time.sleep(0.2)
            self.g.send("touch up 1 0.5 %.3f" % b)
            time.sleep(0.6)
        return False


class Controller:
    def __init__(self, g):
        self.g = g
        g.run("pad2 on", "glyphs sim pad")

    def menu(self, act):
        """one press in a menu: a hidden game's menus take no pad, only this command"""
        self.g.send("padnav press " + act)
        time.sleep(0.15)

    def press(self, button, times=1):
        for _ in range(times):
            self.g.send("pad2 hold %x" % button)
            time.sleep(0.09)
            self.g.send("pad2 hold 0")
            time.sleep(0.09)

    def row(self, label):
        """the same with the pad: B leads back, A into a row"""
        if label not in mppageRows(self.g)[1]:
            while (shownView(self.g) or 0) > 0:
                self.menu("back")
            for d in (None, *DOORS):
                if d and not (d in mppageRows(self.g)[1] and self.pick(d)):
                    continue
                if label in mppageRows(self.g)[1]:
                    break
                if d:
                    self.menu("back")
        return self.pick(label)

    def pick(self, label):
        for _ in range(40):
            n = mppageRows(self.g)[1].get(label, (None, ""))[0]
            sel = int(re.search(r"sel=(\d+)", self.g.send("mppage state")).group(1))
            if n is None:
                return False
            if n == sel:
                self.menu("accept")
                time.sleep(0.5)
                return True
            self.menu("down" if n > sel else "up")
        return False

    def type(self, text):
        at, pos = getattr(self, "at", (0, 0))
        for c in text:
            want = next(i for i, s in enumerate(LETTERS) if c in s)
            if want != at:
                self.press(DOWN, (want - at) % 4)
                at, pos = want, 0
            to = LETTERS[want].index(c)
            steps = (to - pos) % len(LETTERS[want])
            back = len(LETTERS[want]) - steps
            self.press(RIGHT if steps <= back else LEFT, min(steps, back))
            pos = to
            self.press(A)
        self.at = (at, pos)


def main():
    ap = gamectl.hidden_parser(__doc__, 47910, keep=True, save="outside")
    ap.add_argument("--shots", help="a folder for pictures")
    a = ap.parse_args()
    check = gamectl.Checks()
    if a.shots:
        a.shots = os.path.abspath(a.shots)
        os.makedirs(a.shots, exist_ok=True)
    phone = gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, keep=a.keep, prefix="net_phone_", save=a.save,
                               env={"SA_UI_TOUCH": "1", "SA_UI_DPI": "400", "PS2X_HIDDEN_WINDOW": "2400x1080", "PS2X_CAPTURE_SIZE": "2400x1080"})
    other = gamectl.HiddenGame(a.exe, a.iso, a.data, a.port + 1, keep=a.keep, prefix="net_pad_", save=a.save)

    def picture(g, name):
        if a.shots:
            g.send("screenshot " + os.path.join(a.shots, name + ".png"))

    def plain(g, what):
        text = g.send("mppage state")
        check(not PC_WORDS.search(text), "%s: no key is named%s" % (what, "".join(": " + m.group(0) for m in [PC_WORDS.search(text)] if m)))

    def log(g):
        return open(g.log_path, errors="replace").read()

    def net(g):
        return g.send("net")

    try:
        together(phone.boot, other.boot)
        for g in (phone, other):
            g.run("trainer god 1", "trainer neverwanted 1")
        f, c = Fingers(phone), Controller(other)

        # ---- the host, by finger ----
        phone.send("mppage open")
        time.sleep(1)
        f.tap(*f.places().get("1", (0.5, 0.5)))  # the first touch: the menus take a finger's size
        if "open=1" in phone.send("textform state"):
            phone.send("textform cancel")
        time.sleep(0.5)
        picture(phone, "1_page")
        plain(phone, "the phone's page")
        check(f.row("Host a game"), "a tap opens what a host chooses")
        players = f.value("Players")
        check(f.row("Players") and f.value("Players") != players, "a tap changes the number of players: %s, then %s" % (players, f.value("Players")))
        while f.value("Players") != "4" and f.row("Players"):
            pass
        check(f.row("Whole map open") and f.value("Whole map open") == "Off", "a rule is switched off")
        check(f.row("Whole map open") and f.value("Whole map open") == "On", "and on again")
        picture(phone, "2_rules")
        check(f.row("Start the game for others") and waitFor(lambda: net(phone).startswith("ok hosting"), 10), "a tap starts the game")
        check(f.row("Copy invite") and "Code: " in phone.send("mppage clip"), "a tap copies the invite")
        picture(phone, "3_hosting")
        plain(phone, "the host's page")
        invite = phone.send("mppage clip")[3:]
        code = re.search(r"Code: ([A-Z0-9]+)", invite).group(1)

        # ---- the guest, with a controller ----
        other.send("mppage open")
        time.sleep(1)
        plain(other, "the page with a controller")
        check(c.row("Join by address") and "open=1" in other.send("textform state"), "the form opens")
        c.press(B, 24)  # what is in the field already
        c.type("127.0.0.1")
        c.press(RB)
        time.sleep(0.4)
        c.press(B, 24)
        c.type(code)
        picture(other, "4_controller_types")
        state = other.send("textform state")
        check(float(re.findall(r"field=[\d.]+,([\d.]+)", state)[1]) < float(re.search(r"letters=([\d.]+)", state).group(1)), "the row of letters leaves the code's field free")
        c.press(START)
        check(waitFor(lambda: net(other).startswith("ok joined"), 20), "address and code typed with the controller: in")
        time.sleep(1)
        picture(other, "5_controller_in")
        plain(other, "the guest's page")
        check(c.row("Leave the game") and c.row("Leave the game") and waitFor(lambda: net(other).startswith("ok off"), 8), "leaves, with the question in between")
        other.send("mppage clip " + invite)
        time.sleep(8)
        check(c.row("Paste invite") and waitFor(lambda: net(other).startswith("ok joined"), 30), "Paste invite joins, nothing typed")
        c.menu("back")
        check(waitFor(lambda: "closed" in other.send("mppage state"), 4), "B closes the page")

        # ---- the phone: another app in front, then asleep ----
        before = mppageRows(phone)[1]
        phone.send("net away 16")
        time.sleep(14)
        check(net(other).startswith("ok joined") and " p0=" in net(other), "another app in front for 16 s, the system lets the game run: the guest is still in")
        check(waitFor(lambda: (now := mppageRows(phone)[1]).keys() >= {"Copy invite", "New code"} and before["Copy the join code"] == now["Copy the join code"], 20), "back: the page is as it was")
        freeze(phone.proc.pid, True)
        try:
            check(waitFor(lambda: net(other).startswith("ok looking"), 20), "the phone stops the game: the guest looks for the host")
            check("Connection lost, looking for the host" in log(other), "and reads it")
            other.send("mppage open")
            time.sleep(1)
            picture(other, "6_looking")
            plain(other, "the page meanwhile")
            other.send("mppage close")
            time.sleep(10)
        finally:
            freeze(phone.proc.pid, False)
        check(waitFor(lambda: net(other).startswith("ok joined") and " p0=" in net(other), 30), "the phone comes back: so does the guest, by itself")
        check(net(phone).startswith("ok hosting"), "the host's game is still open")

        # ---- the phone as a guest ----
        f.row("End the game")
        check(f.row("End the game") and waitFor(lambda: net(phone).startswith("ok off") and net(other).startswith("ok off"), 12), "two taps end it for everybody")
        other.send("net host 127.0.0.1:%d %s" % (PORT, code))
        check(f.row("Join by address") and "open=1" in phone.send("textform state"), "the form on the phone")
        fields = re.findall(r"field=([\d.]+),([\d.]+)", phone.send("textform state"))
        f.tap(*[float(v) for v in fields[1]])
        state = phone.send("textform state")
        check("typing=1" in state, "a tap into the code's field asks for the phone's keyboard")
        check(float(re.findall(r"field=[\d.]+,([\d.]+)", state)[1]) < 0.5, "which covers the lower half: the field is above it")
        picture(phone, "7_form")
        phone.send("textform set 0 127.0.0.1")
        phone.send("textform set 1 " + code)
        time.sleep(0.5)
        save = re.search(r"save=([\d.]+),([\d.]+)", phone.send("textform state"))
        f.tap(float(save.group(1)), float(save.group(2)))
        check(waitFor(lambda: net(phone).startswith("ok joined"), 20), "a tap on Join joins")
        time.sleep(1)
        picture(phone, "8_in")
        plain(phone, "the guest's page on the phone")
        f.row("Leave the game")
        check(f.row("Leave the game") and waitFor(lambda: net(phone).startswith("ok off"), 8), "two taps leave")
        phone.send("mppage clip " + re.sub(r"\d+\.\d+\.\d+\.\d+:\d+", "127.0.0.1:%d" % PORT, invite))
        time.sleep(8)
        check(f.row("Paste invite") and waitFor(lambda: net(phone).startswith("ok joined"), 30), "a tap on Paste invite joins")
        f.tap(*f.places()["close"])
        check(waitFor(lambda: "closed" in phone.send("mppage state"), 4), "a tap on the cross closes the page")
        messages = "\n".join(line for g in (phone, other) for line in log(g).split("\n") if re.search(r"toast|message", line, re.I) and "ultiplayer" in line)
        check(not PC_WORDS.search(messages), "no message names a key")
    finally:
        for g in (phone, other):
            g.close()
    print("%d failed" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())

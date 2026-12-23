#!/usr/bin/env python3
"""The second screen (docs/ANDROID.md "A second screen") in one hidden game, with the test display SA_SECOND_SCREEN.

    python3 tools/screen2_check.py --exe build/sa --iso DISC --data DATA [--port 48110] [--size 1240x1080@300] [--pictures DIR]
                                   [--backend vulkan@moltenvk]

Plugs a second display into a running game and takes it away again: the radar, the weapon, the bars, the clock, the money and
the stars are in its picture and not in the main one, and back in the main one without it; a finger on its buttons opens the
menus there and the game goes on with its input; a menu opened with the pad has the pad; a display that vanishes under an open
menu brings the menu back to the window; ten plugs in a row leave the game running. With no second display nothing of it is
on. With --backend vulkan@moltenvk (a build with SA_RHI_VULKAN=1) the pictures also go through the real second swapchain, on a
headless surface (SA_SECOND_HEADLESS): what Android does, without a window. The host's frame rate with and without it is printed. Exits non-zero on a failure.
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402


def crop(im, box):
    """The box given in the game's 640 x 448 picture, of a 4:3 screenshot."""
    sx, sy = im.width / 640.0, im.height / 448.0
    return im.crop((int(box[0] * sx), int(box[1] * sy), int(box[2] * sx), int(box[3] * sy)))


def difference(a, b):
    from PIL import ImageChops, ImageStat
    return sum(ImageStat.Stat(ImageChops.difference(a.convert("RGB"), b.convert("RGB"))).mean) / 3.0


def spread(im):
    from PIL import ImageStat
    return sum(ImageStat.Stat(im.convert("RGB")).stddev) / 3.0


def hud_in(im):
    """The health bar's red in the top right: the HUD is in this picture, wherever the player stands."""
    c = crop(im, (497, 18, 617, 132))
    px = c.tobytes()
    red = sum(1 for i in range(0, len(px), 3) if px[i] > 130 and px[i + 1] < 60 and px[i + 2] < 60)
    return red > 0.01 * c.width * c.height


def main():
    ap = gamectl.hidden_parser(__doc__, 48110, keep=True, save="outside")
    ap.add_argument("--size", default="1240x1080@300")
    ap.add_argument("--pictures", help="keep the pictures here")
    ap.add_argument("--backend", help="as in tools/backend_parity.py: metal, vulkan@moltenvk")
    ap.add_argument("--env", nargs="*", default=[], help="extra K=V for the game")
    a = ap.parse_args()
    from PIL import Image
    check = gamectl.Checks()
    env = {"SA_ASPECT": "43", "SA_HUD_SHOW": "1"}
    env.update(kv.split("=", 1) for kv in a.env)
    swapchain = False
    if a.backend:
        import tempfile
        import backend_parity
        env.update(backend_parity.backend_env(a.backend, tempfile.mkdtemp(prefix="screen2_driver_"))[1])
        swapchain = a.backend.startswith("vulkan")
        if swapchain:
            env["SA_SECOND_HEADLESS"] = "1"
    with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, env=env, keep=a.keep, prefix="screen2_", save=a.save) as g:
        out = a.pictures or g.work
        os.makedirs(out, exist_ok=True)

        def state():
            return gamectl.reply_fields(g.send("screen2 state"), 1)

        def second(name):
            path = os.path.abspath(os.path.join(out, name + ".png"))
            r = g.send("screen2 shot " + path)
            return Image.open(path).convert("RGB") if r.startswith("ok") else None

        def window(name):
            path = os.path.abspath(os.path.join(out, name + ".png"))
            g.send("screenshot " + path)
            for _ in range(50):
                if os.path.exists(path) and os.path.getsize(path):
                    break
                time.sleep(0.1)
            time.sleep(0.3)
            return Image.open(path).convert("RGB")

        def tap(fx, fy, hold=0.15):
            g.send("screen2 touch down %f %f" % (fx, fy))
            time.sleep(hold)
            g.send("screen2 touch up %f %f" % (fx, fy))
            time.sleep(0.6)

        def button(name):
            return [float(v) for v in gamectl.reply_fields(g.send("screen2 buttons"), 1)[name].split(",")]

        g.boot()
        g.skip_cutscenes()
        g.wait_player()
        g.run("trainer weather 1", "trainer time 12 0 freeze")
        time.sleep(8)
        s = state()
        check(s["display"] == "0" and s["active"] == "0" and s["drawn"] == "0", "no second display: nothing on (%s)" % s)

        def perf():
            runs = [g.perf() for _ in range(3) if time.sleep(1.5) is None]
            return {k: sorted(float(p[k]) for p in runs)[1] for k in ("host_fps", "frame_ms", "game_ms", "render_ms", "gl_ms")}

        def walk(ms=1200):
            """How far the player gets with the forward key held."""
            at = lambda: [float(v) for v in gamectl.reply_fields(g.send("trainer status"), 1)["pos"].split(",")]
            a0 = at()
            g.send("press W %d" % ms)
            time.sleep(ms / 1000.0 + 0.4)
            b0 = at()
            return sum((x - y) ** 2 for x, y in zip(a0, b0)) ** 0.5

        def pause_menu(name):
            g.send("press Escape 150")
            time.sleep(2.5)
            im = window(name)
            g.send("press Escape 150")
            time.sleep(2)
            return im

        off = perf()
        paused = pause_menu("main_pause_without")
        before = window("main_without")

        g.send("screen2 plug " + a.size)
        time.sleep(2)
        s = state()
        check(s["active"] == "1" and s["shows"] == "hud" and int(s["hudverts"]) > 100, "plugged in mid-game: the HUD is there (%s)" % s)
        with_hud = window("main_with")
        there = second("second_hud")
        radar, cluster = (34, 338, 140, 432), (497, 18, 617, 132)
        check(difference(crop(before, radar), crop(with_hud, radar)) > 12, "the radar is gone from the main picture")
        check(difference(crop(before, cluster), crop(with_hud, cluster)) > 8, "the cluster is gone from the main picture")
        check(there is not None and spread(there) > 15, "the second screen's picture is not empty")
        on = perf()
        check(difference(paused, pause_menu("main_pause_with")) < 2.0, "the game's pause menu is the same picture on the main screen")

        x, y = button("settings")
        tap(x, y)
        s = state()
        check(s["shows"] == "menu" and s["touchowned"] == "1", "a finger opens the settings there (%s)" % s)
        check("settings=1" in g.send("overlay list"), "the settings menu is open")
        second("second_settings")
        far = walk()
        check(far > 1.0, "the game goes on with its input under it (walked %.1f m)" % far)
        w = window("main_settings")
        check(hud_in(before) and not hud_in(with_hud) and hud_in(w), "the HUD is back in the main picture while a menu fills the other")
        g.send("overlay close settings")
        time.sleep(0.5)
        check(state()["touchowned"] == "0", "closed: the pad rule is as before")

        if "trainer" in gamectl.reply_fields(g.send("screen2 buttons"), 1):
            x, y = button("trainer")
            tap(x, y)
            far = walk()
            check(state()["touchowned"] == "1" and far > 1.0, "the trainer opened by a finger leaves the game its input (walked %.1f m)" % far)
            second("second_trainer")
            g.send("overlay close trainer")
            time.sleep(0.5)
        g.send("trainer open")
        time.sleep(0.8)
        s = state()
        check(s["shows"] == "menu" and s["touchowned"] == "0", "a menu opened another way is there too and owns the pad (%s)" % s)
        far = walk()
        check(far < 0.3, "the game stands still under it (%.1f m)" % far)
        g.send("padnav press down")
        time.sleep(0.4)
        second("second_trainer_pad")

        g.send("screen2 unplug")  # under the open menu
        time.sleep(1.2)
        s = state()
        check(s["display"] == "0" and s["active"] == "0", "unplugged under a menu: off (%s)" % s)
        check("trainer=1" in g.send("overlay list"), "the menu is still open")
        window("main_menu_back")
        g.send("overlay close trainer")
        time.sleep(1)
        after = window("main_after")
        check(hud_in(after), "the HUD is back in the main picture")

        for i in range(10):
            g.send("screen2 plug " + ("1240x1080@300" if i % 2 else "640x960@200"))
            time.sleep(0.12 if i % 3 else 0.01)
            g.send("screen2 unplug")
            time.sleep(0.08)
        time.sleep(1)
        s = state()
        check(s["active"] == "0" and g.proc.poll() is None, "ten quick plugs: the game runs on (%s)" % s)
        rows = g.send("setting display.second_screen")
        check(rows == "ok 0", "the setting starts at Auto (%s)" % rows)
        g.send("screen2 plug 1920x1080@160 tv")
        time.sleep(1)
        check(state()["active"] == "0", "Auto leaves a TV alone")
        g.send("setting display.second_screen 2")
        time.sleep(1)
        s = state()
        check(s["active"] == "1" and s["shows"] == "buttons", "Menus: there, without the HUD (%s)" % s)
        menus = window("main_mode_menus")
        check(hud_in(menus), "Menus: the HUD stays in the main picture")
        g.send("setting display.second_screen 1")
        time.sleep(1)
        check(state()["active"] == "0", "Off: nothing there")
        g.send("setting display.second_screen 0")
        g.send("screen2 unplug")
        time.sleep(0.5)
        g.send("screen2 plug 720x1280@260")
        time.sleep(1.5)
        second("second_tall")
        s = state()
        if swapchain:
            check(int(s["shown"]) > 50 and s["lost"] == "0", "the second swapchain showed the pictures, none lost")
            log = open(g.log_path).read()
            check("(no window)" not in log and "not shown on the second" not in log, "every plug got its swapchain")
        print("main picture without: %s" % off)
        print("main picture with:    %s" % on)
        print(g.send("screen2 state"))
    print("%d failure(s)" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())

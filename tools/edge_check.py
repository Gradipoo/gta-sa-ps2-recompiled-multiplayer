#!/usr/bin/env python3
"""Hidden-run check that a full-screen 2D fill and the cinematic bars reach all four of the picture's edges at every
Render scale (docs/SETTINGS.md Graphics; GitHub issue 14: a thin line of the 3D picture along the top and the left of the
black bars). One hidden game stands in daylight in the open; per Render scale it draws an instant fade to black and the
plain frame and measures, in the screenshots, how many pixels from each edge show what the picture does not hold further
in: the fade must leave at most 0.6 px of the world, a fade to white must be as bright in the outermost row / column as
further in (a flat picture: nothing of the scene can be taken for a strip), and a plain frame's outer two rows / columns
must match the ones 8 pixels in to within 5 % in at least one of three places (a strip left unwritten by a full-screen 2D
draw or copy is brighter or darker than its neighbours; the bars are the same kind of fill as the fade).

    python3 tools/edge_check.py --exe build/sa --iso ISO --data DATA [--window 1920x1080] [--scales 1,2,3,0] [--shots DIR]
    python3 tools/edge_check.py --selftest          the strip measurement on synthetic pictures (no game, PIL + numpy)

PS2X_HW_2D_SNAP=0 in the environment gives the behaviour before the top / left fix (the check then fails above 1x),
PS2X_HW_SHOW_CLAMP=0 the one before the bottom fix (fails wherever the picture is enlarged), SA_GRADE_EDGE=0 the one before
the right edge got the whole colour grade (fails at 2x in 16:9).
Exit 0 when every check passed."""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cliargs  # noqa: E402
import gamectl  # noqa: E402

# outside, in daylight; not at CJ's door (2495 -1688): the first mission starts there. Several places: a wall or a lamp post
# that stands at the picture's edge looks like a strip in one of them, a real strip is there in all. (x y z area id)
PLACES = ("trainer tp 2480 -1665 13.4 0", "trainer tp 2430 -1658 13.4 0", "trainer tp 2027.8 -1420.5 17.0 0")
LIMIT = 0.6  # px: the most of the world that may show at an edge a black fill covers


def strip_px(rows):
    """`rows`: the mean brightness per row (or column) from the picture's edge inwards (at least 45 values) of a picture
    that should be black there. The width in pixels of what shows at the edge: the brightness above the interior's (value
    40 in) added up over the first 20 values, in units of the brightest of them - 0.0 when nothing shows."""
    ref = rows[40]
    peak = max(rows[:20])
    if peak <= ref + 0.05:
        return 0.0
    return sum(max(0.0, v - ref) for v in rows[:20]) / (peak - ref)


EDGES = ("top", "left", "bottom", "right")


def edge_bands(path, depth):
    """The mean brightness per row / column from each of EDGES inwards, `depth` values each, over the middle half of the
    other axis only (the HUD's corners stay out)."""
    import numpy as np
    from PIL import Image
    a = np.asarray(Image.open(path).convert("L")).astype(float)
    h, w = a.shape
    rows, cols = a[:, w // 4:3 * w // 4], a[h // 4:3 * h // 4]
    return (rows[:depth].mean(axis=1), cols[:, :depth].mean(axis=0),
            rows[::-1][:depth].mean(axis=1), cols[:, ::-1][:, :depth].mean(axis=0))


def edge_strips(path):
    """The strip widths of a PNG at EDGES."""
    return [strip_px(v) for v in edge_bands(path, 48)]


def edge_step(path):
    """At EDGES: how far the first two rows / columns' mean brightness is from the one 8 pixels in, as a share of it."""
    return [abs(v[:2].mean() - v[8:10].mean()) / max(v[8:10].mean(), 1.0) for v in edge_bands(path, 12)]


def edge_flat(path):
    """At EDGES of a picture that should be one flat bright colour: how far the darkest (or brightest) of the first 8 rows /
    columns' mean brightness is from the one 40 pixels in, as a share of it. The row at the very edge counts in full."""
    return [abs(v[:8] - v[40]).max() / max(v[40], 1.0) for v in edge_bands(path, 48)]


def edge_text(values, fmt):
    return ", ".join(("%s " + fmt) % (e, v) for e, v in zip(EDGES, values))


def synthetic_checks():
    import numpy as np
    from PIL import Image
    check = gamectl.Checks("  ")
    path = os.path.join(os.environ.get("TMPDIR", "/tmp"), "edge_check_selftest.png")
    for want in [(0, 0, 0, 0), (3, 0, 0, 0), (0, 5, 0, 0), (4, 4, 0, 0), (0, 0, 1, 0), (0, 0, 2, 3)]:
        top, left, bottom, right = want
        a = np.full((600, 800), 0, np.uint8)
        a[:top, :] = a[600 - bottom:, :] = 90
        a[:, :left] = a[:, 800 - right:] = 90
        Image.fromarray(a).save(path)
        got = edge_strips(path)
        os.remove(path)
        check(all(abs(g - w) < 0.3 for g, w in zip(got, want)), "synthetic strips %s measured %s" % (want, edge_text(got, "%.2f")))
    a = np.full((600, 800), 120, np.uint8)
    a[:, :3] = 150
    a[599, :] = 90
    Image.fromarray(a).save(path)
    t, l, b, r = edge_step(path)
    os.remove(path)
    check(t < 0.01 and l > 0.2 and b > 0.1 and r < 0.01, "synthetic plain frame, a bright 3-column strip and a dark last row: " +
          edge_text((t, l, b, r), "%.2f"))
    a = np.full((600, 800), 255, np.uint8)
    a[599, :] = 128
    Image.fromarray(a).save(path)
    t, l, b, r = edge_flat(path)
    os.remove(path)
    check(max(t, l, r) < 0.01 and b > 0.4, "synthetic white fade, the last row half dark: " + edge_text((t, l, b, r), "%.2f"))
    return 1 if check.fails else 0


def main():
    if "--selftest" in sys.argv:
        return synthetic_checks()
    ap = cliargs.parser(__doc__)
    gamectl.add_hidden_args(ap, 49811, save="outside")
    cliargs.add(ap, ("--window", {"default": "1920x1080"}), ("--scales", {"default": "1,2,3,0"}), ("--shots", "keep the captures here"))
    a = ap.parse_args()
    shots = os.path.abspath(a.shots) if a.shots else None
    if shots:
        os.makedirs(shots, exist_ok=True)
    env = {"PS2X_GS": "hw", "PS2X_HIDDEN_WINDOW": a.window, "SA_UPSCALE": "0"}
    ini = ["iso=" + os.path.abspath(a.iso), "display.scale=2", "display.aspect=0", "display.vsync=0", "display.frame_interp=0",
           "defaults.version=3"]
    check = gamectl.Checks("  ")
    with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, env=env, keep=a.keep, prefix="edge_check_", ini_lines=ini, save=a.save) as g:
        g.boot()
        if not g.wait_player(420) or not g.skip_cutscenes(200):
            print("FAIL no player")
            return 1
        g.send("trainer god 1")
        g.send("trainer time 12 0 freeze")
        g.send("trainer weather 1")
        work = shots or g.work
        time.sleep(4)
        g.send("screenshot " + os.path.join(work, "start.png"), 120)  # where the game starts, HUD on (for a look)
        g.send(PLACES[0])
        time.sleep(15)

        def shot(name):
            path = os.path.join(work, name + ".png")
            g.send("screenshot " + path, 120)
            return edge_strips(path)

        for sc in a.scales.split(","):
            g.send("setting display.scale " + sc)
            time.sleep(4)
            g.send("native 02A3 0")
            g.send("native 016A 0 0")  # fade out at once
            time.sleep(3)
            v = shot("fade_s" + sc)
            check(max(v) <= LIMIT, "scale %s: black fade covers the edges (%s px, limit %.1f)" % (sc, edge_text(v, "%.2f"), LIMIT))
            g.send("native 0169 255 255 255")  # the fade's colour: white
            g.send("native 016A 0 0")
            time.sleep(3)
            path = os.path.join(work, "white_s" + sc + ".png")
            g.send("screenshot " + path, 120)
            v = edge_flat(path)
            check(max(v) <= 0.02, "scale %s: a white fade is flat to the last row and column (%s %% off)" % (sc, edge_text([100 * x for x in v], "%.1f")))
            g.send("native 0169 0 0 0")
            g.send("native 016A 0 1")  # fade in
            steps = []
            for i, place in enumerate(PLACES):
                g.send(place)
                time.sleep(8)
                path = os.path.join(work, "plain_s%s_%d.png" % (sc, i))
                g.send("screenshot " + path, 120)
                steps.append(edge_step(path))
            v = [min(e) for e in zip(*steps)]
            check(max(v) <= 0.05, "scale %s: a plain frame has no strip at its edges (%s %% off)" % (sc, edge_text([100 * x for x in v], "%.1f")))
        g.stop()
    print("edge_check: %s" % ("ok" if not check.fails else "%d FAILED" % len(check.fails)))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())

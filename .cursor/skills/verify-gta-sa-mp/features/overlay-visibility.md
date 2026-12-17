# Overlay and stream visibility

Player looks and character models stay loaded and visible when the game swaps overlays (cutscenes, clothes rebuilds).
Players do not turn invisible or freeze after a cutscene.

## Sub-features

- `overlay-clothes` a clothes rebuild keeps the overlay the game had resident.
- `overlay-cutscene` looks held back while cutscene.nm was loaded are applied after the cutscene.
- `overlay-no-missing` no client log has a call into code that is not loaded.

## How to get to it (user POV)

- Friends change clothes or looks, or watch or skip a cutscene, and still see each other.

## Driving it with tools/mp

Preconditions:

- Baseline preconditions from the README hold.

- **Clothes rebuild.** Run `taskpolicy -b python3 tools/mp/ovlcheck.py 2>&1 | tee /tmp/ovlcheck.txt`. Output has `PASS`.
- **Cutscene looks.** Run `taskpolicy -b python3 tools/mp/lookdrain.py`; `PASS`.
- **Missing code.** In an `mp.py -n 3` `summary.json`, every client's `log_counts.missing_target` is 0.

## Gotchas

- `ovlcheck.py` starts 1 game; it checks that each clothes rebuild loads clothes.nm and unloads it again, not multiplayer visibility. Between rebuilds the overlay name is "" (normal). `--drop-trigger "puppet clothes"` and `--expect-overlay nosuch.nm` must each FAIL.
- Not run in the GSC-2 sweep; its first run from the repo copy is still to be done.

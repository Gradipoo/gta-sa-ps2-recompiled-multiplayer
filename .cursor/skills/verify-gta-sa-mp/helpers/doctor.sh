#!/bin/bash
# Read-only check: is this checkout worth driving with tools/mp? Prints DOCTOR OK or DOCTOR NOT OK.
cd "$(dirname "$0")/../../../.." || exit 2
REPO=${MP_REPO:-$(pwd)}
LOCK=~/Documents/projects/gta-sa-mp-harness/MAC_BUSY.lock
bad=()
echo "repo: $REPO  commit: $(git -C "$REPO" rev-parse --short HEAD 2>/dev/null)  branch: $(git -C "$REPO" branch --show-current 2>/dev/null)"
case "$REPO" in */gta-sa-multiplayer) bad+=("this is Sean's main checkout; use a separate worktree");; esac
if [ -e "$LOCK" ]; then echo "lock: held by: $(cat "$LOCK")"; else echo "lock: free"; fi
others=$(pgrep -fl 'mp\.py|loop\.sh|lookdrain|farprobe|cardead|hp0probe|deadstate|ovlcheck' | grep -v doctor.sh)
if [ -n "$others" ]; then echo "harness running:"; echo "$others" | sed 's/^/  /'; bad+=("another harness is running"); else echo "harness running: none"; fi
echo "game processes: $(pgrep -f 'build/sa|/c[0-9]/game' | wc -l | tr -d ' ')"
cd "$REPO" || exit 2
if ! python3 - <<'PY'
import os, sys
sys.path.insert(0, os.path.join(os.getcwd(), "tools", "mp"))
import paths
exe = paths.exe()
print("exe:", exe, "exists" if os.path.exists(exe) else "MISSING (build with python3 tools/build.py or set MP_EXE)")
ok = os.path.exists(exe)
try:
    iso = paths.iso()
    print("disc image:", "found" if os.path.exists(iso) else "path set but missing (check SA_ISO / build/sa.ini)")
    ok = ok and os.path.exists(iso)
except SystemExit:
    print("disc image: not configured (set SA_ISO or iso= in build/sa.ini)"); ok = False
sys.exit(0 if ok else 1)
PY
then bad+=("binary or disc image missing"); fi
busy=$(python3 - <<'PY'
import socket, sys, os
sys.path.insert(0, os.path.join(os.getcwd(), "tools", "mp"))
import paths
b = []
for p in [7780, 7790, 7796, 7797]:
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try: s.bind(("0.0.0.0", paths.port(p)))
    except OSError: b.append(p)
    s.close()
for p in list(range(47800, 47804)) + [47900, 47960, 47961, 47970, 47990, 47991, 48400, 48410]:
    s = socket.socket()
    try: s.bind(("127.0.0.1", paths.port(p)))
    except OSError: b.append(p)
    s.close()
print(" ".join(map(str, b)))
PY
)
if [ -n "$busy" ]; then echo "ports busy: $busy"; bad+=("ports busy"); else echo "ports: free"; fi
if [ ${#bad[@]} -eq 0 ]; then echo "DOCTOR OK"; exit 0; fi
echo "DOCTOR NOT OK: ${bad[*]}"; exit 1

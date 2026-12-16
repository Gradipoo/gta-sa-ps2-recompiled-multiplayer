#!/bin/bash
# loop.sh [N]: run mp.py alternating -n 3 / -n 4 until a run fails or N runs pass (default 12). Extra mp.py args in $MPARGS.
# One line per run in runs/loop-results.txt (runs/ is git-ignored). From the repo root: tools/mp/loop.sh 16
cd "$(dirname "$0")"
mkdir -p runs
N="$1"; [ -z "$N" ] && N=12
for i in $(seq 1 $N); do
  n=$(( i % 2 == 1 ? 3 : 4 ))
  out=$(python3 mp.py -n $n $MPARGS 2>&1); rc=$?
  dir=$(echo "$out" | grep -o 'runs/[0-9-]*-n[0-9]' | tail -1)
  echo "$(date +%H:%M:%S) run $i n=$n rc=$rc $dir" >> runs/loop-results.txt
  echo "$out" | grep -E 'log:|FAIL|PASS|  - ' | sed 's/^/    /' >> runs/loop-results.txt
  [ $rc -ne 0 ] && break
done
echo "$(date +%H:%M:%S) loop done" >> runs/loop-results.txt

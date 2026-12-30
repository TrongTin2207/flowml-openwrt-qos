#!/bin/bash
# matrix_inet.sh -- experiment 2 with real Internet flows, all runs: FPS x CONF. Then restore.sh and the table.
#   FPS="10 30 100" CONF="0 128 200 230 256" DUR=40 bash exp2_hybrid/matrix_inet.sh
. "$(dirname "$0")/../env.sh"; cd "$HML" || exit 1
FPS=${FPS:-10 30 100}; CONF=${CONF:-0 128 200 230 256}; DUR=${DUR:-40}
for f in $FPS; do for c in $CONF; do bash exp2_hybrid/run_inet.sh f${f}_c$c $f $c $DUR || break 2; sleep 20; done; done
bash exp2_hybrid/restore.sh
$PY exp2_hybrid/analyze.py results/exp2_inet/f*_c* | tee results/exp2_inet/summary.md

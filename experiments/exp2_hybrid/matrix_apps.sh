#!/bin/bash
# matrix_apps.sh -- experiment 3: real application flows (a Vimeo video, a Jitsi audio call, a Jitsi video call, the game
# slither.io) from the pi to the Internet through the board, alone and with 30 and 100 new download flows per second in
# the background (run_inet.sh APP=). conf_thresh 230 (the deployed value). 12 runs of 150 s.
# Results in results/$R/ (default exp3b_apps; exp3_apps is the first attempt, see its summary), table in summary.md.
R=${RES:-exp3b_apps}
cd "$(dirname "$0")/.." || exit 1
for app in ${APPS:-vstream voice rtvideo game}; do for fps in ${FPS:-0 30 100}; do
  APP=$app RES=$R bash exp2_hybrid/run_inet.sh ${app}_f$fps $fps ${CONF:-230} ${DUR:-150}; sleep 20
done; done
bash exp2_hybrid/restore.sh
. ./env.sh; { $PY exp2_hybrid/analyze_app.py results/$R/*_f*; echo; $PY exp2_hybrid/analyze.py results/$R/*_f*; } | tee results/$R/summary.md

#!/bin/bash
# run.sh NAME MODE [SECONDS] -- experiment 1, one run: what do the queues of the board do for an application
# while best-effort traffic fills the line? Runs on the lab server; drives the board and pi42 over ssh.
#   MODE  off    every flow in one queue (ECM does not hand the class to PPE), PAUSE off
#         on     one queue per class (1:10 Voice/Game, 1:20 RTVideo, 1:30 VStream, 1:40 Other), PAUSE off
#         on_fc  as "on" but with PAUSE to the switch left on: the board as it was before 2026-12-19
#   env   RATE=20Mbit   shaper on eth0 (both directions leave through eth0)
#         BG=12 WEB=2   best-effort load from pi42: parallel downloads / web-page loops (0 0 = no load)
#         FG=vstream    application started by the script on pi42 (vstream = a YouTube video in Chromium);
#                       FG=none when you play the application yourself on another LAN device
#         URL=a,b,...   videos for FG=vstream, a new one every 40 s        WARM=15  seconds of load before measuring
# Measured for SECONDS (default 90), everything lands in results/exp1/NAME/:
#   probe.csv    round-trip time and loss of one probe flow per queue (exp1_qos/probe_setup.sh)
#   board.samp   once a second: bytes and drops per queue, CPU; every 2 s bytes and label of every flow
#   vstream.csv  player state once a second (FG=vstream)      bg.log  transfers of the load
# Then: $PY exp1_qos/analyze.py results/exp1/NAME...
# The whole LAN is limited to RATE while a run lasts. At the end the board is put back to 1000Mbit, classes on.
. "$(dirname "$0")/../env.sh"; cd "$HML" || exit 1
NAME=$1; MODE=$2; DUR=${3:-90}
RATE=${RATE:-20Mbit}; BG=${BG:-12}; WEB=${WEB:-2}; FG=${FG:-vstream}; WARM=${WARM:-15}; URL=${URL:-https://www.youtube.com/watch?v=LXb3EKWsInQ,https://www.youtube.com/watch?v=aqz-KE-bpKQ}
case "$MODE" in off) DSCP=0; FC=off ;; on) DSCP=1; FC=off ;; on_fc) DSCP=1; FC=on ;; *) sed -n 2,18p "$0"; exit 2 ;; esac
OUT=$HML/results/exp1/$NAME; mkdir -p "$OUT"; FMT=/home/user/vnpt/experiments/flowml-kmod/tools
bssh "mkdir -p $BDIR" && pssh "mkdir -p $PDIR/$NAME; rm -f $PDIR/$NAME/*" || exit 1
bput common/board_sampler.sh exp1_qos/probe_setup.sh $BDIR && bput $FMT/qos_setup.sh /tmp/flowml && pput exp1_qos/udp_probe.py exp1_qos/bg_load.py exp1_qos/vstream.py $PDIR || exit 1
python3 exp1_qos/udp_probe.py server >/dev/null 2>&1 & ECHO=$!
restore(){ kill $ECHO 2>/dev/null
	bssh "kill \$(cat $BDIR/sampler.pid) 2>/dev/null; sh $BDIR/probe_setup.sh down; cd /tmp/flowml; sh qos_setup.sh down; sh qos_setup.sh up; sh qos_setup.sh show | head -2"; }
trap 'restore; exit 1' INT TERM
bssh "cd /tmp/flowml && { sh qos_setup.sh down; RATE=$RATE R_MIN=1Mbit FC=$FC sh qos_setup.sh up; } && echo $DSCP > /sys/kernel/debug/ecm/ecm_classifier_dscp/enabled && echo 1 > /sys/kernel/debug/ecm/ecm_db/defunct_all && sh $BDIR/probe_setup.sh up && { sh $BDIR/board_sampler.sh $BDIR/$NAME.samp 1 2 >/dev/null 2>&1 & echo \$! > $BDIR/sampler.pid; }" || { restore; exit 1; }
{ echo "name=$NAME mode=$MODE dur=$DUR rate=$RATE bg=$BG web=$WEB fg=$FG warm=$WARM url=$URL"
  echo "clock_server=$(date +%s.%N) clock_board=$(bssh 'date +%s') clock_pi=$(pssh 'date +%s.%N')"; } > "$OUT/meta.txt"
L=""; [ $((BG + WEB)) -gt 0 ] && L="(python3 bg_load.py $((WARM + DUR + 5)) $NAME/bg.log $BG $WEB >/dev/null 2>&1 &);"
V=""; [ "$FG" = vstream ] && V="python3 vstream.py '$URL' $DUR $NAME/vstream.csv >/dev/null 2>&1 &"
echo "$NAME: $MODE, $RATE, load $BG+$WEB, measuring $DUR s"
pssh "cd $PDIR; $L sleep $WARM; python3 udp_probe.py client $DUR $NAME/probe.csv & $V wait; sleep 6"
bssh "kill \$(cat $BDIR/sampler.pid)"; bget $BDIR/$NAME.samp "$OUT/board.samp"; bssh "rm -f $BDIR/$NAME.samp"
for f in probe.csv bg.log vstream.csv; do pget $PDIR/$NAME/$f "$OUT/$f" 2>/dev/null; [ -s "$OUT/$f" ] || rm -f "$OUT/$f"; done
restore; ls -la "$OUT"

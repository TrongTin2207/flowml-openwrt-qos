#!/bin/bash
# run_inet.sh NAME FLOWS_PER_S CONF [SECONDS] -- experiment 2 with real Internet flows, one run.
# Like run.sh, but the load is exp2_hybrid/gen.c (GEN=py: inet.py, as in results/exp2_inet) on pi42: FLOWS_PER_S new HTTPS connections per second from the pi
# through the board to public sites (urls.txt), BYTES read on each. Nothing is replayed and nothing is forwarded to the
# lab server. All these flows are downloads, so the truth is "Other" for every one of them: the run measures cost and
# delay of the kernel/daemon split on real flows; it says how often Other is recognised, nothing about the other 4 labels.
#   BYTES=N (environment) bytes asked for per connection, default 24000 (about 40 packets with the TLS handshake). The lab's
#         Internet line carries about 40 Mbit/s; with 100000 bytes, 100 flows/s asked for 80 Mbit/s and 2/3 of the fetches
#         timed out (results/exp2_inet_overload). 100 flows/s x 24000 bytes is about 23 Mbit/s.
#   APP=vstream|voice|rtvideo|game (environment) also run one real application on the pi for the whole run (app.sh: a
#         Vimeo video, a Jitsi call with a second browser on this server (peer.sh), or slither.io, in headless Chromium);
#         FLOWS_PER_S may then be 0 (application alone). RES=dir under results/.
#   GEN=c|py (environment) the generator: gen.c (default, 0.6 of a pi core at 100 flows/s, one process) or inet.py
#         (one Python process is at 92 % of a core at 100 flows/s, so 4 of them: with a browser beside it the pi was overloaded).
#   PROCS=N (environment) generator processes on the pi, default 1 for gen.c, 4 for inet.py.
#   CONF  conf_thresh 0..256 (0 = the kernel decides every flow, 256 = every flow goes to the daemon)
# accept_thresh is set to 0 for the run, so every decision shows as a label (restore.sh puts ACCEPT back, default 230).
# Lands in results/exp2_inet/NAME/ (same files as run.sh). Afterwards: restore.sh.
. "$(dirname "$0")/../env.sh"; cd "$HML" || exit 1
# PI_LAN=1 (default): reach pi42 at its LAN address through the board (tailscale on the pi is down since 2026-12-19)
[ "${PI_LAN:-1}" = 1 ] && _p(){ SSH_ASKPASS=$HML/env/ask_pi.sh SSH_ASKPASS_REQUIRE=force setsid -w ssh $_O -o ProxyCommand=$HML/env/pi_via_board.sh -o HostKeyAlias=pi42-lan user@192.168.50.2 "$@"; }
PDIR=/tmp/hml     # not /dev/shm: files there vanish when the ssh session of the user ends
NAME=$1; FPS=$2; CONF=$3; DUR=${4:-40}; OUT=$HML/results/${RES:-exp2_inet}/$NAME
RID=$NAME.$(date +%m%d%H%M%S)     # names of the files on the board and the pi: unique per run (flowml-mon appends to its log, and old *.part files of a run with the same NAME were once merged into client.csv)
[ -n "$CONF" ] || { sed -n 2,9p "$0"; exit 2; }
[ "${FPS%.*}" -le 100 ] || [ -n "$FORCE" ] || { echo "more than 100 flows/s: the lab network went down during a 300 flows/s run (2026-12-19); FORCE=1 to run anyway"; exit 2; }
mkdir -p "$OUT"; bssh "mkdir -p $BDIR" && pssh "mkdir -p $PDIR" || exit 1
bput common/board_sampler.sh $BDIR && pput exp2_hybrid/inet.py exp2_hybrid/gen.c exp2_hybrid/urls.txt exp2_hybrid/app.sh exp2_hybrid/cdp.py $PDIR || exit 1
GEN=${GEN:-c}; [ $GEN = c ] && { NP=${PROCS:-1}; G=./gen; pssh "cd $PDIR && gcc -O2 gen.c -o gen -l:libssl.so.3 -l:libcrypto.so.3" || exit 1; } || { NP=${PROCS:-4}; G="python3 inet.py"; }
ROOM=hml$(echo $NAME | tr -cd a-z0-9)$RANDOM$RANDOM
bssh "cd /tmp/flowml; ./flowmlctl set conf_thresh=$CONF accept_thresh=0 || exit 1
for p in \$(pidof flowml-off); do kill \$p; done; sleep 1
(./flowml-off off5.fcm -v > $BDIR/$RID.off.log 2> $BDIR/$RID.off.err &)
(./flowml-mon --log $BDIR/$RID.ev >/dev/null 2>&1 & echo \$! > $BDIR/evlog.pid)
(sh $BDIR/board_sampler.sh $BDIR/$RID.samp 1 0 >/dev/null 2>&1 & echo \$! > $BDIR/sampler.pid)
sleep 1; pidof flowml-off >/dev/null" || { echo "daemon did not start"; exit 1; }
{ echo "name=$NAME fps=$FPS conf=$CONF dur=$DUR gen=inet bytes=${BYTES:-24000} procs=$NP genprog=$GEN app=${APP:-none}"
  echo "clock_server=$(date +%s.%N) clock_board=$(bssh 'date +%s') clock_pi=$(pssh 'date +%s.%N')"; } > "$OUT/meta.txt"
echo "$NAME: $FPS flows/s, conf_thresh $CONF, $DUR s"; sleep 5
case "$APP" in voice|rtvideo) bash exp2_hybrid/peer.sh $APP $DUR $ROOM > "$OUT/peer.log" 2>&1 & esac
pssh "cd $PDIR; echo t_start,sport,idx,label,dst,bytes,secs,err > $RID.0.part
[ -n '$APP' ] && { ROOM=$ROOM bash app.sh $APP $DUR $NAME > $RID.app.log 2>&1 & }
[ $FPS = 0 ] || for k in \$(seq 0 $((NP - 1))); do $G urls.txt \$(echo $FPS $NP | awk '{print \$1 / \$2}') $DUR $RID.\$k.part ${BYTES:-24000} \$k/$NP & done; wait
{ head -1 $RID.0.part; cat $RID.*.part | grep '^[0-9]' | sort; echo \"# \$(cat $RID.*.part | grep -c '^[0-9]') flows, generator processes $NP, their own summaries: \$(grep -h '^#' $RID.*.part | tr '\n' ' ')\"; } > $RID.csv
grep -h '^#' $RID.*.part; cut -d, -f8 $RID.csv | grep -v '^#' | sort | uniq -c | sort -rn | head -5"
sleep 12
bssh "/tmp/flowml/flowmlctl flows > $BDIR/$RID.flows; kill \$(cat $BDIR/sampler.pid) \$(cat $BDIR/evlog.pid); for p in \$(pidof flowml-off); do kill \$p; done; sleep 1; /tmp/flowml/flowmlctl stats | grep -E 'event_drop|fallback_timeout|fallback_overflow'"
for f in off.log off.err samp ev flows; do bget $BDIR/$RID.$f "$OUT/$f"; done; mv "$OUT/samp" "$OUT/board.samp"; mv "$OUT/ev" "$OUT/events.jsonl"
pget $PDIR/$RID.csv "$OUT/client.csv"; [ -n "$APP" ] && pget $PDIR/$RID.app.log "$OUT/app.log"

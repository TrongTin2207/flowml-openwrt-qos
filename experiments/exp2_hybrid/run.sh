#!/bin/bash
# run.sh NAME FLOWS_PER_S CONF [SECONDS] -- experiment 2, one run: cost and delay of the kernel/userspace split.
# Runs on the lab server; drives the board and pi42 over ssh.
#   FLOWS_PER_S  new flows per second from pi42 (exp2_hybrid/replay.py: recorded flows of the 5 labels, replayed as UDP)
#   CONF         conf_thresh of flowml, 0..256: the kernel model decides a flow alone when its confidence is >= CONF/255,
#                otherwise the daemon is asked. 0 = the kernel decides every flow first, 256 = every flow goes to the daemon.
#   SECONDS      length of the load (default 40); the board is watched 5 s before and 12 s after it
# For the run the daemon flowml-off is restarted without -R (so the replayed flows do not land in the training rows) and
# with its own log; exp2_hybrid/restore.sh puts the board back (conf_thresh 230, the daemon as before).
# Lands in results/exp2/NAME/: client.csv (truth: source port -> label), events.jsonl (every classification the kernel
# announced, with its timings), off.log / off.err (the daemon), board.samp (CPU and counters once a second), meta.txt.
. "$(dirname "$0")/../env.sh"; cd "$HML" || exit 1
NAME=$1; FPS=$2; CONF=$3; DUR=${4:-40}; PORT=40500; OUT=$HML/results/exp2/$NAME; VIP=10.99.1.1
# pi42 cannot reach the lab server directly (it has 192.168.101.2 on its LAN port), so it sends to $VIP and the board
# forwards that to the server (DNAT, table hmlreplay). No proxy ARP: it was on when the lab network went down on 2026-12-19.
[ "${FPS%.*}" -le 100 ] || [ -n "$FORCE" ] || { echo "more than 100 flows/s: the lab network went down during a 300 flows/s run (2026-12-19); FORCE=1 to run anyway"; exit 2; }
[ -n "$CONF" ] || { sed -n 2,12p "$0"; exit 2; }
mkdir -p "$OUT"; bssh "mkdir -p $BDIR" && pssh "mkdir -p $PDIR" || exit 1
bput common/board_sampler.sh $BDIR && pput exp2_hybrid/replay.py exp2_hybrid/flows.json $PDIR || exit 1
python3 exp2_hybrid/replay.py server $PORT exp2_hybrid/flows.json >/dev/null 2>&1 & SRVPID=$!
trap 'kill $SRVPID 2>/dev/null' EXIT
bssh "cd /tmp/flowml; conntrack -D -p udp --dport $PORT >/dev/null 2>&1; nft delete table ip hmlreplay 2>/dev/null
nft add table ip hmlreplay && nft 'add chain ip hmlreplay pre { type nat hook prerouting priority -110; }' && nft add rule ip hmlreplay pre iifname br-lan ip daddr $VIP udp dport $PORT dnat to $SRV || exit 1
./flowmlctl set conf_thresh=$CONF || exit 1
for p in \$(pidof flowml-off); do kill \$p; done; sleep 1
(./flowml-off off5.fcm -v > $BDIR/$NAME.off.log 2> $BDIR/$NAME.off.err &)
(./flowml-mon --log $BDIR/$NAME.ev >/dev/null 2>&1 & echo \$! > $BDIR/evlog.pid)
(sh $BDIR/board_sampler.sh $BDIR/$NAME.samp 1 0 >/dev/null 2>&1 & echo \$! > $BDIR/sampler.pid)
sleep 1; pidof flowml-off >/dev/null" || { echo "daemon did not start"; exit 1; }
{ echo "name=$NAME fps=$FPS conf=$CONF dur=$DUR"
  echo "clock_server=$(date +%s.%N) clock_board=$(bssh 'date +%s') clock_pi=$(pssh 'date +%s.%N')"; } > "$OUT/meta.txt"
echo "$NAME: $FPS flows/s, conf_thresh $CONF, $DUR s"; sleep 5
pssh "cd $PDIR; python3 replay.py client $VIP $PORT flows.json $FPS $DUR $NAME.csv; tail -1 $NAME.csv"
sleep 12
bssh "kill \$(cat $BDIR/sampler.pid) \$(cat $BDIR/evlog.pid); for p in \$(pidof flowml-off); do kill \$p; done; sleep 1; /tmp/flowml/flowmlctl stats | grep -E 'event_drop|fallback_timeout|fallback_overflow'"
for f in off.log off.err samp ev; do bget $BDIR/$NAME.$f "$OUT/$f"; done; mv "$OUT/samp" "$OUT/board.samp"; mv "$OUT/ev" "$OUT/events.jsonl"
bssh "rm -f $BDIR/$NAME.*; conntrack -D -p udp --dport $PORT >/dev/null 2>&1"; pget $PDIR/$NAME.csv "$OUT/client.csv"; pssh "rm -f $PDIR/$NAME.csv"

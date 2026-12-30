#!/bin/sh
# board_sampler.sh OUT [INTERVAL_S] [FLOWS_EVERY] -- runs ON the board until killed.
# Every INTERVAL_S seconds appends one snapshot to OUT:
#   #T <uptime>            time of the snapshot (seconds since boot, 0.01 s steps)
#   cpu...                 /proc/stat cpu lines (jiffies per core and kind)
#   #P <pid stat>          /proc/PID/stat of flowml-off and flowml-mon (CPU time of each)
#   #TC  + tc -s class     bytes / packets / drops of every ppehtb class on eth0
#   #ST  + flowmlctl stats counters, states, sources
#   #FL  + flowmlctl flows every FLOWS_EVERY-th snapshot (0 = never): bytes and label of each flow
# The first line is "#START <epoch> <uptime>" so snapshots can be put on the wall clock.
OUT=$1; IV=${2:-1}; FE=${3:-0}; n=0
echo "#START $(date +%s) $(cut -d' ' -f1 /proc/uptime)" > $OUT
while :; do
	echo "#T $(cut -d' ' -f1 /proc/uptime)"
	grep '^cpu' /proc/stat
	for p in $(pidof flowml-off flowml-mon); do echo "#P $(cat /proc/$p/stat 2>/dev/null)"; done
	echo "#TC"; tc -s class show dev eth0
	echo "#ST"; /tmp/flowml/flowmlctl stats
	if [ $FE -gt 0 ] && [ $((n % FE)) = 0 ]; then echo "#FL"; /tmp/flowml/flowmlctl flows; fi
	n=$((n + 1)); sleep $IV
done >> $OUT

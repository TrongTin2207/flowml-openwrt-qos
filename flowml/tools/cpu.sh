#!/bin/sh
# cpu.sh SECONDS -- on the board: busy % of all cores over the interval (from /proc/stat), softirq share apart
a=$(head -1 /proc/stat); sleep ${1:-10}; b=$(head -1 /proc/stat)
echo "$a $b" | awk '{u=$13-$2; n=$14-$3; s=$15-$4; i=$16-$5; w=$17-$6; q=$18-$7; sq=$19-$8; t=u+n+s+i+w+q+sq; printf "busy %.1f%% (usr %.1f sys %.1f irq %.1f softirq %.1f) over %d jiffies\n", 100*(t-i-w)/t, 100*u/t, 100*s/t, 100*q/t, 100*sq/t, t}'

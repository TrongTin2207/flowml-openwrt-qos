#!/bin/bash
# restore.sh -- after experiment 2: the board as it runs normally (conf_thresh 230, daemon with the row recorder, forwarding rule removed).
. "$(dirname "$0")/../env.sh"
bssh "cd /tmp/flowml; for p in \$(pidof flowml-off); do kill \$p; done; sleep 1; ./flowmlctl set conf_thresh=230 accept_thresh=${ACCEPT:-230}; nft delete table ip hmlreplay 2>/dev/null
(./flowml-off off5.fcm -v -R rows_up.csv >> off.log 2>> off.err &)
sleep 1; ps w | grep '[f]lowml-'; ./flowmlctl stats | grep -E 'conf_thresh|^source'"

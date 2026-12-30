#!/bin/sh
# undo everything unless /tmp/flowml/ok appears within 180 s
i=0; while [ $i -lt 180 ]; do [ -f /tmp/flowml/ok ] && exit 0; sleep 1; i=$((i+1)); done; sh /tmp/flowml/stop.sh

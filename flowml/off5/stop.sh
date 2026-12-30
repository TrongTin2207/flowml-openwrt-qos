#!/bin/sh
# stop.sh -- on the board: daemons, qdisc, modules off; ECM accelerates everything as before
cd /tmp/flowml; killall flowml-mon flowml-off 2>/dev/null; sleep 1
sh ./qos_setup.sh down; rmmod flowml_policy; rmmod flowml_core; lsmod | grep flowml; cat off.err

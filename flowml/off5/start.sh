#!/bin/sh
# CONF=256 sh start.sh: every flow asks userspace (as before the kernel/userspace split)
# start.sh -- on the board, in /tmp/flowml: modules, model, QoS, 5-class daemon, web on :8088 (LAN and eth0.1)
cd /tmp/flowml || exit 1
echo 0 > /sys/kernel/debug/ecm/ecm_classifier_default/accel_delay_pkts
insmod ./flowml_core.ko && insmod ./flowml_policy.ko || exit 1
./flowmlctl set conf_thresh=${CONF:-230} accept_thresh=0 min_rate_bps=4000000000 || exit 1
./flowmlctl load k5.blob || exit 1
(./flowml-off off5.fcm -v >/tmp/flowml/off.log 2>/tmp/flowml/off.err &)
sleep 1
sh ./qos_setup.sh up
(./flowml-mon --http 8088 --bind br-lan,eth0.1 >/tmp/flowml/mon.log 2>&1 &)
sleep 1; cat off.err mon.log; ./flowmlctl stats | head -6

#!/bin/sh
# qos_setup.sh up|down|show [DEV] -- runs ON the board.
# PPE (hardware) HTB on the physical port; classes match the model's class table
# (tools/export_model.py DEFAULT_PRIO): 1:10 Voice/Game, 1:20 RTVideo, 1:30 VStream,
# 1:40 Background and everything not classified (default queue). ppehtb has 4 priorities.
# ECM only hands skb->priority to PPE as the qos tag when its DSCP classifier is on
# (ecm_classifier_dscp/enabled=1; off by default on vnpt-3): "up" turns it on, "down" off.
# PPE qdiscs cannot sit on VLAN devices (eth0.4: EINVAL).
# On vnpt-3 both br-lan (eth0.1-3) and the WAN (eth0.4) leave through eth0, so one qdisc
# serves both directions and the same classid is used for up and down.
# Flow control (found 2026-12-19, vnpt-2): the PPE port of eth0 sends PAUSE frames to the LAN switch as soon as
# a queue fills. The switch then holds every packet for eth0 in one line, whatever its class and direction,
# so the classes only work when PAUSE is off: "up" turns TX flow control of the port off (FC=on keeps it),
# "down" turns it back on. ethtool does not show or change this; ssdk_sh does.
DEV=${2:-eth0}
RATE=${RATE:-1000Mbit}
PPE_PORT=${PPE_PORT:-2}		# PPE port number of eth0 on this board
FC=${FC:-off}
case "$1" in
up)
	tc qdisc add dev $DEV root handle 1: ppehtb || exit 1
	tc class add dev $DEV parent 1: classid 1:1 ppehtb rate $RATE crate $RATE burst 100k cburst 100k
	p=0
	for c in 10 20 30 40; do
		tc class add dev $DEV parent 1:1 classid 1:$c ppehtb rate ${R_MIN:-10Mbit} crate $RATE burst 100k cburst 100k priority $p || exit 1
		if [ $c = 40 ]; then d=set_default; else d=; fi
		tc qdisc add dev $DEV parent 1:$c handle $c: ppepfifo limit 200 $d || exit 1
		p=$((p + 1))
	done
	if [ "$FC" = on ]; then f=enable; else f=disable; fi
	ssdk_sh port txfcstatus set $PPE_PORT $f >/dev/null 2>&1
	echo 1 > /sys/kernel/debug/ecm/ecm_classifier_dscp/enabled
	echo 1 > /sys/kernel/debug/ecm/ecm_db/defunct_all ;;
down)	tc qdisc del dev $DEV root
	ssdk_sh port txfcstatus set $PPE_PORT enable >/dev/null 2>&1
	echo 0 > /sys/kernel/debug/ecm/ecm_classifier_dscp/enabled
	echo 1 > /sys/kernel/debug/ecm/ecm_db/defunct_all ;;
show)	ssdk_sh port txfcstatus get $PPE_PORT 2>&1 | grep -o 'Value.*' | sed 's/^/PAUSE to the switch: /'; tc -s class show dev $DEV; tc -s qdisc show dev $DEV | grep -A2 ppepfifo ;;
*)	echo "qos_setup.sh up|down|show [DEV]"; exit 2 ;;
esac

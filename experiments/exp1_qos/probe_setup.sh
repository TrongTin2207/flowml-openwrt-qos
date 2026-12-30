#!/bin/sh
# probe_setup.sh up|down -- runs ON the board.
# Latency probes: one small UDP echo flow per ppehtb class, from pi42 (192.168.1.50) to the echo server
# on the WAN side (192.168.101.218), ports 39991..39994. The board gives the flow to port 3999N, both
# directions, the priority of class N (39991 -> 1:10, 39992 -> 1:20, 39993 -> 1:30, 39994 -> 1:40), and
# flowml is told not to manage those ports (bypass_ports). ECM then offloads the four flows to PPE with
# that priority as the qos tag: a probe packet waits in exactly the hardware queue that an offloaded
# flow of that class waits in. This only steers the measurement flows, never a real flow.
# Two things found while building this (2026-12-19), both needed for a valid probe:
#   - a ping, or any packet that goes through the CPU, does not show the class: it leaves through another path;
#   - a flow that is DNATed and SNATed is accelerated by SFE (software), not by PPE. So the probe must be
#     a plain routed flow. pi42 has 192.168.101.2/24 on its LAN port and would ARP for the server itself;
#     proxy_arp on br-lan makes the board answer, and the probe binds 192.168.1.50 as its source.
P0=39990
case "$1" in
up)	echo "probe_setup.sh: disabled. It needs proxy_arp on br-lan, which was on when the lab network 192.168.101.0/24 went down (2026-12-19). The probe has to be rebuilt without it before exp1 runs again."; exit 1
	nft delete table ip hmlprobe 2>/dev/null
	/tmp/flowml/flowmlctl set bypass_ports=53,$((P0+1)),$((P0+2)),$((P0+3)),$((P0+4)) || exit 1
	echo 1 > /proc/sys/net/ipv4/conf/br-lan/proxy_arp
	nft -f - <<E
table ip hmlprobe {
	chain post { type filter hook postrouting priority 99;
		meta l4proto udp ct original proto-dst $((P0+1)) meta priority set 1:10
		meta l4proto udp ct original proto-dst $((P0+2)) meta priority set 1:20
		meta l4proto udp ct original proto-dst $((P0+3)) meta priority set 1:30
		meta l4proto udp ct original proto-dst $((P0+4)) meta priority set 1:40
	}
}
E
	;;
down)	nft delete table ip hmlprobe; echo 0 > /proc/sys/net/ipv4/conf/br-lan/proxy_arp
	/tmp/flowml/flowmlctl set bypass_ports=53 ;;
*)	echo "probe_setup.sh up|down"; exit 2 ;;
esac

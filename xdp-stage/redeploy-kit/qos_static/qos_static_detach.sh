#!/bin/sh
# Go kich ban B: bo loc pref 50, cay HTB; giu clsact neu con bo loc khac (bo thu window). Xoa pin.
[ "$#" -eq 2 ] || { echo "Usage: sh qos_static_detach.sh <LAN> <WAN>" >&2; exit 2; }
for i in "$1" "$2"; do
  tc filter del dev "$i" egress pref 50 2>/dev/null
  tc qdisc del dev "$i" root 2>/dev/null
  tc filter show dev "$i" egress | grep -q . || tc filter show dev "$i" ingress | grep -q . || tc qdisc del dev "$i" clsact 2>/dev/null
done
rm -rf /sys/fs/bpf/qos_static
echo "Da go kich ban B tren $1 $2"

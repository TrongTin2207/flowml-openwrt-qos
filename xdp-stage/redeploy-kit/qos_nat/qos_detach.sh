#!/bin/sh
# Go 3 bo loc QoS va HTB. Khong dung toi bo loc thu window (pref 100).
if [ "$#" -lt 3 ]; then echo "Usage: sh qos_detach.sh /sys/fs/bpf/qos_<ten> <cong LAN> <cong WAN> [--remove-pins]" >&2; exit 2; fi
root=$1; lan=$2; wan=$3
tc filter del dev "$lan" egress pref 50 2>/dev/null && echo "Da go QoS LAN egress"
tc filter del dev "$lan" ingress pref 50 2>/dev/null && echo "Da go QoS LAN ingress"
tc filter del dev "$wan" egress pref 50 2>/dev/null && echo "Da go QoS WAN egress"
for i in "$lan" "$wan"; do
  if tc qdisc show dev "$i" | grep -q 'qdisc htb 1: root'; then tc qdisc del dev "$i" root && echo "Da xoa HTB tren $i"; fi
  if tc qdisc show dev "$i" | grep -q clsact && [ -z "$(tc filter show dev "$i" egress)" ] && [ -z "$(tc filter show dev "$i" ingress)" ]; then
    tc qdisc del dev "$i" clsact && echo "Da xoa clsact tren $i"
  fi
done
if [ "${4:-}" = "--remove-pins" ]; then
  case "$root" in /sys/fs/bpf/qos_*) rm -rf "$root" && echo "Da xoa $root";; *) echo "Khong xoa: duong dan khong hop le" >&2;; esac
fi

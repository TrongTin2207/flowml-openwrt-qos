#!/bin/sh
# Gan XDP (chieu vao = chieu len) va TC egress (chieu ra = chieu xuong) len CUNG mot cong LAN.
set -eu
if [ "$#" -ne 2 ]; then echo "Usage: sh bidir_attach.sh /sys/fs/bpf/flow_final_<ten> <cong LAN, vd eth0.1>" >&2; exit 2; fi
root=$1
ifc=$2
[ -e "$root/prog" ] && [ -e "$root/prog_tc" ] || { echo "Thieu $root/prog hoac $root/prog_tc" >&2; exit 1; }
ip link show dev "$ifc" >/dev/null
tc qdisc show dev "$ifc" | grep -q clsact || tc qdisc add dev "$ifc" clsact
if ! tc filter add dev "$ifc" egress pref 100 handle 1 bpf da pinned "$root/prog_tc"; then
  echo "Gan TC that bai; khong gan XDP." >&2
  exit 1
fi
if ! ip link set dev "$ifc" xdpgeneric pinned "$root/prog"; then
  echo "Gan XDP that bai; go TC vua gan." >&2
  tc filter del dev "$ifc" egress pref 100 || true
  exit 1
fi
echo "=== XDP ==="
ip -d link show dev "$ifc" | grep -i -o "xdpgeneric.*\|prog/xdp.*" || true
echo "=== TC egress ==="
tc filter show dev "$ifc" egress

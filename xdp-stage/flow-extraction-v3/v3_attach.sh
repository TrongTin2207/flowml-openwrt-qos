#!/bin/sh
# Gan bo thu v3: XDP chieu len tren cong LAN, XDP chieu xuong tren cong WAN. Khong dung TC.
set -eu
[ "$#" -eq 3 ] || { echo "Usage: sh v3_attach.sh /sys/fs/bpf/flow_final_<ten> <cong LAN> <cong WAN>" >&2; exit 2; }
root=$1; lan=$2; wan=$3
[ -e "$root/prog" ] && [ -e "$root/prog_wan" ] || { echo "Thieu $root/prog hoac $root/prog_wan" >&2; exit 1; }
ip link set dev "$wan" xdpgeneric pinned "$root/prog_wan" || { echo "Gan XDP WAN that bai" >&2; exit 1; }
if ! ip link set dev "$lan" xdpgeneric pinned "$root/prog"; then
  echo "Gan XDP LAN that bai; go XDP WAN" >&2; ip link set dev "$wan" xdpgeneric off || true; exit 1
fi
echo "XDP $lan: $(ip link show dev $lan | grep -o 'prog/xdp id [0-9]*')"
echo "XDP $wan: $(ip link show dev $wan | grep -o 'prog/xdp id [0-9]*')"

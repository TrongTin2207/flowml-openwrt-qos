#!/bin/sh
# Go bo thu v3 khoi hai cong; them --remove-pins de xoa thu muc pin.
[ "$#" -ge 3 ] || { echo "Usage: sh v3_detach.sh /sys/fs/bpf/flow_final_<ten> <cong LAN> <cong WAN> [--remove-pins]" >&2; exit 2; }
root=$1
ip link set dev "$2" xdpgeneric off 2>/dev/null && echo "Da go XDP tren $2"
ip link set dev "$3" xdpgeneric off 2>/dev/null && echo "Da go XDP tren $3"
if [ "${4:-}" = "--remove-pins" ]; then
  case "$root" in /sys/fs/bpf/flow_final_*) rm -rf "$root" && echo "Da xoa $root";; esac
fi

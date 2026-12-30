#!/bin/sh
# Go ca hai chuong trinh khoi cong; them --remove-pins de xoa luon thu muc pin.
if [ "$#" -lt 2 ]; then echo "Usage: sh bidir_detach.sh /sys/fs/bpf/flow_final_<ten> <cong LAN> [--remove-pins]" >&2; exit 2; fi
root=$1
ifc=$2
tc filter del dev "$ifc" egress pref 100 2>/dev/null && echo "Da go TC egress tren $ifc"
if tc qdisc show dev "$ifc" | grep -q clsact && [ -z "$(tc filter show dev "$ifc" egress)" ] && [ -z "$(tc filter show dev "$ifc" ingress)" ]; then
  tc qdisc del dev "$ifc" clsact && echo "Da xoa qdisc clsact tren $ifc"
fi
ip link set dev "$ifc" xdpgeneric off 2>/dev/null && echo "Da go XDP tren $ifc"
if [ "${3:-}" = "--remove-pins" ]; then
  case "$root" in
    /sys/fs/bpf/flow_final_*) rm -rf "$root" && echo "Da xoa $root";;
    *) echo "Khong xoa: duong dan pin khong hop le" >&2;;
  esac
fi

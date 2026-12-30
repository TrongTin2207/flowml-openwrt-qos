#!/bin/sh
# Bo thu phan loai som v4 tren board.  Dung:
#   sh early.sh up      nap + gan XDP (LAN eth0.4, WAN eth0.1), dat ECM cho 96 goi, cau hinh bo thu
#   sh early.sh stats   in bo dem cua kernel
#   sh early.sh down    go XDP, xoa map early_*, tra ECM ve gia tri cu
# Doi cong / dai LAN: LAN=... WAN=... NET=... sh early.sh up
set -eu
DIR=$(cd "$(dirname "$0")" && pwd)
LAN=${LAN:-eth0.4}; WAN=${WAN:-eth0.1}; NET=${NET:-192.168.103.0/24}
ECM=/sys/kernel/debug/ecm/ecm_classifier_default/accel_delay_pkts
SAVE=/tmp/early_ecm_before
pindir() { for d in /sys/fs/bpf/tc/globals /sys/fs/bpf/xdp/globals; do [ -e "$d/early_config" ] && { echo "$d"; return 0; }; done; return 1; }
has_xdp() { ip -d link show dev "$1" | grep -q "prog/xdp"; }
case "${1:-}" in
up)
  if pindir >/dev/null; then echo "LOI: da co map early_* ($(pindir)). Chay 'sh early.sh down' truoc."; exit 1; fi
  for i in "$LAN" "$WAN"; do
    ip link show dev "$i" >/dev/null || { echo "LOI: khong co cong $i"; exit 1; }
    if has_xdp "$i"; then echo "LOI: $i dang co chuong trinh XDP khac, khong dung vao."; exit 1; fi
  done
  if [ -e "$ECM" ]; then cat "$ECM" > "$SAVE"; echo 96 > "$ECM"; echo "ECM: cho $(cat "$ECM") goi truoc khi tang toc (cu: $(cat "$SAVE"))"; fi
  ip link set dev "$LAN" xdpgeneric obj "$DIR/early_lan.o" sec xdp
  ip link set dev "$WAN" xdpgeneric obj "$DIR/early_wan.o" sec xdp
  P=$(pindir) || { echo "LOI: khong thay map da ghim"; exit 1; }
  "$DIR/early_agent" config --dir "$P" --lan "$NET" --cut 1
  echo "$LAN: $(ip -d link show dev "$LAN" | grep -o 'prog/xdp id [0-9]* name [a-z_]*')"
  echo "$WAN: $(ip -d link show dev "$WAN" | grep -o 'prog/xdp id [0-9]* name [a-z_]*')"
  echo "MAP: $P"
  ;;
stats)
  P=$(pindir) || { echo "Chua nap (khong co map early_*)"; exit 1; }
  "$DIR/early_agent" stats --dir "$P"
  ;;
down)
  for i in "$LAN" "$WAN"; do
    if ip -d link show dev "$i" 2>/dev/null | grep -q "name early_"; then ip link set dev "$i" xdpgeneric off; echo "go XDP khoi $i"; fi
  done
  for d in /sys/fs/bpf/tc/globals /sys/fs/bpf/xdp/globals; do rm -f "$d"/early_*; done
  if [ -e "$ECM" ] && [ -f "$SAVE" ]; then cat "$SAVE" > "$ECM"; rm -f "$SAVE"; echo "ECM tra ve $(cat "$ECM")"; fi
  echo "XONG: da go bo thu"
  ;;
*) echo "dung: sh early.sh up|stats|down"; exit 2;;
esac

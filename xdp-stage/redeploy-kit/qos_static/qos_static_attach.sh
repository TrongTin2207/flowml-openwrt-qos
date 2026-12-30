#!/bin/sh
# Kich ban B: HTB 5 lop + FQ-CoDel (giong qos_attach.sh) + BPF luat tinh theo cong (qos_static.o):
# UDP 8801-8810 -> 1:20, con lai 1:50. Cung co che skb->priority nhu QoS bang RF.
# Dung: sh qos_static_attach.sh <LAN> <WAN> <kbit xuong> <kbit len>
set -eu
[ "$#" -eq 4 ] || { echo "Usage: sh qos_static_attach.sh <LAN> <WAN> <kbit xuong> <kbit len>" >&2; exit 2; }
lan=$1; wan=$2; down=$3; up=$4; dir=$(cd "$(dirname "$0")" && pwd); root=/sys/fs/bpf/qos_static
[ ! -e "$root" ] || { echo "Da ton tai $root (chay qos_static_detach.sh truoc)" >&2; exit 1; }
mkdir -p "$root"
bpftool prog load "$dir/qos_static.o" "$root/prog" type classifier pinmaps "$root/maps" || { rm -rf "$root"; echo "LOAD FAIL" >&2; exit 1; }
echo "PASS loaded qos_static_egress: $root/prog"
htb() {
  tc qdisc replace dev "$1" root handle 1: htb default 50
  tc class replace dev "$1" parent 1: classid 1:1 htb rate "${2}kbit" ceil "${2}kbit" quantum 1514
  for s in "10 0 25" "20 1 30" "30 2 25" "40 3 10" "50 4 10"; do
    set -- "$1" "$2" $s
    tc class replace dev "$1" parent 1:1 classid "1:$3" htb rate "$(( $2 * $5 / 100 ))kbit" ceil "${2}kbit" prio "$4" quantum 1514
    tc qdisc replace dev "$1" parent "1:$3" handle "$3:" fq_codel
  done
}
htb "$lan" "$down"; htb "$wan" "$up"
for i in "$lan" "$wan"; do
  tc qdisc show dev "$i" | grep -q clsact || tc qdisc add dev "$i" clsact
  tc filter replace dev "$i" egress pref 50 handle 1 bpf da pinned "$root/prog"
  echo "=== $i: so lop"; tc class show dev "$i" | grep -cE 'class htb 1:(10|20|30|40|50) '
  echo "=== $i: bo loc egress"; tc filter show dev "$i" egress | grep -oE 'name [a-z_]+' || true
done
echo "Bo dem: bpftool map dump pinned $root/maps/static_stats  (0 xet, 1 khop luat, 2 khong phan tich duoc)"

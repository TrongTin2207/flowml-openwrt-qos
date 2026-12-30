#!/bin/sh
# Dung HTB + FQ-CoDel tren cong LAN (chieu xuong) va WAN (chieu len), roi gan 3 bo loc QoS.
# Lop: 1:10 Game | 1:20 Voice/RTVideo | 1:30 VStream | 1:40 File | 1:50 mac dinh (khong nhan)
# Bo loc pref 50 chay TRUOC bo loc thu window (pref 100) va luon tra TC_ACT_UNSPEC.
set -eu
if [ "$#" -ne 5 ]; then
  echo "Usage: sh qos_attach.sh /sys/fs/bpf/qos_<ten> <cong LAN> <cong WAN> <kbit chieu xuong> <kbit chieu len>" >&2
  echo "  vd:  sh qos_attach.sh /sys/fs/bpf/qos_lab3 eth0.1 eth0.4 5000 2000" >&2
  exit 2
fi
root=$1; lan=$2; wan=$3; down=$4; up=$5
for p in prog_lan_egress prog_lan_ingress prog_wan_egress; do [ -e "$root/$p" ] || { echo "Thieu $root/$p (chay qos_load.sh)" >&2; exit 1; }; done
htb_setup() {
  ifc=$1; rate=$2
  tc qdisc replace dev "$ifc" root handle 1: htb default 50
  tc class replace dev "$ifc" parent 1: classid 1:1 htb rate "${rate}kbit" ceil "${rate}kbit" quantum 1514
  for spec in "10 0 25" "20 1 30" "30 2 25" "40 3 10" "50 4 10"; do
    set -- $spec
    r=$(( rate * $3 / 100 ))
    tc class replace dev "$ifc" parent 1:1 classid "1:$1" htb rate "${r}kbit" ceil "${rate}kbit" prio "$2" quantum 1514
    tc qdisc replace dev "$ifc" parent "1:$1" handle "$1:" fq_codel
  done
}
clsact() { tc qdisc show dev "$1" | grep -q clsact || tc qdisc add dev "$1" clsact; }
htb_setup "$lan" "$down"
htb_setup "$wan" "$up"
clsact "$lan"; clsact "$wan"
tc filter replace dev "$lan" egress  pref 50 handle 1 bpf da pinned "$root/prog_lan_egress"
tc filter replace dev "$lan" ingress pref 50 handle 1 bpf da pinned "$root/prog_lan_ingress"
tc filter replace dev "$wan" egress  pref 50 handle 1 bpf da pinned "$root/prog_wan_egress"
for i in "$lan" "$wan"; do
  echo "=== $i: lop HTB ==="; tc class show dev "$i" | grep -E '1:(10|20|30|40|50) '
  echo "=== $i: bo loc ==="; tc filter show dev "$i" egress | grep -E 'name' || true
done
tc filter show dev "$lan" ingress | grep -E 'name' || true

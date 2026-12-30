#!/bin/sh
# Ghi bo dem ECM moi 5 s vao /tmp/ecm_<ten>.log. Ctrl+C de dung va in gia tri lon nhat.
# Chi doc 3 file cua ECM da dung an toan truoc day.
N=${1:?Usage: sh ecm_watch.sh <ten_cau_hinh>}
L=/tmp/ecm_$N.log; D=/sys/kernel/debug/ecm
: > "$L"
summary() {
  awk '{for(i=2;i<=NF;i++){split($i,a,"="); if(a[2]+0>m[a[1]]) m[a[1]]=a[2]+0}} END{printf "== %s: ppe toi da=%d  sfe toi da=%d  ket noi toi da=%d\n", n, m["ppe"], m["sfe"], m["conn"]}' n="$N" "$L"
  exit 0
}
trap summary INT
while :; do
  echo "$(date +%T) ppe=$(cat $D/ecm_ppe_ipv4/accelerated_count) sfe=$(cat $D/ecm_sfe_ipv4/accelerated_count) conn=$(cat $D/ecm_db/connection_count_simple)" | tee -a "$L"
  sleep 5
done

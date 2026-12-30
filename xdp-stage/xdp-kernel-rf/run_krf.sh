#!/bin/sh
# Bo thu v3 + Random Forest cua lab CHAY TRONG KERNEL (phan loai tai goi thu 64, khong qua userspace).
# Dung: sh /tmp/xdp_kit/flow_krf/run_krf.sh <vnpt3|vnpt2> <up|agent|stat|dump|clean>
#   up    : go het, nap XDP LAN + WAN (kem RF), nap model, cau hinh, gan, ECM 96
#   agent : nhu up, them rf_agent --dry-run doc CUNG cua so (doi chieu kernel voi userspace) -> /tmp/agent_krf.log
#   stat  : so flow da phan loai, phan bo lop, do tre, bo dem ECM
#   dump  : xuat ket qua kem 20 dac trung -> /tmp/krf_dump.csv
#   clean : go XDP hai cong, dung agent, xoa pin, tra nguong ECM ve gia tri truoc khi chay
# vnpt3 (router phat lai): LAN = eth0.1, WAN = eth0.4, client 192.168.1.0/24. Co xoa ket noi ECM khi up/clean.
# vnpt2 (gateway that)   : LAN = eth0.4, WAN = eth0.1, client 192.168.103.0/24. KHONG xoa ket noi ECM
#                          (dang chay luu luong that); chi doi nguong accel_delay_pkts.
set -u
B=${1:?Dung: run_krf.sh <vnpt3|vnpt2> <up|agent|stat|dump|clean>}
M=${2:?Dung: run_krf.sh <vnpt3|vnpt2> <up|agent|stat|dump|clean>}
case "$B" in
  vnpt3) LAN=eth0.1; WAN=eth0.4; CIDR=192.168.1.0/24; FLUSH=1 ;;
  vnpt2) LAN=eth0.4; WAN=eth0.1; CIDR=192.168.103.0/24; FLUSH=0 ;;
  *) echo "Board phai la vnpt3 hoac vnpt2" >&2; exit 2 ;;
esac
K=$(cd "$(dirname "$0")" && pwd)
export PATH=/tmp/flow_rc1/bin:$PATH
ROOT=/sys/fs/bpf/flow_final_krf
E=/sys/kernel/debug/ecm/ecm_classifier_default/accel_delay_pkts
SAVE=/tmp/krf_ecm_saved
A=/tmp/xdp_rf_agent_v4
TOOL=$K/rf_tool

ecm_flush() {
  [ "$FLUSH" = 1 ] || return 0
  echo 1 > /sys/kernel/debug/ecm/front_end_ipv4_stop 2>/dev/null
  [ -w /sys/kernel/debug/ecm/ecm_db/defunct_all ] && echo 1 > /sys/kernel/debug/ecm/ecm_db/defunct_all
  echo 0 > /sys/kernel/debug/ecm/front_end_ipv4_stop 2>/dev/null
}

do_clean() {
  killall rf_agent 2>/dev/null
  ip link set dev "$LAN" xdpgeneric off 2>/dev/null
  ip link set dev "$WAN" xdpgeneric off 2>/dev/null
  rm -rf "$ROOT"
  if [ -f "$SAVE" ]; then cat "$SAVE" > "$E"; rm -f "$SAVE"; fi
  ecm_flush
}

report() {
  echo "BOARD=$B  LAN=$LAN  WAN=$WAN  ecm=$(cat $E)  agent=$(pidof rf_agent || echo khong)"
  echo "XDP $LAN = $(ip link show dev $LAN | grep -o 'prog/xdp id [0-9]*' || echo khong)"
  echo "XDP $WAN = $(ip link show dev $WAN | grep -o 'prog/xdp id [0-9]*' || echo khong)"
}

case "$M" in
  clean)
    do_clean; report; exit 0 ;;
  stat)
    [ -e "$ROOT/maps/flow_class" ] || { echo "Chua chay (thieu $ROOT)"; exit 1; }
    report
    echo "flow da phan loai trong kernel: $($TOOL count $ROOT/maps)"
    $TOOL dump $ROOT/maps > /tmp/krf_stat.csv
    awk -F, 'NR>1 { n++; c[$7]++; if ($19 != 0) bad++ } END { printf "flow: %d  loi status: %d\n", n, bad+0; for (k in c) printf "  %-10s %d\n", k, c[k] }' /tmp/krf_stat.csv
    pct() {  # cot $1 cua krf_stat.csv: in p50 p95 max
      awk -F, -v c="$1" 'NR>1 { print $c }' /tmp/krf_stat.csv | sort -n | awk '{ v[NR]=$1 } END { if (!NR) exit; i=int(NR*0.95); if (i<1) i=1; printf "p50 %.1f  p95 %.1f  max %.1f", v[int((NR+1)/2)], v[i], v[NR] }'
    }
    echo "cho du 64 goi (us):           $(pct 17)"
    echo "phan loai trong kernel (us):  $(pct 18)"
    echo "ECM: PPE $(cat /sys/kernel/debug/ecm/ecm_ppe_ipv4/accelerated_count)  SFE $(cat /sys/kernel/debug/ecm/ecm_sfe_ipv4/accelerated_count)  ket noi $(cat /sys/kernel/debug/ecm/ecm_db/connection_count_simple | awk '{print $NF}')"
    [ -f /tmp/agent_krf.log ] && echo "agent (chay thu) da phan loai: $(grep -c '=>' /tmp/agent_krf.log)"
    exit 0 ;;
  dump)
    [ -e "$ROOT/maps/flow_class" ] || { echo "Chua chay (thieu $ROOT)"; exit 1; }
    $TOOL dump $ROOT/maps --features > /tmp/krf_dump.csv && echo "Da ghi /tmp/krf_dump.csv ($(($(wc -l < /tmp/krf_dump.csv) - 1)) flow)"
    exit 0 ;;
  up|agent) ;;
  *) echo "Che do khong hop le: $M" >&2; exit 2 ;;
esac

# ---- up / agent ----
[ -x "$TOOL" ] || { echo "LOI: thieu $TOOL (bien dich tren Pi bang build_krf_on_pi.sh)"; exit 1; }
do_clean
[ -f "$SAVE" ] || cat "$E" > "$SAVE"
sh /tmp/flow_rc1/load_pins.sh "$K/xdp_flow_window_krf.o" "$ROOT" >/dev/null || { echo "LOI nap XDP LAN"; do_clean; exit 1; }
set --
for m in flow_config flow_states flow_windows flow_init_scratch flow_window_scratch flow_stats flow_gc_requests flow_nat_index flow_nat_stats rf_nodes rf_meta rf_work_map flow_class; do
  [ -e "$ROOT/maps/$m" ] || { echo "LOI thieu map $m"; do_clean; exit 1; }
  set -- "$@" map name "$m" pinned "$ROOT/maps/$m"
done
if ! bpftool prog load "$K/xdp_flow_window_wan_krf.o" "$ROOT/prog_wan" type xdp "$@" 2>/tmp/krf_wan.log; then
  echo "LOI nap XDP WAN:"; tail -n 30 /tmp/krf_wan.log; do_clean; exit 1
fi
$TOOL load "$ROOT/maps" "$K/rf_v2_n64_t10_d20.rfk" || { do_clean; exit 1; }
configure_flow --map $ROOT/maps/flow_config --n 64 --length-mode ipv4 --exclude-dns 1 --idle-sec 10 --active-sec 600 \
  --gc-allow-partial-discard 1 --lan-cidr "$CIDR" >/dev/null || { echo "LOI configure_flow"; do_clean; exit 1; }
echo 96 > "$E"
ecm_flush
ip link set dev "$WAN" xdpgeneric pinned "$ROOT/prog_wan" || { echo "LOI gan XDP $WAN"; do_clean; exit 1; }
ip link set dev "$LAN" xdpgeneric pinned "$ROOT/prog" || { echo "LOI gan XDP $LAN"; do_clean; exit 1; }
if [ "$M" = agent ]; then
  sh -c 'trap "" HUP; exec "$0" --model "$1" --windows "$2" --dry-run --consume --first-only --watch --interval-ms 50 --l2-add 14' \
    "$A/rf_agent" "$A/rf_v2_n64_t10_d20.bin" "$ROOT/maps/flow_windows" </dev/null >/tmp/agent_krf.log 2>&1 &
  sleep 2
fi
report
echo "OK: phan loai trong kernel dang chay. Xem: sh $0 $B stat"

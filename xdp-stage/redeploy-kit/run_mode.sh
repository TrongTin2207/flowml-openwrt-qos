#!/bin/sh
# Dat board ve trang thai SACH cho mot lan do QoS, roi bat agent chay ngam.
# Dung: sh /tmp/run_mode.sh fq|rf|static
#   fq     : HTB 5 lop + FQ-CoDel, agent --dry-run (khong nhan)          (= S2b)
#   rf     : nhu fq + agent ghi nhan (model cu, nguong 0.7); lop 1:30 (VStream) = uu tien mac dinh (= S6)
#   static : HTB 5 lop + FQ-CoDel + BPF luat tinh UDP 8801-8810 -> 1:20, agent --dry-run   (= S4b)
# Moi lan: nap lai bo thu window (xoa trang thai flow) va QoS (xoa policy_map) de cac lan do doc lap.
MODE=$1
if [ "$MODE" = stat ]; then   # in bo dem sau mot luot do
  for i in eth0.1 eth0.4; do
    echo "== $i"; tc -s class show dev $i | grep -A1 'class htb 1:[1-5]0' | grep -oE 'class htb 1:[1-5]0|Sent [0-9]+ bytes [0-9]+ pkt' | awk 'NR%2 {printf "   %s  ", $0; next} 1'
    tot=$(tc -s class show dev $i | grep -A1 'class htb 1:[1-5]0' | grep -oE 'bytes [0-9]+ pkt' | awk '{s+=$2} END{print s+0}')
    [ "$tot" -gt 10000 ] && echo "   OK: $tot goi qua cac lop HTB" || echo "   LOI: chi $tot goi qua HTB -> luu luong khong di qua hang doi (tang toc phan cung?)"
  done
  exit 0
fi
case "$MODE" in fq|rf|static|off|obs) ;; *) echo "Usage: sh run_mode.sh fq|rf|static|off|obs|stat" >&2; exit 2;; esac
#   off : KHONG gi ca (khong XDP/TC/QoS/agent), ECM mac dinh (accel_delay_pkts 0)  -> moc so sanh hieu nang
#   obs : chi bo thu window XDP+TC + agent --dry-run, khong QoS, accel_delay_pkts 96
export PATH=/tmp/flow_rc1/bin:$PATH
BIN=/tmp/flow_rc1/bin; ROOT=/sys/fs/bpf/flow_final_lab3_bidir; QROOT=/sys/fs/bpf/qos_lab3; A=/tmp/xdp_rf_agent_v4
killall rf_agent 2>/dev/null; sleep 1
# Xoa cac ket noi da duoc ECM tang toc va conntrack tu luot truoc: neu khong, ket noi cu (cung 5-tuple) co the
# van di duong tang toc phan cung (PPE) bo qua hang doi HTB vua dung lai -> chieu len khong bi dinh hinh.
FL=""
# tam dung tang toc IPv4 (ECM huy cac ket noi dang tang toc), roi bat lai sau khi da xoa
echo 1 > /sys/kernel/debug/ecm/front_end_ipv4_stop 2>/dev/null && FL="$FL ecm_stop"
[ -w /sys/kernel/debug/ecm/ecm_db/defunct_all ] && echo 1 > /sys/kernel/debug/ecm/ecm_db/defunct_all && FL="$FL ecm_defunct_all"
command -v conntrack >/dev/null 2>&1 && conntrack -F >/dev/null 2>&1 && FL="$FL conntrack-F"
[ -z "$FL" ] && [ -w /proc/net/nf_conntrack ] && echo f > /proc/net/nf_conntrack 2>/dev/null && FL="$FL proc_flush"
echo "xoa ket noi cu:${FL:- KHONG xoa duoc (bao lai)}"; sleep 3
sh /tmp/qos_nat/qos_detach.sh "$QROOT" eth0.1 eth0.4 --remove-pins >/dev/null 2>&1
sh /tmp/qos_static/qos_static_detach.sh eth0.1 eth0.4 >/dev/null 2>&1
tc qdisc del dev eth0.1 root 2>/dev/null; tc qdisc del dev eth0.4 root 2>/dev/null
sh /tmp/flow_rc1/bidir_detach.sh "$ROOT" eth0.1 --remove-pins >/dev/null 2>&1
if [ "$MODE" = off ]; then
  echo 0 > /sys/kernel/debug/ecm/front_end_ipv4_stop
  echo 0 > /sys/kernel/debug/ecm/ecm_classifier_default/accel_delay_pkts
  echo "MODE=off  xdp=$(ip link show eth0.1 | grep -o 'prog/xdp id [0-9]*' || echo khong)  ecm=$(cat /sys/kernel/debug/ecm/ecm_classifier_default/accel_delay_pkts)  agent=$(pidof rf_agent || echo khong)"
  exit 0
fi
sh /tmp/flow_rc1/load_pins.sh /tmp/flow_rc1_v2/xdp_flow_window_v2.o "$ROOT" >/dev/null || { echo "LOI nap XDP"; exit 1; }
sh /tmp/flow_rc1/load_tc_pins.sh "$ROOT" /tmp/flow_rc1_v2/flow_window_tc.o >/dev/null || { echo "LOI nap TC"; exit 1; }
$BIN/configure_flow --map "$ROOT/maps/flow_config" --n 64 --length-mode ipv4 --exclude-dns 1 --idle-sec 10 --active-sec 600 --gc-allow-partial-discard 1 --lan-cidr 192.168.1.0/24 >/dev/null
sh /tmp/flow_rc1/bidir_attach.sh "$ROOT" eth0.1 >/dev/null
echo 0 > /sys/kernel/debug/ecm/front_end_ipv4_stop
echo 96 > /sys/kernel/debug/ecm/ecm_classifier_default/accel_delay_pkts
if [ "$MODE" = obs ]; then
  :
elif [ "$MODE" = static ]; then
  sh /tmp/qos_static/qos_static_attach.sh eth0.1 eth0.4 5000 2000 >/dev/null || { echo "LOI qos_static"; exit 1; }
else
  sh /tmp/qos_nat/qos_load.sh "$QROOT" /tmp/qos_nat >/dev/null || { echo "LOI qos_load"; exit 1; }
  sh /tmp/qos_nat/qos_attach.sh "$QROOT" eth0.1 eth0.4 5000 2000 >/dev/null
  tc class change dev eth0.1 parent 1:1 classid 1:30 htb rate 500kbit ceil 5000kbit prio 4 quantum 1514
  tc class change dev eth0.4 parent 1:1 classid 1:30 htb rate 200kbit ceil 2000kbit prio 4 quantum 1514
fi
LOG=/tmp/agent_$MODE.log
if [ "$MODE" = rf ]; then
  sh -c 'trap "" HUP; exec "$0" --model "$1" --windows "$2" --policy "$3" --min-proba 0.7 --ttl-sec 600 --consume --first-only --watch --interval-ms 50 --l2-add 14' \
    "$A/rf_agent" "$A/rf_v2_n64_t10_d20.bin" "$ROOT/maps/flow_windows" "$QROOT/maps/policy_map" </dev/null >"$LOG" 2>&1 &
else
  sh -c 'trap "" HUP; exec "$0" --model "$1" --windows "$2" --dry-run --consume --first-only --watch --interval-ms 50 --l2-add 14' \
    "$A/rf_agent" "$A/rf_v2_n64_t10_d20.bin" "$ROOT/maps/flow_windows" </dev/null >"$LOG" 2>&1 &
fi
sleep 2
echo "MODE=$MODE  xdp=$(ip link show eth0.1 | grep -o 'prog/xdp id [0-9]*')  ecm=$(cat /sys/kernel/debug/ecm/ecm_classifier_default/accel_delay_pkts)  agent=$(pidof rf_agent)"
echo "loc egress eth0.1: $(tc filter show dev eth0.1 egress | grep -oE 'name [a-z_]+' | tr '\n' ' ')"
echo "lop HTB eth0.1: $(tc class show dev eth0.1 | grep -cE 'class htb 1:[1-5]0 ')  $(head -1 $LOG)"
[ "$MODE" != obs ] && [ "$(tc class show dev eth0.1 | grep -cE 'class htb 1:[1-5]0 ')" -ne 5 ] && echo "LOI: thieu lop HTB"
[ -z "$(pidof rf_agent)" ] && echo "LOI: agent khong chay"
exit 0

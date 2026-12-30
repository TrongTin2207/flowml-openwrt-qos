#!/bin/sh
# Giai doan 2: dat board vao mot cau hinh de xem ECM chon PPE hay SFE.
#   c0    : khong gan gi (accel_delay_pkts 96)                         -> moc
#   c1    : chi XDP (xdpgeneric) tren eth0.1, accel_delay_pkts 96
#   c2    : XDP + TC egress tren eth0.1 (bo thu hai chieu) + agent --dry-run (= run_mode obs)
#   c3    : day du: bo thu + QoS (TC + sch_htb tren eth0.1, eth0.4) + agent ghi nhan (= run_mode rf)
#   clean : go het, accel_delay_pkts ve 0
# Moi lan doi cau hinh deu chay "run_mode.sh off" truoc: go het va xoa conntrack + ket noi ECM cu.
M=${1:?Usage: sh hook_test.sh c0|c1|c2|c3|clean}
ROOT=/sys/fs/bpf/flow_final_lab3_bidir
E=/sys/kernel/debug/ecm/ecm_classifier_default/accel_delay_pkts
export PATH=/tmp/flow_rc1/bin:$PATH
sh /tmp/run_mode.sh off >/dev/null
case $M in
  clean) ;;
  c0) echo 96 > $E ;;
  c1) sh /tmp/flow_rc1/load_pins.sh /tmp/flow_rc1_v2/xdp_flow_window_v2.o $ROOT >/dev/null || { echo "LOI nap XDP"; exit 1; }
      configure_flow --map $ROOT/maps/flow_config --n 64 --length-mode ipv4 --exclude-dns 1 --idle-sec 10 --active-sec 600 \
        --gc-allow-partial-discard 1 --lan-cidr 192.168.1.0/24 >/dev/null || { echo "LOI configure_flow"; exit 1; }
      ip link set dev eth0.1 xdpgeneric pinned $ROOT/prog || { echo "LOI gan XDP"; exit 1; }
      echo 96 > $E ;;
  c2) sh /tmp/run_mode.sh obs | grep -E '^MODE|LOI' ;;
  c3) sh /tmp/run_mode.sh rf | grep -E '^MODE|LOI' ;;
  *) echo "Usage: sh hook_test.sh c0|c1|c2|c3|clean"; exit 2 ;;
esac
echo "== CAU HINH $M"
echo "accel_delay_pkts = $(cat $E)"
echo "XDP eth0.1      = $(ip link show eth0.1 | grep -o 'prog/xdp id [0-9]*' || echo khong)"
for i in eth0.1 eth0.4; do
  echo "$i qdisc        = $(tc qdisc show dev $i | awk '{print $2}' | sort -u | tr '\n' ' ')"
  echo "$i loc TC       = vao:$(tc filter show dev $i ingress | grep -c 'bpf') ra:$(tc filter show dev $i egress | grep -c 'bpf')"
done
echo "agent           = $(pidof rf_agent || echo khong)"

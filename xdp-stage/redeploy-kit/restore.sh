#!/bin/sh
# Chay tren board: sh /root/xdp_kit/restore.sh
# Tao lien ket /tmp/... -> /root/xdp_kit/... dung dung duong dan run_mode.sh can.
# KHONG gan XDP/TC/QoS, KHONG doi ECM: chi chuan bi file. Chay lai sau moi lan board khoi dong.
K=/root/xdp_kit
cd "$K" || { echo "LOI: khong thay $K"; exit 1; }
if command -v sha256sum >/dev/null 2>&1 && [ -f SHA256SUMS ]; then
  sha256sum -c SHA256SUMS >/tmp/xdp_kit_check.log 2>&1 && echo "OK: file khop SHA256SUMS" || { echo "LOI: file sai, xem /tmp/xdp_kit_check.log"; exit 1; }
fi
for b in flow_rc1/bin/bpftool flow_rc1/bin/configure_flow xdp_rf_agent_v4/rf_agent; do
  [ -f "$b" ] || { echo "LOI: thieu $b"; exit 1; }; chmod +x "$b"
done
chmod +x flow_rc1/*.sh qos_nat/*.sh qos_static/*.sh run_mode.sh 2>/dev/null
for d in flow_rc1 flow_rc1_v2 qos_nat qos_static xdp_rf_agent_v4; do
  if [ -e /tmp/$d ] && [ ! -L /tmp/$d ]; then echo "LOI: /tmp/$d da ton tai va khong phai lien ket, khong ghi de"; exit 1; fi
  ln -sfn "$K/$d" /tmp/$d
done
ln -sf "$K/run_mode.sh" /tmp/run_mode.sh
/tmp/flow_rc1/bin/bpftool version >/dev/null 2>&1 && echo "OK: bpftool chay duoc" || echo "LOI: bpftool khong chay tren board"
echo "OK: lien ket xong. ECM accel_delay_pkts hien tai: $(cat /sys/kernel/debug/ecm/ecm_classifier_default/accel_delay_pkts)"
ls -l /tmp | grep -E 'flow_rc1|qos_|xdp_rf|run_mode'

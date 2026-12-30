Bo cai lai pipeline (giai doan 1) va script do PPE/SFE (giai doan 2).
Cay thu muc giong het /tmp cua lan trien khai truoc; restore.sh tao lien ket /tmp/... -> /root/xdp_kit/...
Can them tren Pi truoc khi chep len board:
  flow_rc1/bin/bpftool, flow_rc1/bin/configure_flow  (ban aarch64 tinh da dung truoc day)
  xdp_rf_agent_v4/rf_agent                            (build_on_pi.sh bien dich)
Nguon: flow_rc1 (RC1 + bidir), flow_rc1_v2 (bo thu v2), qos_nat (QoS NAT v2), qos_static, xdp_rf_agent_v4, run_mode.sh v3.1.

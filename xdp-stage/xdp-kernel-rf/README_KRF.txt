flow_krf: bo thu v3 + Random Forest cua lab (rf_v2_n64_t10_d20) chay TRONG KERNEL
=================================================================================
- Phan loai ngay trong chuong trinh XDP khi flow du 64 goi; ket qua ghi vao map flow_class.
- Khong can userspace tren duong phan loai. rf_agent chi chay (che do 'agent') de doi chieu.
- Dac trung so nguyen; da kiem offline: trung nhan 99,998% voi rf_agent tren 358.042 cua so;
  chuong trinh eBPF trung tung bit ban mo phong tren 20.458 cua so (BPF_PROG_TEST_RUN).

Tep:
  xdp_flow_window_krf.o / xdp_flow_window_wan_krf.o  XDP cong LAN / cong WAN (dung chung map)
  rf_v2_n64_t10_d20.rfk    model lab doi sang dang kernel (nguong so nguyen, xac suat x 2^30)
  rf_tool                  nap model, xuat ket qua (bien dich tren Pi: bash build_krf_on_pi.sh)
  run_krf.sh               <vnpt3|vnpt2> <up|agent|stat|dump|clean>
  compare_krf.py           doi chieu nhan kernel voi rf_agent tren cung cua so
  src/                     ma nguon (rf_kern.h, flow_window_krf_kern.c, rf_tool.c, emul.py, rf_export.py)

Can co tren board truoc: /tmp/flow_rc1 (bpftool, configure_flow, load_pins.sh) va /tmp/xdp_rf_agent_v4
(chay restore.sh cua kit cu nhu moi lan board khoi dong lai).

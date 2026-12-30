Bo thu phan loai som v4 (XDP LAN + WAN, ring buffer, agent RF 8/16/32/64)
- early_lan.o / early_wan.o : chuong trinh eBPF (nap bang `ip link ... xdpgeneric obj`, map ghim o /sys/fs/bpf/tc/globals)
- early.sh                  : up | stats | down tren board
- src/                      : ma nguon agent; build_agent_on_pi.sh build ban tinh aarch64 va kiem tra golden
- models/                   : 4 RF (50 cay, sau 15) + bo kiem tra golden (641 su kien, xac suat sklearn)
Agent: ./early_agent run --dir <MAP> --models models --theta 0.9 --stop 0 --log F.csv --dump F.bin --duration 60

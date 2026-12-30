#!/bin/sh
# In tong bo dem cua bang noi WAN -> LAN (cong qua cac CPU) va so muc dang co.
R=${1:-/sys/fs/bpf/flow_final_lab3_bidir}
export PATH=/tmp/flow_rc1/bin:$PATH
bpftool map dump pinned $R/maps/flow_nat_stats | awk '/index_written/{w+=$2} /wan_hit/{h+=$2} /wan_miss/{m+=$2} END{printf "index_written=%d  wan_hit=%d  wan_miss=%d\n", w, h, m}'
echo "flow_nat_index: $(bpftool map dump pinned $R/maps/flow_nat_index 2>/dev/null | grep -cE '"key"|^key') muc"

#!/usr/bin/env bash
# Isolated kernel end-to-end for v1.6 live GC request/drain.
# XDP remains LOADED during GC; requests are consumed by prog run packets.
# No network interface is attached, and no existing pins are modified.
set -euo pipefail
cd "$(dirname "$0")/.."
for cmd in clang bpftool python3; do command -v "$cmd" >/dev/null || { echo "MISSING $cmd" >&2; exit 1; }; done
for bin in configure_flow flow_status flow_gc_live flow_capacity; do
  [[ -x "build/$bin" ]] || { echo "Run make -B host test first" >&2; exit 1; }
done
mkdir -p build
name="flowlive16_$$"
root=/sys/fs/bpf
prog="$root/${name}_prog"
maps="$root/${name}_maps"
obj="build/${name}.o"
log="build/${name}_results.txt"
packets="build/${name}_packets"
cleanup() {
  sudo rm -f "$prog" || true
  if sudo test -d "$maps"; then
    sudo find "$maps" -mindepth 1 -maxdepth 1 -type f -delete || true
    sudo rmdir "$maps" || true
  fi
}
trap cleanup EXIT
# The actual production BPF source; only reduce capacity for this test.
clang -O2 -g -target bpfel -D__TARGET_ARCH_arm64 -DFLOW_MAP_CAPACITY=4 \
    -DFLOW_GC_QUEUE_CAPACITY=8 \
    -I/usr/include/aarch64-linux-gnu -Iinclude \
    -c src/xdp_flow_window_kern.c -o "$obj"
python3 - "$packets" <<'PY'
from pathlib import Path
import sys, ipaddress, struct
p=Path(sys.argv[1]); p.mkdir(parents=True,exist_ok=True)
src=ipaddress.IPv4Address('192.168.1.10').packed
dst=ipaddress.IPv4Address('8.8.8.8').packed
for i in range(10):
    eth=bytes.fromhex('00112233445566778899aabb0800')
    ip=struct.pack('!BBHHHBBH4s4s',0x45,0,28,i,0,64,17,0,src,dst)
    udp=struct.pack('!HHHH',41000+i,443,8,0)
    (p/f'flow_{i:02d}.bin').write_bytes((eth+ip+udp).ljust(60,b'\0'))
# An L2-only heartbeat can service a queued request and never create a flow.
(p/'tick.bin').write_bytes(bytes.fromhex('00112233445566778899aabb88cc').ljust(60,b'\0'))
PY
sudo mkdir "$maps"
# Save verifier diagnostics for reproducibility if load fails.
if ! sudo bpftool -d prog load "$obj" "$prog" type xdp pinmaps "$maps" \
       2>"build/${name}_verifier.log"; then
  echo "FAIL BPF load; inspect build/${name}_verifier.log" >&2
  tail -n 70 "build/${name}_verifier.log" >&2
  exit 1
fi
sudo ./build/configure_flow --map "$maps/flow_config" --n 8 --length-mode ipv4 \
    --exclude-dns 1 --idle-sec 1 --active-sec 0 --gc-allow-partial-discard 0 | tee "$log"
feed() {
  sudo bpftool prog run pinned "$prog" data_in "$1" data_out "build/${name}_last.bin" >/dev/null
}
for i in 00 01 02 03 04; do feed "$packets/flow_${i}.bin"; done
sudo ./build/flow_capacity --map "$maps/flow_states" | tee -a "$log"
sudo ./build/flow_status --map "$maps/flow_stats" | tee -a "$log"
sleep 2
# Under default policy, incomplete windows CANNOT be silently discarded.
sudo ./build/flow_gc_live --states "$maps/flow_states" --queue "$maps/flow_gc_requests" \
  --config "$maps/flow_config" --enqueue | tee -a "$log"
# Opt in to explicit partial discard for this small capacity fixture.
sudo ./build/configure_flow --map "$maps/flow_config" --n 8 --length-mode ipv4 \
    --exclude-dns 1 --idle-sec 1 --active-sec 0 --gc-allow-partial-discard 1 | tee -a "$log"
sudo ./build/flow_gc_live --states "$maps/flow_states" --queue "$maps/flow_gc_requests" \
  --config "$maps/flow_config" --enqueue | tee -a "$log"
for _ in 1 2 3 4; do feed "$packets/tick.bin"; done
sudo ./build/flow_capacity --map "$maps/flow_states" | tee -a "$log"
sudo ./build/flow_status --map "$maps/flow_stats" | tee -a "$log"
for i in 05 06 07 08; do feed "$packets/flow_${i}.bin"; done
sudo ./build/flow_capacity --map "$maps/flow_states" | tee -a "$log"
sleep 2
# Queue a SINGLE stale key, then feed that same flow immediately.
# Kernel must refresh flow first, then recheck and REFUSE deletion.
sudo ./build/flow_gc_live --states "$maps/flow_states" --queue "$maps/flow_gc_requests" \
  --config "$maps/flow_config" --enqueue --match-port 41005 | tee -a "$log"
feed "$packets/flow_05.bin"
sudo ./build/flow_capacity --map "$maps/flow_states" | tee -a "$log"
sudo ./build/flow_status --map "$maps/flow_stats" | tee -a "$log"
python3 - "$log" <<'PY'
from pathlib import Path
import sys
lines=Path(sys.argv[1]).read_text().splitlines()
states=[]; metrics={}; summary=[]
for s in lines:
    if s.startswith('scanned='): summary.append(s)
    if '=' in s and ' ' not in s:
        k,v=s.split('=',1)
        try: metrics[k]=int(v)
        except ValueError: continue
        if k=='flows_active':states.append(int(v))
assert states==[4,0,4,4], states
assert len(summary)==3, summary
assert 'queued=0' in summary[0] and 'protected_partial=4' in summary[0],summary
assert 'queued=4' in summary[1],summary
assert 'queued=1' in summary[2],summary
assert metrics['gc_deleted']==4 and metrics['gc_not_expired']==1,metrics
assert metrics['gc_requests_processed']==5 and metrics['gc_delete_errors']==0,metrics
assert metrics['gc_partial_flows_discarded']==4 and metrics['gc_partial_packets_discarded']==4,metrics
assert metrics['flow_map_failures']==1 and metrics['flows_created']==8,metrics
assert metrics['gc_packet_bypassed']==0, metrics
print('PASS Pi v1.6: protected partial -> kernel reclaimed stale -> capacity recovered -> fresh flow retained')
PY
printf 'Evidence: %s ; build/%s_verifier.log\n' "$log" "$name"

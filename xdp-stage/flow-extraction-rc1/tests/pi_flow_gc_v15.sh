#!/usr/bin/env bash
# Deterministic isolated flow-map saturation and maintenance cleanup.
# Program is NEVER attached. Only this script's pinned objects are removed.
set -euo pipefail
cd "$(dirname "$0")/.."
command -v clang >/dev/null
command -v bpftool >/dev/null
for binary in build/flow_capacity build/flow_gc build/flow_status; do
    [[ -x "$binary" ]] || { echo "Run make host first: missing $binary" >&2; exit 1; }
done
mkdir -p build
name="flowgc15_${$}"
root=/sys/fs/bpf
prog="$root/${name}_prog"
maps="$root/${name}_maps"
obj="build/${name}.o"
log="build/${name}_results.txt"
cleanup() {
    sudo rm -f "$prog" || true
    if sudo test -d "$maps"; then
        sudo find "$maps" -mindepth 1 -maxdepth 1 -type f -delete || true
        sudo rmdir "$maps" || true
    fi
}
trap cleanup EXIT
# Production XDP source, but isolated test flow_states capacity=16.
clang -O2 -g -target bpfel -D__TARGET_ARCH_arm64 -DFLOW_MAP_CAPACITY=16 \
    -I/usr/include/aarch64-linux-gnu -Iinclude -c src/xdp_flow_window_kern.c -o "$obj"
python3 - <<'PY'
from pathlib import Path
import ipaddress,struct
p=Path('build/probe_packets_gc');p.mkdir(parents=True,exist_ok=True)
src=ipaddress.IPv4Address('192.168.1.10').packed
dst=ipaddress.IPv4Address('8.8.8.8').packed
for i in range(24):
    eth=bytes.fromhex('00112233445566778899aabb0800')
    ip=struct.pack('!BBHHHBBH4s4s',0x45,0,28,i,0,64,17,0,src,dst)
    udp=struct.pack('!HHHH',41000+i,443,8,0)
    (p/f'packet_{i:02d}.bin').write_bytes((eth+ip+udp).ljust(60,b'\0'))
PY
sudo mkdir "$maps"
sudo bpftool prog load "$obj" "$prog" type xdp pinmaps "$maps"
sudo ./build/configure_flow --map "$maps/flow_config" --n 8 --length-mode ipv4 \
    --exclude-dns 1 --idle-sec 1 --active-sec 0
for i in $(seq -w 0 19); do
    sudo bpftool prog run pinned "$prog" data_in "build/probe_packets_gc/packet_${i}.bin" \
        data_out build/probe_gc_last.bin >/dev/null
done
sudo ./build/flow_capacity --map "$maps/flow_states" | tee "$log"
sudo ./build/flow_status --map "$maps/flow_stats" | tee -a "$log"
python3 - "$log" <<'PY'
import sys
v={}
for line in open(sys.argv[1]):
    if '=' in line:
        k,n=line.strip().split('=',1)
        try:v[k]=int(n)
        except ValueError: pass
assert v['flows_active']==16 and v['flow_capacity']==16 and v['pressure_warning']==1,v
assert v['flows_created']==16 and v['flow_map_failures']==4,v
print('PASS 16/16 flow-state capacity, 4 new flows rejected with counters')
PY
# No attached XDP or background prog-run calls: maintenance quiescent phase.
# Sleep past idle threshold. Dry run MUST NOT delete.
sleep 2
sudo ./build/flow_gc --map "$maps/flow_states" --idle-sec 1 \
    2>&1 | tee -a "$log"
sudo ./build/flow_capacity --map "$maps/flow_states" | tee -a "$log"
# An explicit deletion WITHOUT consent for partial packet windows must refuse.
if sudo ./build/flow_gc --map "$maps/flow_states" --idle-sec 1 \
    --delete --detached-confirmed >> "$log" 2>&1;then
    echo 'FAIL unsafe cleanup accepted incomplete windows' >&2;exit 1
fi
sudo ./build/flow_capacity --map "$maps/flow_states" | tee -a "$log"
# In this fixture, flow<N is deliberately discarded, matching offline policy.
sudo ./build/flow_gc --map "$maps/flow_states" --idle-sec 1 \
    --delete --detached-confirmed --allow-partial-discard 2>&1 | tee -a "$log"
sudo ./build/flow_capacity --map "$maps/flow_states" | tee -a "$log"
# New flow keys still accepted after cleanup; previous failures persist as history.
for i in $(seq -w 20 23); do
    sudo bpftool prog run pinned "$prog" data_in "build/probe_packets_gc/packet_${i}.bin" \
        data_out build/probe_gc_last.bin >/dev/null
done
sudo ./build/flow_capacity --map "$maps/flow_states" | tee -a "$log"
sudo ./build/flow_status --map "$maps/flow_stats" | tee -a "$log"
python3 - "$log" <<'PY'
import sys
from pathlib import Path
lines=Path(sys.argv[1]).read_text().splitlines()
values={}
occup=[]
for line in lines:
    if '=' in line and ' ' not in line:
        k,v=line.split('=',1)
        try:values[k]=int(v)
        except ValueError:pass
        if k=='flows_active':occup.append(int(v))
assert occup==[16,16,16,0,4],occup
assert values['seen']==24 and values['flows_created']==20 and values['flow_map_failures']==4,values
assert any('stale=16 removed=0 mode=DRY_RUN' in s for s in lines),lines
assert any('stale=16 removed=16 mode=DETACHED_ONLY_DELETE' in s and 'partial_flows=16 partial_packets=16' in s for s in lines),lines
print('PASS Pi v1.5: full -> dry-run -> detached stale cleanup -> 4 new flows')
PY
printf 'Evidence: %s\n' "$log"

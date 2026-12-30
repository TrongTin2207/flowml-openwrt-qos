#!/usr/bin/env bash
# Raspberry Pi: 4-slot BPF pending map, overflow, drain, then recover.
# No network attach. Retains CSV and metric logs; removes ONLY test pins.
set -euo pipefail
cd "$(dirname "$0")/.."
command -v bpftool >/dev/null || { echo "bpftool required" >&2; exit 1; }
command -v clang >/dev/null || { echo "clang required" >&2; exit 1; }
[[ -x build/export_windows && -x build/queue_status && -x build/flow_status ]] || {
    echo 'Run make host first' >&2;exit 1;
}
name="flowpress14_${$}"
root="/sys/fs/bpf"
prog="$root/${name}_prog"
maps="$root/${name}_maps"
output="build/${name}.csv"
stress_obj="build/${name}.o"
cleanup() {
    sudo rm -f "$prog" || true
    if sudo test -d "$maps";then
        sudo find "$maps" -mindepth 1 -maxdepth 1 -type f -delete || true
        sudo rmdir "$maps" || true
    fi
}
trap cleanup EXIT
mkdir -p build
# Use the same XDP code, changing ONLY capacity in this isolated test object.
clang -O2 -g -target bpfel -D__TARGET_ARCH_arm64 -DFLOW_PENDING_CAPACITY=4 \
    -I/usr/include/aarch64-linux-gnu -Iinclude -c src/xdp_flow_window_kern.c -o "$stress_obj"
python3 - <<'PY'
import ipaddress,struct
from pathlib import Path
p=Path('build/probe_packets_backpressure');p.mkdir(parents=True,exist_ok=True)
a=('192.168.1.10',50000);b=('8.8.8.8',443)
for i in range(48):
    src,dst=(a,b) if i%2==0 else (b,a)
    eth=bytes.fromhex('00112233445566778899aabb0800')
    ip=struct.pack('!BBHHHBBH4s4s',0x45,0,28,i,0,64,17,0,
        ipaddress.IPv4Address(src[0]).packed,ipaddress.IPv4Address(dst[0]).packed)
    udp=struct.pack('!HHHH',src[1],dst[1],8,0)
    (p/f'packet_{i:02d}.bin').write_bytes((eth+ip+udp).ljust(60,b'\0'))
PY
sudo mkdir "$maps"
sudo bpftool prog load "$stress_obj" "$prog" type xdp pinmaps "$maps"
sudo ./build/configure_flow --map "$maps/flow_config" --n 8 --length-mode ipv4 \
     --exclude-dns 1 --idle-sec 0 --active-sec 0
for i in $(seq -w 0 39);do
    sudo bpftool prog run pinned "$prog" \
      data_in "build/probe_packets_backpressure/packet_${i}.bin" \
      data_out build/probe_last.bin >/dev/null
done
sudo ./build/queue_status --map "$maps/flow_windows" \
    | tee "build/${name}_pressure_full.txt"
sudo ./build/flow_status --map "$maps/flow_stats" \
    | tee "build/${name}_before.txt"
python3 - "build/${name}_pressure_full.txt" "build/${name}_before.txt" <<'PY'
import sys

def read(path):
    d={}
    for line in open(path):
        if '=' in line:
            k,v=line.strip().split('=',1)
            try:d[k]=int(v)
            except ValueError:pass
    return d
q=read(sys.argv[1]);m=read(sys.argv[2]);
assert q['capacity']==4 and q['pending']==4 and q['pressure_warning']==1,(q,m)
assert m['seen']==40 and m['windows_ready']==4 and m['windows_lost']==1,(q,m)
print('PASS full 4-slot pending queue; fifth window dropped and counted')
PY
# Nonregular destination must fail before taking anything from the map.
if sudo ./build/export_windows --map "$maps/flow_windows" --out /dev/full \
  --n 8 --run-id "$name" --once >/dev/null 2>&1;then
    echo 'FAIL nonregular output was accepted' >&2;exit 1
fi
sudo ./build/queue_status --map "$maps/flow_windows" \
    | tee "build/${name}_pressure_after_reject.txt"
grep -qx 'pending=4' "build/${name}_pressure_after_reject.txt"
sudo ./build/export_windows --map "$maps/flow_windows" --out "$output" \
  --n 8 --run-id "$name" --once
sudo ./build/queue_status --map "$maps/flow_windows" \
    | tee "build/${name}_pressure_drained.txt"
grep -qx 'pending=0' "build/${name}_pressure_drained.txt"
for i in $(seq -w 40 47);do
    sudo bpftool prog run pinned "$prog" \
      data_in "build/probe_packets_backpressure/packet_${i}.bin" \
      data_out build/probe_last.bin >/dev/null
done
# Reuse SAME CSV to confirm append without second header.
sudo ./build/export_windows --map "$maps/flow_windows" --out "$output" \
  --n 8 --run-id "$name" --once
sudo ./build/queue_status --map "$maps/flow_windows" \
    | tee "build/${name}_pressure_final.txt"
sudo ./build/flow_status --map "$maps/flow_stats" \
    | tee "build/${name}_after.txt"
python3 - "$output" "build/${name}_after.txt" <<'PY'
import csv,sys
with open(sys.argv[1],newline='') as f:
    r=list(csv.DictReader(f))
assert len(r)==5,len(r)
assert [int(row['subflow_idx']) for row in r]==[0,1,2,3,5],r
assert len({row['flow_id'] for row in r})==1,r
m={}
for line in open(sys.argv[2]):
    if '=' in line:
        k,v=line.strip().split('=',1)
        try:m[k]=int(v)
        except ValueError:pass
assert (m['seen'],m['windows_ready'],m['windows_lost'])==(48,5,1),m
print('PASS Pi pressure+recovery: map full -> counted loss; durable drain -> new window; CSV append/order')
PY
printf 'Evidence: %s; %s_before.txt; %s_after.txt\n' "$output" "build/${name}" "build/${name}"

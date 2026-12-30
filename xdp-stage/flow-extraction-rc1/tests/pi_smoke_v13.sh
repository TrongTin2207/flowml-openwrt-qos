#!/usr/bin/env bash
# Run real Pi verifier/map/window/exporter without attaching to any network interface.
# --timeout: insert 2s delay between two 8-packet windows to force idle rollover.
set -euo pipefail
cd "$(dirname "$0")/.."
mode="${1:-normal}"
if [[ "$mode" != "normal" && "$mode" != "--timeout" ]]; then echo "usage: $0 [--timeout]" >&2; exit 2; fi
command -v bpftool >/dev/null || { echo "bpftool missing" >&2; exit 1; }
[[ -f build/xdp_flow_window_kern.o ]] || { echo "Run make bpf first" >&2; exit 1; }
[[ -x build/export_windows ]] || { echo "Run make host first" >&2; exit 1; }
name="flowwin13_${$}"
root="/sys/fs/bpf"
prog="$root/${name}_prog"
maps="$root/${name}_maps"
result="build/${name}.csv"
mkdir -p build/probe_packets
cleanup(){
  sudo rm -f "$prog" || true
  if sudo test -d "$maps"; then
    sudo find "$maps" -mindepth 1 -maxdepth 1 -type f -delete || true
    sudo rmdir "$maps" || true
  fi
}
trap cleanup EXIT
python3 - <<'PACKETPY'
import ipaddress,struct
from pathlib import Path
p=Path('build/probe_packets');p.mkdir(parents=True,exist_ok=True)
a=('192.168.1.10',50000);b=('8.8.8.8',443)
for i in range(16):
    src,dst=(a,b) if i%2==0 else (b,a)
    eth=bytes.fromhex('00112233445566778899aabb0800')
    ip=struct.pack('!BBHHHBBH4s4s',0x45,0,28,i,0,64,17,0,
       ipaddress.IPv4Address(src[0]).packed,ipaddress.IPv4Address(dst[0]).packed)
    udp=struct.pack('!HHHH',src[1],dst[1],8,0)
    (p/f'packet_{i:02d}.bin').write_bytes((eth+ip+udp).ljust(60,b'\0'))
PACKETPY
sudo mkdir "$maps"
sudo bpftool prog load build/xdp_flow_window_kern.o "$prog" type xdp pinmaps "$maps"
idle=120
if [[ "$mode" == "--timeout" ]]; then idle=1; fi
sudo ./build/configure_flow --map "$maps/flow_config" --n 8 --length-mode ipv4 --exclude-dns 1 --idle-sec "$idle" --active-sec 600
for i in $(seq -w 0 15); do
  if [[ "$mode" == "--timeout" && "$i" == 08 ]]; then sleep 2; fi
  sudo bpftool prog run pinned "$prog" data_in "build/probe_packets/packet_${i}.bin" data_out build/probe_last.bin >/dev/null
done
sudo ./build/export_windows --map "$maps/flow_windows" --out "$result" --n 8 --run-id "$name" --once
sudo ./build/flow_status --map "$maps/flow_stats" | tee "build/${name}_stats.txt"
sudo bpftool map dump pinned "$maps/flow_stats" > "build/${name}_stats_raw.txt"
echo "Raw per-CPU map dump: build/${name}_stats_raw.txt"
python3 - "build/${name}_stats.txt" "$mode" <<'METRICPY'
import sys
pairs={}
with open(sys.argv[1]) as f:
    for line in f:
        if '=' in line:
            k,v=line.strip().split('=',1)
            pairs[k]=int(v)
required = {'seen':16,'parsed':16,'windows_ready':2,'windows_lost':0}
problems = [f'{k}={pairs.get(k)} expected {v}' for k,v in required.items() if pairs.get(k)!=v]
if sys.argv[2]=='--timeout' and pairs.get('flow_rollovers')!=1:
    problems.append(f"flow_rollovers={pairs.get('flow_rollovers')} expected 1")
if problems:
    print('FAIL flow_stats counters:', '; '.join(problems),file=sys.stderr)
    print('Inspect raw map dump saved next to stats', file=sys.stderr)
    sys.exit(1)
print('PASS flow_stats matches packet and window counts')
METRICPY
python3 - "$result" "$mode" <<'CHECKPY'
import csv,sys
with open(sys.argv[1],newline='') as f: r=list(csv.DictReader(f))
assert len(r)==2,len(r)
assert all(all(int(q[f'len_{i}'])==28 for i in range(1,9)) for q in r)
assert all(all(int(q[f'dir_{i}'])==(i%2) for i in range(1,9)) for q in r)
assert all(q['iat_1']=='0.000000' for q in r)
assert all(q['num_packets']=='' for q in r)
if sys.argv[2]=='--timeout':
    assert len({q['flow_id'] for q in r})==2,r
    assert [int(q['subflow_idx']) for q in r]==[0,0],r
else:
    assert len({q['flow_id'] for q in r})==1,r
    assert [int(q['subflow_idx']) for q in r]==[0,1],r
print('PASS Pi end-to-end',sys.argv[2],': 2 windows, correct directions, generation/index and IAT reset')
CHECKPY
printf 'CSV: %s\n' "$result"

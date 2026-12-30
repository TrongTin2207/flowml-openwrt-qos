#!/usr/bin/env bash
# Isolated veth traffic + live GC + exporter concurrency probe.
# Never touches SSH/Tailscale devices. Root is used only for veth/maps/BPF.
set -euo pipefail
cd "$(dirname "$0")/.."
for bin in ip bpftool clang python3; do
  command -v "$bin" >/dev/null || { echo "FAIL missing $bin" >&2; exit 1; }
done
for binary in configure_flow export_windows flow_status flow_gc_live flow_capacity queue_status; do
  [[ -x "build/$binary" ]] || { echo "FAIL missing build/$binary (make -B host test)" >&2; exit 1; }
done
sudo -v
name="finalcon_${$}"
left="fx${$}a";right="fx${$}b"
root=/sys/fs/bpf
prog="$root/${name}_prog"
maps="$root/${name}_maps"
work="build/$name"
mkdir -p "$work"
producer_pid='';exporter_pid='';gc_pid=''
cleanup() {
  set +e
  [[ -n "$producer_pid" ]] && kill "$producer_pid" 2>/dev/null
  [[ -n "$gc_pid" ]] && kill "$gc_pid" 2>/dev/null
  [[ -n "$exporter_pid" ]] && kill -TERM "$exporter_pid" 2>/dev/null
  [[ -n "$producer_pid" ]] && wait "$producer_pid" 2>/dev/null
  [[ -n "$gc_pid" ]] && wait "$gc_pid" 2>/dev/null
  [[ -n "$exporter_pid" ]] && wait "$exporter_pid" 2>/dev/null
  sudo ip link set dev "$right" xdpgeneric off 2>/dev/null
  sudo ip link del "$left" 2>/dev/null
  sudo rm -f "$prog" 2>/dev/null
  if sudo test -d "$maps"; then
    sudo find "$maps" -mindepth 1 -maxdepth 1 -type f -delete 2>/dev/null
    sudo rmdir "$maps" 2>/dev/null
  fi
}
trap cleanup EXIT
clang -O2 -g -target bpfel -D__TARGET_ARCH_arm64 \
  -DFLOW_MAP_CAPACITY=512 -DFLOW_PENDING_CAPACITY=128 \
  -DFLOW_GC_QUEUE_CAPACITY=128 \
  -I/usr/include/aarch64-linux-gnu -Iinclude \
  -c src/xdp_flow_window_kern.c -o "$work/xdp.o"
sudo mkdir "$maps"
if ! sudo bpftool -d prog load "$work/xdp.o" "$prog" type xdp pinmaps "$maps" \
    2>"$work/verifier.log"; then
  echo "FAIL BPF load; inspect $work/verifier.log" >&2
  exit 1
fi
sudo ./build/configure_flow --map "$maps/flow_config" --n 8 --length-mode ipv4 \
  --exclude-dns 1 --idle-sec 1 --active-sec 600 \
  --gc-allow-partial-discard 1 --lan-cidr 192.168.180.0/24 | tee "$work/config.txt"
# All interface names are generated for this test and not connected to any real NIC.
sudo ip link add "$left" type veth peer name "$right"
sudo ip link set dev "$left" up
sudo ip link set dev "$right" up
if ! sudo ip link set dev "$right" xdpgeneric pinned "$prog" 2>"$work/attach_error.txt"; then
  echo "FAIL: veth xdpgeneric attach not supported; inspect $work/attach_error.txt" >&2
  exit 1
fi
# Start exporter, enqueuer, and multiple AF_PACKET senders concurrently.
sudo ./build/export_windows --map "$maps/flow_windows" \
  --out "$work/raw.csv" --n 8 --run-id "$name" --interval-ms 50 \
  >"$work/exporter.log" 2>&1 & exporter_pid=$!
sudo ./build/flow_gc_live --states "$maps/flow_states" --queue "$maps/flow_gc_requests" \
  --config "$maps/flow_config" --enqueue --max-requests 32 \
  >"$work/gc_initial.log" 2>&1 || true
(sleep 1; while :; do
  sudo ./build/flow_gc_live --states "$maps/flow_states" --queue "$maps/flow_gc_requests" \
    --config "$maps/flow_config" --enqueue --max-requests 32 || exit 1
  sleep 1
done) >"$work/gc_loop.log" 2>&1 & gc_pid=$!
sudo python3 - "$left" <<'PY'
import multiprocessing as mp, os, socket, struct, sys, time
iface=sys.argv[1]
cpus=sorted(os.sched_getaffinity(0))
def pump(worker):
    if cpus:
        try:os.sched_setaffinity(0,{cpus[worker%len(cpus)]})
        except OSError:pass
    sock=socket.socket(socket.AF_PACKET,socket.SOCK_RAW,socket.htons(3))
    sock.bind((iface,0))
    dst=b'\x08\x08\x08\x08'
    src=b'\xc0\xa8\xb4'+bytes([10+worker])
    eth=bytes.fromhex('00112233445566778899aabb0800')
    errors=0
    for j in range(1400):
        # Many flow identities; each worker cycles through a distinct port group.
        port=30000+worker*100+(j//8)%80
        ip=struct.pack('!BBHHHBBH4s4s',0x45,0,28,j%65536,0,64,17,0,src,dst)
        udp=struct.pack('!HHHH',port,443,8,0)
        pkt=(eth+ip+udp).ljust(60,b'\0')
        try:sock.send(pkt)
        except OSError:errors+=1
        if j%4==0:time.sleep(0.003)
    sock.close()
    if errors:raise RuntimeError(f'worker {worker} send errors={errors}')
if __name__=='__main__':
    jobs=[mp.Process(target=pump,args=(w,)) for w in range(3)]
    for p in jobs:p.start()
    for p in jobs:p.join()
    if any(p.exitcode!=0 for p in jobs):raise SystemExit('FAIL sender process')
    print('SENT 4200 frames across 3 concurrent processes')
PY
sleep 2
sudo ./build/flow_gc_live --states "$maps/flow_states" --queue "$maps/flow_gc_requests" \
  --config "$maps/flow_config" --enqueue --max-requests 64 >"$work/gc_final.log" 2>&1
# Feed safe LLDP frames so XDP drains GC even during an otherwise idle link.
sudo python3 - "$left" <<'PY'
import socket,sys
s=socket.socket(socket.AF_PACKET,socket.SOCK_RAW,socket.htons(3))
s.bind((sys.argv[1],0))
tick=bytes.fromhex('00112233445566778899aabb88cc').ljust(60,b'\0')
for _ in range(200):s.send(tick)
s.close()
PY
sleep 1
sudo ./build/flow_status --map "$maps/flow_stats" >"$work/stats.txt"
sudo ./build/flow_capacity --map "$maps/flow_states" >"$work/capacity.txt"
sudo ./build/queue_status --map "$maps/flow_windows" >"$work/queue.txt"
kill -TERM "$gc_pid" "$exporter_pid" 2>/dev/null || true
wait "$gc_pid" 2>/dev/null || true;gc_pid=''
wait "$exporter_pid" || { echo "FAIL exporter: $work/exporter.log" >&2; exit 1; }
exporter_pid=''
# One more once-drain after producer finished, for deterministic finalization.
sudo ./build/export_windows --map "$maps/flow_windows" \
  --out "$work/raw.csv" --n 8 --run-id "$name" --once >>"$work/exporter.log" 2>&1
python3 scripts/finalize_csv.py --input "$work/raw.csv" --output "$work/final.csv" | tee "$work/finalize.log"
python3 - "$work/stats.txt" "$work/final.csv" <<'PY'
import csv,sys
pairs={}
for line in open(sys.argv[1]):
    if '=' in line:
        k,v=line.strip().split('=',1)
        if v.isdigit():pairs[k]=int(v)
with open(sys.argv[2],newline='') as f:rows=list(csv.DictReader(f))
assert pairs.get('seen',0)>500,pairs
assert pairs.get('parsed',0)>100,pairs
assert pairs.get('flows_created',0)>0,pairs
assert pairs.get('gc_requests_processed',0)>0,pairs
assert pairs.get('gc_delete_errors',0)==0,pairs
assert pairs.get('parsed') == 4200, pairs
assert pairs.get('flow_map_failures') == 0, pairs
assert pairs.get('windows_lost') == 0, pairs
assert pairs.get('windows_ready') == 525, pairs
assert pairs.get('gc_packet_bypassed') == 0, pairs
assert pairs.get('gc_partial_packets_discarded') == 0, pairs
assert len(rows) == 525, len(rows)
assert len({(r['file'],r['flow_id'],r['subflow_idx']) for r in rows})==len(rows)
print(f'PASS strict normal-capacity probe: parsed={pairs["parsed"]} gc_processed={pairs["gc_requests_processed"]} csv_windows={len(rows)}')
PY
echo "Evidence directory: $work"
echo "NOTICE: PASS means this stress scenario passed; it is NOT a formal absence-of-races proof."

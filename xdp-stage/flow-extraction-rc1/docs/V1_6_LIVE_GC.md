# Flow Extraction v1.6 — Cooperative live flow garbage collection

## Contract

Userspace **never deletes a live flow state**. `flow_gc_live` scans the flow map and **enqueues candidate keys only** into `flow_gc_requests` (`BPF_MAP_TYPE_QUEUE`). The active XDP program consumes up to **one** request per processed packet, rechecks idle expiration (`strictly > idle_sec`) **under that flow's `bpf_spin_lock`**, marks the state `gc_retiring=1`, releases the spin lock, then performs `bpf_map_delete_elem` itself. Any competing XDP packet that observes a retiring state skips that flow update and increments `gc_packet_bypassed`; the network packet is always returned via `XDP_PASS`.

The per-flow tombstone protects against the userland lookup/delete race and against late packet writes to a state selected for retirement. The approach assumes **a single cooperative deletion authority (XDP)**: never run maintenance `flow_gc --delete` concurrently. A userland scan may be stale; it is always revalidated by the kernel, so a flow that received a new packet cannot be deleted solely because of an old snapshot.

**Limitations:** XDP must process packets to drain the GC request queue. Without traffic, queued GC requests remain pending. This is a *cooperative packet-triggered GC*, **not** a periodic BPF timer and **not** a zero-packet-loss accounting guarantee: an in-flight packet can hit a retiring state and be omitted from flow tracking; it is forwarded and counted as `gc_packet_bypassed`. Large numbers of GC candidates should be throttled (`--max-requests 64`) to bound added per-packet work.

## New ABI, maps, metrics

- `FLOW_ABI_VERSION = 0x00010006`, with a **changed `flow_states` map value size** (`gc_retiring` field) and larger `flow_stats` per-CPU values. Load v1.6 with **fresh pins**, not pinned maps created by older binaries.
- `flow_gc_requests`: FIFO queue with `FLOW_GC_QUEUE_CAPACITY=1024` by default; test override 8.
- `flow_runtime_config.gc_allow_partial_discard`: default `0`, protecting incomplete windows. Set to `1` only with an explicit policy decision: these are trailing partial packet windows that do not meet N, not completed windows.
- New metrics: `gc_requests_processed`, `gc_deleted`, `gc_not_expired`, `gc_partial_protected`, `gc_missing`, `gc_delete_errors`, `gc_packet_bypassed`, `gc_partial_flows_discarded`, `gc_partial_packets_discarded`.
- Completed windows in `flow_windows` are **not removed** by flow-state GC. They retain distinct `segment_started_ns` keys and continue to be exported by the v1.4 durable exporter.
- `windows_lost` counts completed windows rejected by pending map; `partial_windows_discarded` counts XDP flow-generation rollover partials; the *new* `gc_partial_packets_discarded` counts partial packets deliberately discarded by GC. These are distinct counters.

## Raspberry Pi isolated test (no network attach)

```bash
cd ~/flow-check-build-repo
unzip -o ~/FlowExtraction_FastTrack_v1_6_LIVE_GC.zip
cd FlowExtraction_FastTrack_v1
make -B host test
bash tests/pi_live_gc_v16.sh
```

The script compiles the real XDP code with `FLOW_MAP_CAPACITY=4`, loads an isolated program and its maps, and uses `bpftool prog run` to simulate packet processing; **there is no live-interface attachment**. The test checks: capacity saturation; refusal of implicit partial discard; enqueue of four stale keys with opt-in; kernel GC deletes four states; four new states fit; a key queued while stale is then refreshed by the XDP packet before GC execution, so final validation retains that flow. Debug verifier information goes into `build/flowlive16_*_verifier.log` if load fails. Only isolated test pin paths are cleaned up by trap.

Expected key counters at the end: `flows_created=8`, `flow_map_failures=1`, `gc_requests_processed=5`, `gc_deleted=4`, `gc_not_expired=1`, `gc_partial_flows_discarded=4`, `gc_partial_packets_discarded=4`, `gc_delete_errors=0`, `flows_active=4`. The test intentionally drops one packet from tracking due to full capacity and four trailing partial packet windows through opted-in GC; it does not claim zero packet drops in accounting.

## Example runtime flow on future OpenWrt deployment

Once fresh v1.6 maps are pinned and the XDP program is **attached**:

```bash
sudo ./build/configure_flow --map "$MAPS/flow_config" --n 8 --length-mode ipv4 --exclude-dns 1 --idle-sec 120 --active-sec 600 --gc-allow-partial-discard 1
sudo ./build/flow_gc_live --states "$MAPS/flow_states" --queue "$MAPS/flow_gc_requests" --config "$MAPS/flow_config" --max-requests 64
sudo ./build/flow_gc_live --states "$MAPS/flow_states" --queue "$MAPS/flow_gc_requests" --config "$MAPS/flow_config" --enqueue --max-requests 64
sudo ./build/flow_status --map "$MAPS/flow_stats"
```

`$MAPS` is a **placeholder for the real pin directory**, not a literal preconfigured shell variable. `flow_gc_live` scans only once per invocation; schedule it periodically or use the provided `scripts/live_gc_loop.sh`. Run no more than one enqueuer for a map at a time to reduce duplicate queue entries. Always preserve separate evidence from v1.4 and v1.5.

### Production gates not yet passed

This v1.6 archive has passed host unit tests only. The kernel test and BPF verifier on the user's Raspberry Pi remain pending, as do live-interface traffic/recovery measurements and an OpenWrt board load. Do **not** claim production race-freedom/performance solely from offline interleaved `bpftool prog run` tests. Confirm that target OpenWrt kernel supports `BPF_MAP_TYPE_QUEUE` + `bpf_map_pop_elem` in XDP and the new verifier path. Provision necessary RAM, check permissions and pressure, and measure loss/latency under concurrent traffic before production rollout.

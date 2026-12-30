# Flow Extraction FastTrack v1.3 — changes and scope

Date: 2026-10-22

## Evidence level

- Proven by user-supplied Raspberry Pi logs **for v1.2**: `make host test`, eBPF target compilation, verifier acceptance (`bpftool prog load` exit 0), 16 XDP test packets (all `XDP_PASS`), and two CSV windows using `bpftool prog run` with N=8.
- Proven **for v1.3 in the packaging environment**: Linux host C compilation of `export_windows`, `configure_flow`, `flow_status`, `flow_gc`; C host tests, source parser checks, Python CSV regression, exporter batch comparator test, Bash script syntax checks.
- **Unverified for v1.3**: BPF target compilation with a real BPF-capable Clang, kernel verifier, `bpftool prog run`, OpenWrt deployment, attach throughput and concurrency. Run Pi commands in README; do not infer those results from v1.2.

## Changes from v1.2

1. On every packet, optionally apply **idle timeout** and **active timeout** to an existing 5-tuple. Both use a strict `>` comparison of monotonic timestamps and accept seconds; 0 disables the timeout. No fixed timeout is claimed by the new ML documents.
2. A timeout or a live change of configured N rolls a flow into a new **generation**. Its `segment_started_ns` becomes part of the pending-window map key. CSV flow ID is derived from 5-tuple **and generation**, avoiding common same-tuple re-use collisions. `subflow_idx` restarts at 0 for each generation. Any incomplete window is discarded and counted (`partial_windows_discarded`).
3. The exporter reads and removes windows in **batches of up to 256**, sorts each batch by canonical key / generation / index, then writes CSV. A single batch now exports window 0 before window 1 as expected. **Global order across independent live batches and crash-consistent delivery are not guaranteed.**
4. Add `flow_status`: aggregate per-CPU `seen`, `parsed`, `windows_ready`, `windows_lost`, `flow_rollovers`, `partial_windows_discarded`, etc. The `windows_lost` metric must remain zero for a loss-free *test*; it is not intrinsically guaranteed to be zero under load.
5. Add maintenance tool `flow_gc`: examine stale flow keys; **dry-run by default**. Deletion requires BOTH `--delete` and `--detached-confirmed`. Always detach/unload the program before deletion to avoid races with live XDP lookups. `flow_gc` does not provide online automatic eviction; `flow_states` may fill after enough unique connections.
6. Keep `len/iat/dir` window CSV contract and N={8,16,32,64,128}. `iat_1` resets to zero per window; `num_packets` remains blank online because final flow length cannot be known at emission time.
7. ABI version increases to `0x00010003`, map key/value sizes change. **Do not reuse pinned BPF maps from v1.2**.

## Current limitations and explicit non-goals

- Flow state is a fixed-capacity HASH map (1024 entries); timeout resets a present flow lazily, but does **not** reclaim entries. `flow_gc --delete` is for detached maintenance. Online garbage collection and overload behavior remain work for a later iteration.
- `flow_windows` is a finite HASH map (2048). If full, windows are dropped and `windows_lost` increments. The exporter consumes a record from the map *before* persisting its CSV row, so a disk-write crash can cause data loss. This is **best-effort**, not loss-free / exactly-once transport.
- Canonical tuple hash plus generation is a numeric identifier, not a mathematically collision-free key.
- Packet `len` is configurable (`l2` minus VLAN headers or IPv4 total length); Wireshark CSV `packet_length` semantics remain to be reconciled before claiming feature parity with the model group.
- Direction rules reproduce documented broad textual private prefix matching, including the broad `172.*` prefix. A production LAN/WAN configuration should tighten this rule if actual LAN networks differ.
- Source PCAP/offline `flow_id`, `file`, and ground-truth `category/app/platform` are not available from live XDP; `file` receives a user-specified safe run ID and label columns are blank.
- No ML inference, traffic shaping, DSCP policy or online QoS changes are performed.
- Smoke tests use `bpftool prog run` (monotonic processing-time IAT), NOT a real network capture and NOT a performance benchmark.

## Safety and operability

`tests/pi_smoke_v13.sh` pins program and maps to uniquely named paths and auto-cleans them using root-level `find`, avoiding the shell `sudo rm foo/*` permission expansion issue. It never attaches to any network interface. It requires standard `sudo` rights to operate bpftool.

## Next checkpoints

1. Pi: `make clean && make host test && make bpf`.
2. Pi: `bash tests/pi_smoke_v13.sh` (continuous flow, same generation, indices 0–1).
3. Pi: `bash tests/pi_smoke_v13.sh --timeout` (idle rollover, two separate flow IDs, each window index 0).
4. With board access: check target kernel verifier, on-interface direction/length parity, backpressure windows_lost and max active flow capacity.

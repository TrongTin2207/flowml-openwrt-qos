# Flow Extraction — Final RC1 (2026-10-23)

**Scope:** XDP/eBPF flow tracking → N-packet windows → bounded pending map → durable CSV exporter → optional disk-backed finalizer. No classifier/model is included.

**Status:** *Release candidate*, **not production-certified**. Host unit tests passed during packaging. Kernel load, verifier, integration and traffic concurrency tests must run on Raspberry Pi, followed by OpenWrt acceptance on the actual device. Existing v1.4–v1.6 PASS evidence remains authoritative for the older code, **not proof for this updated binary**.

## 1. What was fixed in this RC

- **Explicit LAN direction:** `configure_flow --lan-cidr 192.168.180.0/24` interprets `dir=1` only for source packets within that subnet. Omit the option to retain the documented ML offline legacy source-prefix policy (`192.168.*`, `10.*`, broad `172.*`). Capture **pre-NAT on LAN**; a WAN-side capture is not equivalent to the ML team's input.
- **Auditable partial discard:** new `partial_rollover_packets_discarded` metric counts packets dropped when a generation rolls over; `gc_partial_packets_discarded` remains the count dropped on live GC. `windows_lost` counts completed windows rejected from the pending map. These are different phenomena.
- **Bounded cooperative GC:** userland only queues stale flow keys. XDP rechecks expiry under a per-flow spin lock, marks `gc_retiring` and then deletes the state. A concurrent packet recognizing retirement may be omitted from metering (`gc_packet_bypassed`) but is still forwarded with `XDP_PASS`. No *userspace live delete* is permitted.
- **Durable at-least-once delivery:** exporter persists CSV batch (`fflush`, `fsync`) before deleting pending entries. It resumes after torn last lines. A crash between `fsync` and map deletion can duplicate completed CSV lines; **never promise exactly once**.
- **Disk-backed finalizer:** `scripts/finalize_csv.py` validates the exact ML window schema, removes identical replay duplicates by `(file,flow_id,subflow_idx)`, rejects conflicting duplicate payloads, orders by identity/index, and atomically writes a separate final CSV; does not load the entire CSV into RAM. Use on the capture/ML host, after stopping exporter. This is not a low-latency inference step.
- **Strict input validation:** numeric config limits, explicit CIDR validation, distinct fresh map ABI, no overwrite of previous pin directories. `FLOW_ABI_VERSION` is now `0x00020000`.
- **Integration:** one `tests/pi_final_acceptance.sh` aggregates earlier isolated kernel tests; `--with-veth` also probes actual concurrent AF_PACKET traffic and exporter/GC on temporary isolated `veth` pair.

## 2. Contract

- Canonical, bidirectional IPv4 5-tuple keyed by sorted `IP:port|IP:port|TCP/UDP`; **flow identity is per run and generation**, not per global dataset.
- N ∈ **{8,16,32,64,128}**; consecutive nonoverlapping windows; incomplete window is dropped on expiration when the policy permits it.
- CSV header: `file,category,app,platform,flow_id,subflow_idx,num_packets,len_1..N,iat_1..N,dir_1..N`.
- The online exporter uses `file=<run-id>`; category/app/platform are blank (labels are not inferred); `num_packets` is blank because final flow length is unknown at emission. `iat_1=0.000000`; IAT in seconds rounded to 6 decimal places.
- Length selector: `--length-mode ipv4` uses IPv4 `tot_len`; `l2` uses observed L2 size minus VLAN headers. **Confirm the training convention before inference**. This code does not reproduce offline NAT-merge or arbitrary Wireshark reordering.
- `flow_id` = FNV-derived 64-bit ID over sorted flow key and `segment_started_ns`; **not cryptographically collision proof**. Finalizer detects conflicting duplicate identity only inside a single CSV.

## 3. Quick start — Raspberry Pi builder

**Use a separate directory; DO NOT unzip into `FlowExtraction_FastTrack_v1` or delete prior evidence.**

```bash
cd ~/flow-check-build-repo
unzip -o ~/FlowExtraction_Final_RC1.zip
cd FlowExtraction_Final_RC1
bash tests/pi_final_acceptance.sh
```

The acceptance runner performs **host tests + BPF compile + normal/timeout smoke + backpressure + quiescent GC + cooperative live GC**. It creates isolated BPF pins under `/sys/fs/bpf` and removes only those pins. Each kernel run has independent evidence in `build/`. It **does not attach** to a real interface.

After the above passes, exercise actual concurrent traffic on **temporary veth only**:

```bash
bash tests/pi_final_concurrency.sh
```

Or run the full sequence once with veth:

```bash
bash tests/pi_final_acceptance.sh --with-veth
```

The `veth` test will **fail** if the host cannot attach generic XDP to veth. Record this as a blocked environment gate, **not a functional PASS**. Inspect `build/finalcon_*/verifier.log`, `attach_error.txt`, `stats.txt`, `exporter.log`, and `final.csv`. A passing stress scenario still does not mathematically prove all CPU interleavings race-free.

Example offline postprocessing:

```bash
python3 scripts/finalize_csv.py \
    --input build/<RUN_DIR>/raw.csv \
    --output build/<RUN_DIR>/final.csv
```

The command above contains a **placeholder**; substitute the actual output path printed by the veth test.

## 4. Operational policy and invariants

1. **Immutability during run:** Set N, `length_mode`, LAN CIDR, idle and active timeouts **before attaching XDP**. Do not change them while collecting. If changed, start a new run with new pinned maps and a new run ID.
2. **Exporter runs continuously**, use a local writable regular file (not NFS unless durability tested), and choose a unique `--run-id` on every **fresh** program/map session. After exporter crash **with the same pinned maps**, use the **same run ID and CSV path** to resume.
3. **No zero-loss guarantee:** pending window map is bounded; rejected completed windows increment `windows_lost`. Flow state map bounded; rejected new flows increment `flow_map_failures`. In-flight collisions with retiring state increment `gc_packet_bypassed`. Loss on abrupt OS/router power failure is not guaranteed to be recoverable from volatile BPF maps.
4. **Partial window policy:** with `gc_allow_partial_discard=0`, flows holding incomplete windows can fill state map indefinitely, even if idle. Set `1` only if it is acceptable to discard trailing incomplete windows; observe `gc_partial_packets_discarded` and `partial_rollover_packets_discarded`.
5. **Queue requires packet traffic:** a userspace GC scan merely enqueues; XDP processes at most one request per packet. During absolute silence, no new flows consume capacity, so requests may wait until packets arrive. Never use maintenance `flow_gc --delete` while program attached.
6. **Race limits:** tombstone + per-state lock serializes mutation/retirement and prevents late writes to a retired state during normal cooperative ownership. It cannot guard against another privileged process deleting/updating pinned maps concurrently. Prevent competing map writers and test the target kernel; the live stress test is necessary but not sufficient for race proof.
7. **Ordering:** exporter orders windows only within batches of 64; `subflow_idx` is the source of truth. The finalizer orders by `(run,flow_id,index)` and deduplicates. Do not assume raw append order is per-flow chronological.
8. **Shutdown:** stop new traffic or detach only **the owned capture interface**, stop GC producer, drain exporter (`--once`), preserve raw CSV/evidence, then unpin maps. The wrong detach command can disconnect remote SSH.
9. **Model contract:** category/app/platform are unknown in live mode; no feature20 calculation is performed here. Downstream consumers must handle missing `num_packets` rather than substituting count of windows observed.

## 5. OpenWrt deployment gate (NOT YET PASS)

Run read-only preflight on the actual OpenWrt board:

```sh
sh scripts/openwrt_preflight.sh
```

**Do not assume the Debian Raspberry Pi `build/*` user binaries run on OpenWrt:** OpenWrt commonly uses musl, while the Pi uses glibc. Compile user binaries using an OpenWrt SDK/musl cross-compiler matching the board, or build on a matching musl system. The generic BPF `.o` may be transferred but **must pass the OpenWrt verifier** and support all helpers/maps used (`bpf_spin_lock`, `BPF_MAP_TYPE_QUEUE`, `BPF_MAP_TYPE_PERCPU_ARRAY`). The board cannot build with clang unless the cross-toolchain is supplied elsewhere.

Read-only preflight, then isolated load **without attach**:

```sh
# Run on target as root, after transferring the BPF object and compiled tools:
sh scripts/load_pins.sh /tmp/xdp_flow_window_kern.o /sys/fs/bpf/flow_final_trial001
# Expected: /sys/fs/bpf/flow_final_trial001/prog and .../maps/*
```

Configure **before any attach**:

```sh
./configure_flow --map /sys/fs/bpf/flow_final_trial001/maps/flow_config \
  --n 8 --length-mode ipv4 --exclude-dns 1 --idle-sec 120 --active-sec 600 \
  --gc-allow-partial-discard 1 --lan-cidr 192.168.180.0/24
```

**Do not copy these sample paths blindly**: executable location, N, length mode, idle/active timeout, and LAN CIDR must be decided from the actual ML contract and board topology. `XDP_PASS` is designed to preserve forwarding but attaching XDP can still impair a remote management interface. For that reason, **this release does not auto-attach to any real NIC**. Manual attach belongs to a supervised maintenance window after identifying a dedicated LAN capture interface and having an out-of-band rollback path.

When ready, the operator can explicitly attach to a *safe, identified* device with `ip link set dev <CAPTURE_IF> xdpgeneric pinned <PROG_PIN>` and detach **only if the attached program is owned** with `ip link set dev <CAPTURE_IF> xdpgeneric off`. Never use a guess for `<CAPTURE_IF>`; do not run these on SSH/Tailscale management interfaces.

Collect `bpftool prog show`, verifier log, map occupancy, CPU and RAM use, loss counters, sustained window rate, Ethernet/VLAN observation, CSV integrity and a controlled rollback on the actual board. Until those pass, RC1 is not production-ready.

## 6. Accepted limits / risks (not silently “fixed”)

- Finite memory, unbounded traffic and zero loss cannot all be guaranteed. Increase capacities/throughput or reduce window output rate if needed; avoid merely hiding loss counters.
- A crash between fsync and deletion can cause replay; downstream finalizer removes **identical** duplicates, not conflicting duplicates.
- BPF maps are in-kernel volatile state; a router reboot can lose pending windows and incomplete flows.
- Snapshot `flow_gc_live` can miss hash entries under concurrent mutation; later scans eventually revisit them if sustained traffic and scheduling permit, not a strict finite-time guarantee.
- Normal `BPF_MAP_TYPE_HASH` iteration is not globally ordered; windows exported in multiple batches are not guaranteed chronological until finalizer.
- No IPv6, SCTP, IP fragmentation reconstruction, tunnel dissection, or Wireshark protocol-name emulation; IPv4 TCP/UDP only.
- Overloaded/new flow packet passes network but may not enter flow accounting (`flow_map_failures`).
- `dir=1` is an address-based assumption; multi-LAN/VLAN, overlapping CIDRs, or NAT deployment requires matching capture interface/configuration and possibly extending the contract.
- Stress on veth and smoke on Pi do **not** substitute for actual OpenWrt device tests.

## 7. Acceptance evidence and sign-off

| Gate | At packaging | Required next result |
|---|---|---|
| GCC host and source-regression tests | PASS locally | Pi host PASS |
| Finalizer replay/conflict tests | PASS locally | Pi/Python test PASS |
| BPF clang target compile | Not available in packaging container | Pi BPF compile PASS |
| Linux verifier / isolated kernel tests | Old v1.6 baseline PASS only | **RC1** verifier/tests PASS |
| Concurrent veth traffic | Not executed in packaging container | Pi veth stress PASS (or blocker documented) |
| Actual OpenWrt build/load | Not executed | Board verifier PASS |
| OpenWrt operational soak, CPU/RAM and loss | Not executed | Board measurements and rollback PASS |

Only after those gates may source and configuration be frozen for a deployment. Failure of any gate should be corrected on **this RC branch**, not spawn feature versions.

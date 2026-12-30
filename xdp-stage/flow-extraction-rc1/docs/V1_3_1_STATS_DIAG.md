# Flow Extraction v1.3.1: per-CPU statistics diagnostic

## Reason
The Pi tests exported two windows, but flow_status reported all counters as zero.  This is a real discrepancy; exported windows alone do not validate the metrics pipeline.

## Changes
- `userspace/flow_status.c`: size per-CPU map lookup using `/sys/devices/system/cpu/possible`, not `_SC_NPROCESSORS_CONF`; prints both CPU counts for diagnosis. The original code could underallocate the syscall buffer on systems where they differ.
- `tests/pi_smoke_v13.sh`: retains raw `bpftool map dump` of `flow_stats`, requires exact counters for the tiny tests and marks failure when inconsistent.

## Validation scope
The change does NOT modify the XDP collector, flow map, windows or ABI. C host compilation and shell syntax were checked in the assistant environment. It has NOT been tested against Raspberry Pi BPF maps.

## How to run
Run `make host` (no need `make bpf` because XDP source is unchanged), then:

```bash
bash tests/pi_smoke_v13.sh
bash tests/pi_smoke_v13.sh --timeout
```

If FAIL, send `build/flowwin13_*_stats_raw.txt`, the `flow_status cpu_possible=...` line and the status counters. The script cleans the dedicated test pins; `.csv` and `.txt` logs remain under `build/`.

## Interpretation
If `bpftool map dump` has nonzero values while `flow_status` shows zero, the user-space reader is wrong. If both are zero despite two windows being emitted, investigate how the kernel test-run updates stats and whether the per-CPU map writes persist. Do not treat `windows_lost=0` as proof of delivery reliability until that is resolved.

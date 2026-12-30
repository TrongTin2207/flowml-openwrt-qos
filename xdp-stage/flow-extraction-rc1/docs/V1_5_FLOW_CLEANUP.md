# v1.5 – Long-running Flow Cleanup (quiescent maintenance mode)

**Scope:** flow-state map occupancy, warning threshold, and guarded cleanup of stale flow state after traffic processing is paused. v1.4 window delivery and kernel packet-processing behavior are unchanged in production builds.

## Why

The default `flow_states` hash allows **1024** distinct bidirectional 5-tuples. The previous idle/active timeout logic rolls over flow generations only when another packet arrives; an abandoned key remains in the map. After many distinct flows the map can fill, incrementing `flow_map_failures` and losing tracking for newly created flows. A bounded map alone does not imply automatic reclamation.

## New components

- `build/flow_capacity --map PINNED_FLOW_STATES`: readonly best-effort map key count, reports `flows_active`, `flow_capacity`, `occupancy_percent`, and `pressure_warning`. Supports `--warn-percent 80` and `--fail-on-warning`.
- `build/flow_gc`: maintenance-only tool retained from v1.4, now reports `partial_flows` and `partial_packets`. Default is **dry-run**.
- `--delete --detached-confirmed`: destructive mode requires explicit confirmation that XDP is detached, all `bpftool prog run` traffic has stopped, and no producer can access the map. The flag does **not** independently check this state.
- `--allow-partial-discard`: additionally required to delete stale flow states with incomplete N-packet windows (`acc.filled>0`). Such packets are not exported as complete windows. The tool reports the number, instead of discarding silently.
- `tests/pi_flow_gc_v15.sh`: isolated Raspberry Pi test uses `FLOW_MAP_CAPACITY=16`, **does not attach XDP**, validates map saturation, dry-run, protection of partial windows, deliberate cleanup, and successful tracking of four new flows.

## Test sequence on Raspberry Pi

```bash
cd ~/flow-check-build-repo
unzip -o ~/FlowExtraction_FastTrack_v1_5_FLOW_CLEANUP.zip
cd FlowExtraction_FastTrack_v1
make -B host test
bash tests/pi_flow_gc_v15.sh
```

The test compiles a dedicated BPF object with `-DFLOW_MAP_CAPACITY=16`. Normal builds are unchanged at 1024. It uses ephemeral pins named `flowgc15_...`; it never attaches XDP to a network interface.

Expected counters for this synthetic fixture: `seen=24`, `flows_created=20`, `flow_map_failures=4`. The test first fills 16/16 slots, verifies four failed insertions, waits beyond the idle threshold, refuses unsafe deletion of 16 incomplete flow windows, then explicitly discards them in a **quiescent** test environment, and confirms four new flows can be tracked.

## Explicit limitations

- **Not automatic online garbage collection.** Safe deletion while XDP is attached remains an open design problem (producer/GC racing over hash-key reuse). The script requires a quiescent maintenance window.
- `flow_capacity` is a snapshot and cannot guarantee accuracy under concurrent BPF updates. It does not count distinct application sessions across time, only resident map entries.
- `partial_packets` reports the accumulated partial window slots of the deleted stale flow states. It is distinct from `windows_lost` (completed windows rejected by the pending map) and `partial_windows_discarded` (kernel timeout rollover counter). Do not sum them indiscriminately.
- `--detached-confirmed` is a human assertion, not a kernel-enforced safety property. Before actual deployment, use `bpftool net`/interface state and ensure no concurrent `prog run`, external XDP process, or BPF object references are active.
- Production OpenWrt compatibility, performance under real traffic, and live lifecycle management remain unverified.

## Evidence handling

v1.4 evidence is preserved in `evidence/v1_4_pi_pass/` on the user's Pi and should not be overwritten. This v1.5 distribution intentionally omits generated Pi evidence and test binaries.

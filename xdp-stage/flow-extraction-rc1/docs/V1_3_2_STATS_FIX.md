# Flow Extraction v1.3.2 — fix counters always zero

Observed on Raspberry Pi 4: `bpftool map dump` reported `seen=16`, `parsed=16`, `windows_ready=2`, yet `flow_status` built with GCC `-O2` reported zero. The old code reinterpreted an array of `struct flow_metrics` (members `__u64`) as `uint64_t *`; on LP64 this violates C strict-aliasing (the typedefs need not be equivalent) and GCC is allowed to optimize incorrectly. The error was reproduced on Linux with GCC `-O2` (zero) vs Clang `-O2` (nonzero).

Fix: `flow_stats_aggregate.h` accumulates named struct members, and `flow_status.c` uses it. Add `test_flow_stats.c` with the two **actual** Pi counter arrays supplied by the user; update Makefile dependencies and tests. No XDP/kernel source or map ABI changes.

Apply from the parent directory **only**:

```sh
cd ~/flow-check-build-repo
unzip -o ~/FlowExtraction_v1_3_2_STATS_FIX.zip
cd FlowExtraction_FastTrack_v1
make host test
bash tests/pi_smoke_v13.sh
bash tests/pi_smoke_v13.sh --timeout
```

No `make bpf` required. The two Pi smoke tests still need to run to verify real kernel map reads. Keep previous logs and artifacts.

# BPF compile fix v1.1 — Raspberry Pi clang / eBPF

## Observed failure
`src/xdp_flow_window_kern.c:210:9: error: A call to built-in function 'memcpy' is not supported.`
Original operation tried to copy 128 `flow_packet` structs in one 2048-byte block.

## Changes
- `include/flow_contract.h`: new `flow_copy_n_packets()` with a loop bounded by `FLOW_MAX_N=128`, copying only `n` valid entries; no BPF helpers while a `bpf_spin_lock` is held.
- `src/xdp_flow_window_kern.c`: replace 2048-byte memcpy with the function above, and copy the 5-tuple key via explicit scalar assignments rather than aggregate assignment.
- `tests/test_flow_contract.c`: new test for all 5 window sizes verifying exact copy and preservation of unused trailing slots.

## Verification performed here
- `make clean && make host test`: PASS on available Linux host.
- Clang host LLVM IR (`-O2 -S -emit-llvm`): no emitted calls to `llvm.memcpy`.
- BPF target build and BPF verifier: NOT run in this environment. These MUST be verified on Raspberry Pi / OpenWrt.

## Next on Pi
```bash
cd ~/flow-check-build-repo/FlowExtraction_FastTrack_v1
make clean && make host test && make bpf
file build/xdp_flow_window_kern.o
```
If make bpf fails, preserve the full compiler output and send it for the next change.

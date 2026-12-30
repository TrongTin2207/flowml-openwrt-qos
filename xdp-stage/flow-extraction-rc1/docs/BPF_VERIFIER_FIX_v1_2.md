# FastTrack v1.2 — IPv4 length verifier fix

## Verified failure on Raspberry Pi (2026-10-22)

`bpftool -d prog load ... type xdp` created all six maps, then the kernel verifier rejected the program at `xdp_flow_window_kern.c:122`:

```
83: (0f) r1 += r7
math between pkt pointer and register with unbounded min value is not allowed
```

The C source performed `(void *)ip + ip_length > data_end`. After `bpf_ntohs(ip->tot_len)`, the verifier did not have sufficient scalar bounds on `ip_length` to add it to a `PTR_TO_PACKET` register. A nearby TCP bound check used `(void *)tcp + hlen` and could fail similarly once the first issue was resolved.

## Changes

* Compute `captured_ipv4_len = (char *)data_end - (char *)ip` (scalar).
* Validate `ip_length >= ihl` and `ip_length <= captured_ipv4_len` using scalar comparison, without an unbounded packet-pointer addition.
* For TCP options length, retain bounds `hlen >= sizeof(tcphdr)` and `hlen <= l4_len`. The fixed `tcp+1` access remains checked against `data_end` and `l4_len` is restricted to the captured IPv4 payload.
* Other packet parsing, maps, flow keys and userspace CSV ABI are unchanged.

## Verify on Raspberry Pi (not the router)

```bash
cd ~/flow-check-build-repo/FlowExtraction_FastTrack_v1
make clean host test
make bpf
sudo rm -f /sys/fs/bpf/flow_window_test
sudo bpftool -d prog load build/xdp_flow_window_kern.o /sys/fs/bpf/flow_window_test type xdp > build/verifier_full.log 2>&1
ret=$?
echo "load exit code=$ret"
if [ "$ret" -eq 0 ]; then
  sudo bpftool prog show pinned /sys/fs/bpf/flow_window_test
  sudo rm -f /sys/fs/bpf/flow_window_test
else
  grep -nEi 'invalid|error|failed|unbounded|math between|permission denied|not supported' build/verifier_full.log | tail -n 30
  tail -n 50 build/verifier_full.log
fi
```

The host C unit tests passed after this patch. BPF target compilation and BPF verifier load must still be run on the Raspberry Pi. Successful verifier load on Pi is not proof of compatibility with the OpenWrt kernel.

# Flow Extraction Final RC1

**Read [`README_FINAL_RC1.md`](README_FINAL_RC1.md) before running any scripts.**

Final code package for the XDP/eBPF flow-to-N-packet-window collector. It is a release candidate; Raspberry Pi kernel and OpenWrt board verification are still required. This directory is independent of all previously validated v1.x baselines.

Quick test on Raspberry Pi:

```bash
make -B host test
bash tests/pi_final_acceptance.sh
# Optional, real packet concurrency isolated on a newly created veth pair:
bash tests/pi_final_concurrency.sh
```

`docs/V1_*.md` are **historical** version notes. The current ABI/policy and authoritative gates are in `README_FINAL_RC1.md`.

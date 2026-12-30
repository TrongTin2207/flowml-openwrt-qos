#!/bin/bash
# Chay tren Pi, trong thu muc kit: bash build_on_pi.sh
# 1) bien dich rf_agent (aarch64, tinh) vao xdp_rf_agent_v4/
# 2) kiem tra flow_rc1/bin co bpftool va configure_flow
set -euo pipefail
cd "$(dirname "$0")"
[ "$(uname -m)" = aarch64 ] || { echo "LOI: can chay tren Pi (aarch64), may nay la $(uname -m)"; exit 1; }
gcc -static -O2 -Wall -Wextra -std=gnu11 -Ixdp_rf_agent_v4/src xdp_rf_agent_v4/src/rf_agent.c -o xdp_rf_agent_v4/rf_agent -lm
file xdp_rf_agent_v4/rf_agent | grep -q 'aarch64.*statically linked' || { echo "LOI: rf_agent khong phai aarch64 tinh"; exit 1; }
echo "OK rf_agent: $(file -b xdp_rf_agent_v4/rf_agent | cut -c1-60)"
for b in bpftool configure_flow; do
  [ -x flow_rc1/bin/$b ] || { echo "LOI: thieu flow_rc1/bin/$b (chep tu ban da dung truoc day)"; exit 1; }
  echo "OK $b: $(file -b flow_rc1/bin/$b | cut -c1-60)"
done
find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS
echo "XONG: kit san sang chep len board ($(du -sh . | cut -f1))"

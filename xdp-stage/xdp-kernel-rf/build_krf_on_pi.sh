#!/bin/bash
# Chay tren Pi trong thu muc flow_krf: bash build_krf_on_pi.sh  -> rf_tool (aarch64, tinh)
set -euo pipefail
cd "$(dirname "$0")"
[ "$(uname -m)" = aarch64 ] || { echo "LOI: can chay tren Pi (aarch64)"; exit 1; }
gcc -static -O2 -Wall -Wextra -std=gnu11 src/rf_tool.c -o rf_tool
file rf_tool | grep -q 'aarch64.*statically linked' || { echo "LOI: rf_tool khong phai aarch64 tinh"; exit 1; }
echo "OK rf_tool: $(file -b rf_tool | cut -c1-60)"
find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS
echo "XONG: $(du -sh . | cut -f1)"

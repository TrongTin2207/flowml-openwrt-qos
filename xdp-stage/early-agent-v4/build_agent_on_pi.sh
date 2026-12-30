#!/bin/sh
# Chay tren Pi (aarch64), trong thu muc early_v4:  sh build_agent_on_pi.sh  -> early_agent (tinh, aarch64)
set -eu
cd "$(dirname "$0")"
[ "$(uname -m)" = aarch64 ] || { echo "LOI: can chay tren Pi (aarch64)"; exit 1; }
gcc -static -O2 -Wall -Wextra -std=gnu11 -Isrc src/early_agent.c -o early_agent -lm
file early_agent | grep -q 'aarch64.*statically linked' || { echo "LOI: early_agent khong phai aarch64 tinh"; exit 1; }
./early_agent replay --models models --events models/golden_events.bin --out /tmp/golden_out.csv
python3 -I check_golden.py models/golden_expected.csv /tmp/golden_out.csv
echo "OK early_agent: $(file -b early_agent | cut -c1-60)"

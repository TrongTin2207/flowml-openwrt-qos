#!/usr/bin/env bash
# End-to-end acceptance, run on Raspberry Pi builder with clang/BPF + bpftool.
# Does not touch real NICs; --with-veth creates only an isolated temporary veth pair.
set -euo pipefail
cd "$(dirname "$0")/.."
run_veth=0
if [[ "${1:-}" == "--with-veth" && $# == 1 ]]; then
  run_veth=1
elif (( $# != 0 )); then
  echo 'Usage: bash tests/pi_final_acceptance.sh [--with-veth]' >&2
  exit 2
fi
mkdir -p build
stamp="final_acceptance_$(date +%Y%m%d_%H%M%S)_$$"
log="build/${stamp}.log"
exec > >(tee "$log") 2>&1
echo "START Final RC1 acceptance: $stamp"
echo 'STEP 1/7: host compilation and unit tests'
make -B host test
python3 -m py_compile scripts/finalize_csv.py
echo 'STEP 2/7: BPF compile'
make bpf
echo 'STEP 3/7: kernel normal-flow smoke'
bash tests/pi_smoke_v13.sh
echo 'STEP 4/7: kernel rollover smoke'
bash tests/pi_smoke_v13.sh --timeout
echo 'STEP 5/7: window pressure and recovery'
bash tests/pi_backpressure_v14.sh
echo 'STEP 6/7: state map capacity and quiescent GC'
bash tests/pi_flow_gc_v15.sh
echo 'STEP 7/7: cooperative kernel live GC'
bash tests/pi_live_gc_v16.sh
if ((run_veth)); then
  echo 'OPTIONAL: isolated real veth concurrent traffic'
  bash tests/pi_final_concurrency.sh
else
  echo 'NOTICE: Real veth concurrency not tested; run --with-veth to exercise it.'
fi
echo "PASS Final RC1 Pi acceptance scripts complete; evidence log=$log"

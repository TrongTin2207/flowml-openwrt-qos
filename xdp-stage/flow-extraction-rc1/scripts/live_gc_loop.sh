#!/usr/bin/env bash
# Optional periodic enqueuer (does NOT delete). Caller must pass pinned map paths.
set -euo pipefail
if (( $# < 3 || $# > 5 )); then
  echo 'Usage: scripts/live_gc_loop.sh STATES_PIN QUEUE_PIN CONFIG_PIN [INTERVAL_SECONDS=5] [MAX_REQUESTS=64]' >&2
  exit 2
fi
states="$1"; queue="$2"; config="$3"; interval="${4:-5}"; max="${5:-64}"
[[ "$interval" =~ ^[0-9]+$ ]] && (( interval >= 1 && interval <= 3600 )) || { echo 'Invalid interval' >&2; exit 2; }
[[ "$max" =~ ^[0-9]+$ ]] && (( max >= 1 && max <= 65536 )) || { echo 'Invalid max requests' >&2; exit 2; }
cd "$(dirname "$0")/.."
while true; do
  ./build/flow_gc_live --states "$states" --queue "$queue" --config "$config" --enqueue --max-requests "$max"
  sleep "$interval"
done

#ifndef FLOW_GC_POLICY_H
#define FLOW_GC_POLICY_H
#include <stdint.h>
#include "flow_state_internal.h"
/* Monotonic timestamps (kernel bpf_ktime_get_ns / CLOCK_MONOTONIC).
 * Expiry uses strict > to match the XDP idle timeout comparator.
 * Must never reclaim a flow whose clock appears to move backwards.
 */
static inline int flow_gc_expired(uint64_t last_seen_ns, uint64_t now_ns,
                                  uint32_t idle_sec) {
    if (!last_seen_ns || !idle_sec || now_ns < last_seen_ns) return 0;
    return now_ns-last_seen_ns > (uint64_t)idle_sec * 1000000000ULL;
}
static inline int flow_gc_has_partial(const struct flow_state *state) {
    return state->acc.filled != 0;
}
#endif

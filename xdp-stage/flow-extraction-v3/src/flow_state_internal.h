#ifndef FLOW_STATE_INTERNAL_H
#define FLOW_STATE_INTERNAL_H
#include <linux/bpf.h>
#include "flow_contract.h"
struct flow_state {
    struct bpf_spin_lock lock;
    __u32 pad;
    __u64 last_seen_ns;
    __u64 segment_start_ns;
    __u32 window_n;
    __u32 first_window_done; /* bidir v2: 1 sau khi window 0 da phat; khong mo doan/window moi nua */
    __u32 gc_retiring;
    __u32 pad3;
    struct flow_accumulator acc;
};
struct flow_state_template {
    __u64 lock_and_pad;
    __u64 last_seen_ns;
    __u64 segment_start_ns;
    __u32 window_n;
    __u32 pad2;
    __u32 gc_retiring;
    __u32 pad3;
    struct flow_accumulator acc;
};
_Static_assert(sizeof(struct flow_state)==sizeof(struct flow_state_template),"init layout");
#endif

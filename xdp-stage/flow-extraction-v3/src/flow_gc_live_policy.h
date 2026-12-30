#ifndef FLOW_GC_LIVE_POLICY_H
#define FLOW_GC_LIVE_POLICY_H
#include <linux/types.h>
/* The host unit test and XDP share this final under-lock decision.
 * A userspace observation of staleness is never authority for deletion.
 */
#define FLOW_GC_KEEP_FRESH 0U
#define FLOW_GC_RETIRE 1U
#define FLOW_GC_KEEP_PARTIAL 2U
#define FLOW_GC_KEEP_RETIRED 3U
static __inline __attribute__((always_inline)) __u32 flow_gc_decide(
    __u64 last_seen_ns, __u64 now_ns, __u32 idle_sec,
    __u32 partial_packets, __u32 allow_partial, __u32 retired)
{
    if (retired) return FLOW_GC_KEEP_RETIRED;
    if (!idle_sec || !last_seen_ns || now_ns < last_seen_ns ||
        now_ns - last_seen_ns <= (__u64)idle_sec * 1000000000ULL)
        return FLOW_GC_KEEP_FRESH;
    if (partial_packets && !allow_partial) return FLOW_GC_KEEP_PARTIAL;
    return FLOW_GC_RETIRE;
}
#endif

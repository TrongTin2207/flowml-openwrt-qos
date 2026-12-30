// SPDX-License-Identifier: GPL-2.0
#ifndef FLOW_STATS_AGGREGATE_H
#define FLOW_STATS_AGGREGATE_H

#include <stddef.h>
#include <stdint.h>
#include "flow_contract.h"

/* Important: __u64 and uint64_t need not have the same C effective type.
 * On aarch64, GCC -O2 may optimize an illegal (uint64_t *)&struct cast
 * into always-zero output due to strict aliasing. Read/write the members
 * through their declared types instead.
 */
static inline void flow_metrics_add(struct flow_metrics *sum,
                                    const struct flow_metrics *cpu)
{
#define ADD(name) (sum->name += cpu->name)
    ADD(seen);
    ADD(parsed);
    ADD(skipped);
    ADD(flows_created);
    ADD(flow_map_failures);
    ADD(windows_ready);
    ADD(windows_lost);
    ADD(timestamp_regressions);
    ADD(flow_rollovers);
    ADD(partial_windows_discarded);
    ADD(n_changes);
    ADD(gc_requests_processed);
    ADD(gc_deleted);
    ADD(gc_not_expired);
    ADD(gc_partial_protected);
    ADD(gc_missing);
    ADD(gc_delete_errors);
    ADD(gc_packet_bypassed);
    ADD(gc_partial_flows_discarded);
    ADD(gc_partial_packets_discarded);
    ADD(partial_rollover_packets_discarded);
#undef ADD
}

/* Per-CPU values are rounded up to a multiple of 8 bytes in BPF ABI. */
static inline struct flow_metrics flow_metrics_sum_percpu(const void *blob,
                                                          size_t cpu_count,
                                                          size_t stride)
{
    struct flow_metrics sum = {0};
    const unsigned char *raw = (const unsigned char *)blob;
    for (size_t i = 0; i < cpu_count; ++i) {
        const struct flow_metrics *cpu =
            (const struct flow_metrics *)(const void *)(raw + i * stride);
        flow_metrics_add(&sum, cpu);
    }
    return sum;
}
#endif

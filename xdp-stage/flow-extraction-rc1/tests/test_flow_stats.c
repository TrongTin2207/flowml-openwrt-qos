// SPDX-License-Identifier: GPL-2.0
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "flow_stats_aggregate.h"

#define CHECK(e) do { if (!(e)) { fprintf(stderr, "FAIL at line %d: %s\n", __LINE__, #e); return 1; } } while (0)

int main(void)
{
    /* The exact Pi kernel raw bpftool dump provided by the user. */
    struct flow_metrics normal[4] = {
        {.seen=1, .parsed=1},
        {.seen=3, .parsed=3, .windows_ready=1},
        {.seen=7, .parsed=7},
        {.seen=5, .parsed=5, .flows_created=1, .windows_ready=1},
    };
    struct flow_metrics v = flow_metrics_sum_percpu(normal, 4, sizeof(normal[0]));
    CHECK(v.seen==16 && v.parsed==16 && v.windows_ready==2);
    CHECK(v.flows_created==1 && v.flow_rollovers==0 && v.windows_lost==0);

    struct flow_metrics timeout[4] = {
        {.seen=2, .parsed=2, .windows_ready=1},
        {.seen=2, .parsed=2, .flows_created=1},
        {.seen=9, .parsed=9, .windows_ready=1, .flow_rollovers=1},
        {.seen=3, .parsed=3},
    };
    v = flow_metrics_sum_percpu(timeout, 4, sizeof(timeout[0]));
    CHECK(v.seen==16 && v.parsed==16 && v.windows_ready==2);
    CHECK(v.flows_created==1 && v.flow_rollovers==1 && v.windows_lost==0);

    /* Validate support for per-CPU stride bigger than the struct. */
    const size_t stride = (sizeof(struct flow_metrics) + 15U) & ~(size_t)15U;
    unsigned char *padded = calloc(4, stride);
    CHECK(padded != NULL);
    for (size_t i=0; i<4; i++) memcpy(padded+i*stride, &normal[i], sizeof(normal[i]));
    v = flow_metrics_sum_percpu(padded, 4, stride);
    CHECK(v.seen==16 && v.parsed==16 && v.windows_ready==2);
    struct flow_metrics extra={.partial_rollover_packets_discarded=7};
    flow_metrics_add(&v,&extra);
    CHECK(v.partial_rollover_packets_discarded==7);
    free(padded);

    puts("PASS strict-aliasing-safe per-CPU stats (normal, timeout, padded stride)");
    return 0;
}

#ifndef WINDOW_ORDER_H
#define WINDOW_ORDER_H
#include <stdlib.h>
#include <string.h>
#include "flow_contract.h"
struct queued_window {
    struct flow_window_key key;
    struct flow_window_record value;
};
/* Sort only within each consumed batch: this is NOT a global live ordering. */
static inline int compare_windows(const void *ap, const void *bp)
{
    const struct queued_window *a=ap,*b=bp;
    int cmp=memcmp(&a->key.flow,&b->key.flow,sizeof(a->key.flow));
    if(cmp) return cmp;
    if(a->key.segment_started_ns < b->key.segment_started_ns) return -1;
    if(a->key.segment_started_ns > b->key.segment_started_ns) return 1;
    if(a->key.index < b->key.index) return -1;
    if(a->key.index > b->key.index) return 1;
    return 0;
}
#endif

#include <assert.h>
#include <stdio.h>
#include "flow_gc_live_policy.h"
int main(void){
    const __u64 base=12000000000ULL;
    assert(flow_gc_decide(base,base+1000000000ULL,1,0,1,0)==FLOW_GC_KEEP_FRESH);
    assert(flow_gc_decide(base,base+1000000001ULL,1,0,0,0)==FLOW_GC_RETIRE);
    assert(flow_gc_decide(base,base+1000000001ULL,1,3,0,0)==FLOW_GC_KEEP_PARTIAL);
    assert(flow_gc_decide(base,base+1000000001ULL,1,3,1,0)==FLOW_GC_RETIRE);
    assert(flow_gc_decide(base,base+1000000001ULL,1,3,1,1)==FLOW_GC_KEEP_RETIRED);
    assert(flow_gc_decide(base,base-1,1,0,1,0)==FLOW_GC_KEEP_FRESH);
    assert(flow_gc_decide(base,base+1000000001ULL,0,0,1,0)==FLOW_GC_KEEP_FRESH);
    assert(flow_gc_decide(0,base+1000000001ULL,1,0,1,0)==FLOW_GC_KEEP_FRESH);
    /* A stale scan is only a hint. A refresh before processing must win. */
    __u64 scanned_at=base+2000000000ULL;
    assert(flow_gc_decide(base,scanned_at,1,1,1,0)==FLOW_GC_RETIRE);
    assert(flow_gc_decide(scanned_at+100,scanned_at+200,1,1,1,0)==FLOW_GC_KEEP_FRESH);
    puts("PASS live GC policy: strict timeout, fresh recheck, retirement, partial protection");
    return 0;
}

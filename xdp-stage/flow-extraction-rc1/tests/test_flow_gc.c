#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "flow_gc_policy.h"
int main(void) {
    const uint64_t base=10000000000ULL;
    assert(!flow_gc_expired(0,base,1));
    assert(!flow_gc_expired(base,base-1,1));
    assert(!flow_gc_expired(base,base+1000000000ULL,1));
    assert(flow_gc_expired(base,base+1000000001ULL,1));
    assert(!flow_gc_expired(base,base+99999999999ULL,0));
    struct flow_state s;
    memset(&s,0,sizeof(s));
    assert(!flow_gc_has_partial(&s));
    s.acc.filled=1;
    assert(flow_gc_has_partial(&s));
    s.acc.filled=FLOW_MAX_N-1;
    assert(flow_gc_has_partial(&s));
    puts("PASS GC policy: strict expiry, monotonic guard, partial-window protection");
    return 0;
}

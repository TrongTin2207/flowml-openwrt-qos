#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "window_order.h"
int main(void)
{
    struct queued_window *b=calloc(5,sizeof(*b)); assert(b);
    for(int i=0;i<5;i++){
        b[i].key.flow.proto=17;
        b[i].key.segment_started_ns=123456789;
        b[i].key.index=(unsigned)(4-i);
    }
    qsort(b,5,sizeof(*b),compare_windows);
    for(int i=0;i<5;i++)assert(b[i].key.index==(unsigned)i);
    b[4].key.segment_started_ns=1;
    qsort(b,5,sizeof(*b),compare_windows);
    assert(b[0].key.segment_started_ns==1);
    free(b);
    puts("PASS ordered CSV batch by flow generation and subflow_idx");
    return 0;
}

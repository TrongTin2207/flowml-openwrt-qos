#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include "delivery_commit.h"
#include "delivery_pressure.h"
struct simulation { unsigned emitted,sync_calls,deleted,fail_emit_at;int fail_sync,fail_delete_at;int order[64];unsigned order_len; };
static int emit(void *opaque,const struct queued_window *w) {
    struct simulation *s=opaque;(void)w;
    if(s->fail_emit_at && s->emitted+1==s->fail_emit_at)return -1;
    s->order[s->order_len++]=1;s->emitted++;return 0;
}
static int sync_it(void *opaque) {
    struct simulation *s=opaque;s->order[s->order_len++]=2;s->sync_calls++;
    return s->fail_sync?-1:0;
}
static int remove_it(void *opaque,const struct flow_window_key *k) {
    struct simulation *s=opaque;(void)k;
    if(s->fail_delete_at && s->deleted+1==(unsigned)s->fail_delete_at)return -1;
    s->order[s->order_len++]=3;s->deleted++;return 0;
}
static int run(struct simulation *s,unsigned count,uint64_t *committed) {
    struct queued_window rows[4]={0};
    struct delivery_ops ops={.ctx=s,.emit=emit,.sync=sync_it,.remove=remove_it};
    return delivery_commit_batch(rows,count,&ops,committed);
}
int main(void) {
    uint64_t committed=0;
    struct simulation success={0};
    assert(run(&success,3,&committed)==0 && committed==3);
    assert(success.sync_calls==1 && success.emitted==3 && success.deleted==3);
    for(int i=0;i<3;i++)assert(success.order[i]==1);
    assert(success.order[3]==2);
    for(int i=4;i<7;i++)assert(success.order[i]==3);
    struct simulation write_fail={.fail_emit_at=2};committed=0;
    assert(run(&write_fail,3,&committed)==-2);
    assert(write_fail.deleted==0 && write_fail.sync_calls==0 && committed==0);
    struct simulation sync_fail={.fail_sync=1};committed=0;
    assert(run(&sync_fail,3,&committed)==-3);
    assert(sync_fail.deleted==0 && sync_fail.sync_calls==1 && committed==0);
    struct simulation delete_fail={.fail_delete_at=2};committed=0;
    assert(run(&delete_fail,3,&committed)==-4);
    assert(delete_fail.deleted==1 && committed==1);
    assert(delivery_pressure_percent(0,4)==0);
    assert(delivery_pressure_percent(3,4)==75);
    assert(delivery_pressure_percent(4,4)==100);
    assert(!delivery_pressure_warning(3,4,80));
    assert(delivery_pressure_warning(4,4,80));
    puts("PASS delivery: fsync-before-delete, write/sync failure retention, partial-delete failure, pressure thresholds");
    return 0;
}

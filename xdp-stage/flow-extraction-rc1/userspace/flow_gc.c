// SPDX-License-Identifier: GPL-2.0
/* Maintenance-only flow state cleanup: NEVER run --delete while XDP is attached.
 * Kernel XDP may race lookup/delete despite BPF_F_LOCK snapshot reads.
 * It is deliberate that --delete requires --detached-confirmed.
 */
#define _GNU_SOURCE
#include <linux/bpf.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include "flow_state_internal.h"
#include "flow_gc_policy.h"
static int bpf_call(enum bpf_cmd cmd,union bpf_attr *a){return (int)syscall(__NR_bpf,cmd,a,sizeof(*a));}
static int pin_get(const char *s){union bpf_attr a={0};a.pathname=(uintptr_t)s;return bpf_call(BPF_OBJ_GET,&a);}
static int info_get(int fd,struct bpf_map_info *m){union bpf_attr a={0};a.info.bpf_fd=fd;a.info.info=(uintptr_t)m;a.info.info_len=sizeof(*m);return bpf_call(BPF_OBJ_GET_INFO_BY_FD,&a);}
static int next_key(int fd,const struct flow_key *cur,struct flow_key *next){union bpf_attr a={0};a.map_fd=fd;a.key=(uintptr_t)cur;a.next_key=(uintptr_t)next;return bpf_call(BPF_MAP_GET_NEXT_KEY,&a);}
static int lookup(int fd,const struct flow_key *key,struct flow_state *state){union bpf_attr a={0};a.map_fd=fd;a.key=(uintptr_t)key;a.value=(uintptr_t)state;a.flags=BPF_F_LOCK;return bpf_call(BPF_MAP_LOOKUP_ELEM,&a);}
static int delete_key(int fd,const struct flow_key *key){union bpf_attr a={0};a.map_fd=fd;a.key=(uintptr_t)key;return bpf_call(BPF_MAP_DELETE_ELEM,&a);}
int main(int argc,char **argv)
{
    const char *path=NULL; unsigned seconds=120; int apply=0,confirmed=0,allow_partial=0;
    for(int i=1;i<argc;i++) {
        if(!strcmp(argv[i],"--map")&&i+1<argc)path=argv[++i];
        else if(!strcmp(argv[i],"--idle-sec")&&i+1<argc)seconds=(unsigned)strtoul(argv[++i],NULL,10);
        else if(!strcmp(argv[i],"--delete"))apply=1;
        else if(!strcmp(argv[i],"--detached-confirmed"))confirmed=1;
        else if(!strcmp(argv[i],"--allow-partial-discard"))allow_partial=1;
        else {fprintf(stderr,"Usage: %s --map PINNED_FLOW_STATES [--idle-sec 120] [--delete --detached-confirmed [--allow-partial-discard]]\n",argv[0]);return 2;}
    }
    if(!path||!seconds||seconds>86400||(apply&&!confirmed)){
        fprintf(stderr,"Invalid options. Destructive mode requires --delete --detached-confirmed.\n");return 2;
    }
    int fd=pin_get(path);
    if(fd<0){perror("open pinned flow map");return 1;}
    struct bpf_map_info m={0};
    if(info_get(fd,&m)<0||m.type!=BPF_MAP_TYPE_HASH||m.key_size!=sizeof(struct flow_key)||m.value_size!=sizeof(struct flow_state)){
        fprintf(stderr,"Flow map layout mismatch\n");close(fd);return 1;
    }
    struct flow_key *keys=calloc(m.max_entries,sizeof(*keys));
    struct flow_state *state=calloc(1,sizeof(*state));
    if(!keys||!state){perror("allocation");free(keys);free(state);close(fd);return 1;}
    unsigned count=0;
    struct flow_key prev={0},next={0};
    const struct flow_key *cursor=NULL;
    while(count<m.max_entries && next_key(fd,cursor,&next)==0){
        keys[count++]=next;prev=next;cursor=&prev;
    }
    if(errno!=ENOENT&&count<m.max_entries){perror("enumerate flow keys");free(keys);free(state);close(fd);return 1;}
    struct timespec now_ts;
    if(clock_gettime(CLOCK_MONOTONIC,&now_ts)!=0){perror("clock_gettime");free(keys);free(state);close(fd);return 1;}
    uint64_t now=(uint64_t)now_ts.tv_sec*1000000000ULL+(uint64_t)now_ts.tv_nsec;
    unsigned stale=0,removed=0,errors=0,partial_flows=0,partial_packets=0,protected_flows=0;
    for(unsigned i=0;i<count;i++){
        if(lookup(fd,&keys[i],state)<0) {if(errno!=ENOENT){perror("lookup flow");errors++;}continue;}
        if(flow_gc_expired(state->last_seen_ns,now,seconds)){
            ++stale;
            if(flow_gc_has_partial(state)) {
                ++partial_flows;
                partial_packets += state->acc.filled;
                if(apply && !allow_partial) { ++protected_flows; continue; }
            }
            if(apply){if(delete_key(fd,&keys[i])==0)++removed;else if(errno!=ENOENT){perror("delete flow");errors++;}}
        }
    }
    fprintf(stderr,"scanned=%u stale=%u removed=%u mode=%s errors=%u partial_flows=%u partial_packets=%u protected_partial=%u\n",
            count,stale,removed,apply?"DETACHED_ONLY_DELETE":"DRY_RUN",errors,
            partial_flows,partial_packets,protected_flows);
    if(partial_flows && apply && allow_partial && removed)
        fprintf(stderr,"NOTICE: Some deleted stale flows had incomplete windows; see partial_flows/partial_packets.\n");
    if(protected_flows)
        fprintf(stderr,"REFUSED: %u incomplete stale flow(s) retained; use --allow-partial-discard only after confirming offline-policy loss.\n",protected_flows);
    free(keys);free(state);close(fd);return errors?1:(protected_flows?3:0);
}

// SPDX-License-Identifier: GPL-2.0
/* Online GC producer: enqueue candidate keys. Only XDP deletes live states.
 * It is explicitly safe for XDP to be attached and processing packets.
 * The kernel rechecks expiration under per-state spinlock before deletion.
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
#include "flow_gc_live_policy.h"

static int bpf_sys(enum bpf_cmd cmd,union bpf_attr *a){return (int)syscall(__NR_bpf,cmd,a,sizeof(*a));}
static int open_pin(const char *path){union bpf_attr a={0};a.pathname=(uintptr_t)path;return bpf_sys(BPF_OBJ_GET,&a);}
static int get_info(int fd,struct bpf_map_info *info){union bpf_attr a={0};a.info.bpf_fd=fd;a.info.info=(uintptr_t)info;a.info.info_len=sizeof(*info);return bpf_sys(BPF_OBJ_GET_INFO_BY_FD,&a);}
static int get_next(int fd,const struct flow_key *key,struct flow_key *next){union bpf_attr a={0};a.map_fd=fd;a.key=(uintptr_t)key;a.next_key=(uintptr_t)next;return bpf_sys(BPF_MAP_GET_NEXT_KEY,&a);}
static int get_state(int fd,const struct flow_key *key,struct flow_state *v){union bpf_attr a={0};a.map_fd=fd;a.key=(uintptr_t)key;a.value=(uintptr_t)v;a.flags=BPF_F_LOCK;return bpf_sys(BPF_MAP_LOOKUP_ELEM,&a);}
static int get_config(int fd,struct flow_runtime_config *v){uint32_t k=0;union bpf_attr a={0};a.map_fd=fd;a.key=(uintptr_t)&k;a.value=(uintptr_t)v;return bpf_sys(BPF_MAP_LOOKUP_ELEM,&a);}
static int enqueue(int fd,const struct flow_key *key){union bpf_attr a={0};a.map_fd=fd;a.key=0;a.value=(uintptr_t)key;a.flags=BPF_ANY;return bpf_sys(BPF_MAP_UPDATE_ELEM,&a);}

int main(int argc,char **argv) {
    const char *state_path=NULL,*queue_path=NULL,*cfg_path=NULL;
    unsigned max_queue=0, match_port=0;
    int submit=0;
    for(int i=1;i<argc;++i) {
        if(!strcmp(argv[i],"--states")&&i+1<argc) state_path=argv[++i];
        else if(!strcmp(argv[i],"--queue")&&i+1<argc) queue_path=argv[++i];
        else if(!strcmp(argv[i],"--config")&&i+1<argc) cfg_path=argv[++i];
        else if(!strcmp(argv[i],"--enqueue"))submit=1;
        else if(!strcmp(argv[i],"--match-port")&&i+1<argc) {
            char *end=NULL;errno=0;
            unsigned long k=strtoul(argv[++i],&end,10);
            if(errno||!argv[i][0]||*end||k<1||k>65535){fprintf(stderr,"Invalid --match-port\n");return 2;}
            match_port=(unsigned)k;
        }
        else if(!strcmp(argv[i],"--max-requests")&&i+1<argc) {
            char *end=NULL;errno=0;
            unsigned long k=strtoul(argv[++i],&end,10);
            if(errno||!argv[i][0]||*end||k<1||k>65536){fprintf(stderr,"Invalid --max-requests\n");return 2;}
            max_queue=(unsigned)k;
        } else {
            fprintf(stderr,"Usage: %s --states PIN --queue PIN --config PIN [--enqueue] [--max-requests N] [--match-port P]\n",argv[0]);
            return 2;
        }
    }
    if(!state_path||!queue_path||!cfg_path){fprintf(stderr,"--states, --queue, --config required\n");return 2;}
    int states=open_pin(state_path),queue=open_pin(queue_path),config=open_pin(cfg_path);
    if(states<0||queue<0||config<0){perror("open pinned map");return 1;}
    struct bpf_map_info si={0},qi={0},ci={0};
    if(get_info(states,&si)<0||get_info(queue,&qi)<0||get_info(config,&ci)<0||
       si.type!=BPF_MAP_TYPE_HASH||si.key_size!=sizeof(struct flow_key)||
       si.value_size!=sizeof(struct flow_state)||si.max_entries==0||
       qi.type!=BPF_MAP_TYPE_QUEUE||qi.key_size!=0||
       qi.value_size!=sizeof(struct flow_key)||qi.max_entries==0||
       ci.type!=BPF_MAP_TYPE_ARRAY||ci.key_size!=sizeof(uint32_t)||
       ci.value_size!=sizeof(struct flow_runtime_config)) {
        fprintf(stderr,"Incompatible pinned maps (v1.6 requires freshly loaded maps)\n");return 1;
    }
    struct flow_runtime_config cfg={0};
    if(get_config(config,&cfg)<0||cfg.idle_timeout_sec==0||cfg.idle_timeout_sec>86400||
       cfg.gc_allow_partial_discard>1){
        fprintf(stderr,"Online GC needs configured idle-sec 1..86400 and valid partial policy\n");return 2;
    }
    if(!max_queue||max_queue>qi.max_entries)max_queue=qi.max_entries;
    struct flow_key *keys=calloc(si.max_entries,sizeof(*keys));
    struct flow_state *v=calloc(1,sizeof(*v));
    if(!keys||!v){perror("calloc");return 1;}
    size_t count=0;
    struct flow_key prev={0},next={0};
    const struct flow_key *cursor=NULL;
    /* Snapshot keys first; individual lookups can fail as XDP changes map. */
    for(;count<si.max_entries;) {
        if(get_next(states,cursor,&next)<0){if(errno!=ENOENT){perror("enumerate map");return 1;}break;}
        keys[count++]=next;prev=next;cursor=&prev;
    }
    struct timespec ts;
    if(clock_gettime(CLOCK_MONOTONIC,&ts)<0){perror("CLOCK_MONOTONIC");return 1;}
    uint64_t now=(uint64_t)ts.tv_sec*1000000000ULL+(uint64_t)ts.tv_nsec;
    unsigned candidates=0,queued=0,protected_partial=0,queue_full=0,vanished=0,errors=0;
    for(size_t i=0;i<count;++i) {
        if(match_port && keys[i].a.port != match_port && keys[i].b.port != match_port)
            continue;
        if(get_state(states,&keys[i],v)<0) {
            if(errno==ENOENT){vanished++;continue;}
            perror("lookup flow");errors++;continue;
        }
        __u32 decision=flow_gc_decide(v->last_seen_ns,now,cfg.idle_timeout_sec,
                                     v->acc.filled,cfg.gc_allow_partial_discard,v->gc_retiring);
        if(decision==FLOW_GC_KEEP_PARTIAL){protected_partial++;continue;}
        if(decision!=FLOW_GC_RETIRE)continue;
        candidates++;
        if(!submit||queued>=max_queue)continue;
        if(enqueue(queue,&keys[i])==0)queued++;
        else if(errno==E2BIG||errno==ENOSPC){queue_full++;break;}
        else {perror("enqueue BPF_QUEUE");errors++;break;}
    }
    printf("scanned=%zu stale_candidates=%u queued=%u protected_partial=%u queue_full=%u vanished=%u errors=%u mode=%s idle_sec=%u allow_partial=%u\n",
           count,candidates,queued,protected_partial,queue_full,vanished,errors,
           submit?"ENQUEUE_ONLY":"DRY_RUN",cfg.idle_timeout_sec,cfg.gc_allow_partial_discard);
    if(queue_full)fprintf(stderr,"WARNING: GC request queue full; retry a later scan after XDP drains requests\n");
    if(submit && queued)fprintf(stderr,"NOTICE: Queued keys are candidates only. XDP rechecks staleness before deleting.\n");
    free(v);free(keys);close(states);close(queue);close(config);
    return errors?1:0;
}

// SPDX-License-Identifier: GPL-2.0
/* Flow state occupancy: read-only enumeration of a pinned BPF hash.
 * No keys are removed and counts are a best-effort snapshot under updates.
 */
#define _GNU_SOURCE
#include <linux/bpf.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "flow_state_internal.h"
#include "delivery_pressure.h"

static int bpf_sys(enum bpf_cmd cmd, union bpf_attr *a) {
    return (int)syscall(__NR_bpf, cmd, a, sizeof(*a));
}
static int pinned_open(const char *path) {
    union bpf_attr a={0}; a.pathname=(__u64)(uintptr_t)path;
    return bpf_sys(BPF_OBJ_GET,&a);
}
static int map_info(int fd, struct bpf_map_info *info) {
    union bpf_attr a={0}; a.info.bpf_fd=(__u32)fd;
    a.info.info_len=sizeof(*info); a.info.info=(__u64)(uintptr_t)info;
    return bpf_sys(BPF_OBJ_GET_INFO_BY_FD,&a);
}
static int map_next(int fd, const struct flow_key *cursor, struct flow_key *next) {
    union bpf_attr a={0}; a.map_fd=(__u32)fd;
    a.key=(__u64)(uintptr_t)cursor;
    a.next_key=(__u64)(uintptr_t)next;
    return bpf_sys(BPF_MAP_GET_NEXT_KEY,&a);
}
int main(int argc, char **argv) {
    const char *path=NULL; unsigned warn=80; int fail=0;
    for(int i=1;i<argc;i++) {
        if(!strcmp(argv[i],"--map") && i+1<argc) path=argv[++i];
        else if(!strcmp(argv[i],"--warn-percent") && i+1<argc) {
            char *end=NULL; errno=0;
            unsigned long v=strtoul(argv[++i],&end,10);
            if(errno || !*argv[i] || *end || v>100) {
                fprintf(stderr,"Invalid warning threshold\n");return 2;
            }
            warn=(unsigned)v;
        } else if(!strcmp(argv[i],"--fail-on-warning")) fail=1;
        else {
            fprintf(stderr,"Usage: %s --map FLOW_STATES [--warn-percent 80] [--fail-on-warning]\n",argv[0]);
            return 2;
        }
    }
    if(!path){fprintf(stderr,"--map required\n");return 2;}
    int fd=pinned_open(path);
    if(fd<0){perror("open flow map");return 1;}
    struct bpf_map_info info={0};
    if(map_info(fd,&info)<0 || info.type!=BPF_MAP_TYPE_HASH ||
       info.key_size!=sizeof(struct flow_key) ||
       info.value_size!=sizeof(struct flow_state) || !info.max_entries) {
        fprintf(stderr,"Invalid flow map type or ABI\n");close(fd);return 1;
    }
    struct flow_key prev={0},next={0};
    const struct flow_key *cursor=NULL;
    uint64_t used=0;
    while(used<info.max_entries) {
        if(map_next(fd,cursor,&next)<0) {
            if(errno==ENOENT) break;
            perror("enumerate flows");close(fd);return 1;
        }
        ++used;prev=next;cursor=&prev;
    }
    const unsigned percent=delivery_pressure_percent(used,info.max_entries);
    const int warning=delivery_pressure_warning(used,info.max_entries,warn);
    printf("flows_active=%" PRIu64 "\nflow_capacity=%u\noccupancy_percent=%u\npressure_warning=%d\n",
           used,info.max_entries,percent,warning);
    if(warning) fprintf(stderr,"WARNING: flow_states is %u%% full; run flow_gc_live --enqueue (or quiescent maintenance)\n",percent);
    close(fd);
    return warning&&fail?3:0;
}

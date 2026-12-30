// SPDX-License-Identifier: GPL-2.0
/* Best-effort pending window-map occupancy and pressure alarm.
 * This is a snapshot while producers may be concurrently updating the map.
 * windows_lost is an independent XDP metric read with flow_status.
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
#include "flow_contract.h"
#include "delivery_pressure.h"
static int call_bpf(enum bpf_cmd cmd,union bpf_attr *a){return (int)syscall(__NR_bpf,cmd,a,sizeof(*a));}
int main(int argc,char **argv) {
    const char *path=NULL;unsigned warn=80;int fail_on_warning=0;
    for(int i=1;i<argc;i++) {
        if(!strcmp(argv[i],"--map") && i+1<argc)path=argv[++i];
        else if(!strcmp(argv[i],"--warn-percent") && i+1<argc) {
            char *end;errno=0;unsigned long v=strtoul(argv[++i],&end,10);
            if(errno||!*argv[i]||*end||v>100){fprintf(stderr,"invalid warn threshold\n");return 2;}
            warn=(unsigned)v;
        } else if(!strcmp(argv[i],"--fail-on-warning"))fail_on_warning=1;
        else {fprintf(stderr,"Usage: %s --map FLOW_WINDOWS [--warn-percent 80] [--fail-on-warning]\n",argv[0]);return 2;}
    }
    if(!path){fprintf(stderr,"--map required\n");return 2;}
    union bpf_attr a={0};a.pathname=(uint64_t)(uintptr_t)path;
    int fd=call_bpf(BPF_OBJ_GET,&a);
    if(fd<0){perror("open pending map");return 1;}
    struct bpf_map_info info={0};memset(&a,0,sizeof(a));
    a.info.bpf_fd=fd;a.info.info_len=sizeof(info);a.info.info=(uint64_t)(uintptr_t)&info;
    if(call_bpf(BPF_OBJ_GET_INFO_BY_FD,&a)<0 || info.type!=BPF_MAP_TYPE_HASH ||
       info.key_size!=sizeof(struct flow_window_key) ||
       info.value_size!=sizeof(struct flow_window_record)) {
        fprintf(stderr,"pending window map ABI mismatch\n");close(fd);return 1;
    }
    uint64_t count=0;
    struct flow_window_key previous={}, next={};
    struct flow_window_key *p=NULL;
    while(count<info.max_entries) {
        memset(&a,0,sizeof(a));a.map_fd=(uint32_t)fd;
        a.key=(uint64_t)(uintptr_t)p;a.next_key=(uint64_t)(uintptr_t)&next;
        if(call_bpf(BPF_MAP_GET_NEXT_KEY,&a)<0){
            if(errno!=ENOENT){perror("iterate pending");close(fd);return 1;}
            break;
        }
        ++count;previous=next;p=&previous;
    }
    unsigned pct=delivery_pressure_percent(count,info.max_entries);
    int warning=delivery_pressure_warning(count,info.max_entries,warn);
    printf("pending=%" PRIu64 "\ncapacity=%u\noccupancy_percent=%u\npressure_warning=%d\n",
           count,info.max_entries,pct,warning);
    if(warning)fprintf(stderr,"WARNING queue at %u%% (threshold %u%%); XDP cannot block: check windows_lost\n",pct,warn);
    close(fd);
    return warning&&fail_on_warning?3:0;
}

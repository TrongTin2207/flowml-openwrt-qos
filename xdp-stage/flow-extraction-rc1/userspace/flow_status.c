// SPDX-License-Identifier: GPL-2.0
/* Aggregate per-CPU XDP collector counters. */
#define _GNU_SOURCE
#include <linux/bpf.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "flow_contract.h"
#include "flow_stats_aggregate.h"
/* BPF_MAP_TYPE_PERCPU_* uses the number of POSSIBLE CPUs, not the
 * configured/online CPU count. The latter may underallocate and corrupt memory.
 * Linux /sys/devices/system/cpu/possible uses a comma-separated CPU list.
 */
static long possible_cpu_count(void)
{
    FILE *f=fopen("/sys/devices/system/cpu/possible", "r");
    if(!f){perror("cpu possible sysfs");return -1;}
    char line[8192];
    if(!fgets(line,sizeof(line),f)){perror("cpu possible sysfs read");fclose(f);return -1;}
    fclose(f);
    long count=0;
    const char *p=line;
    while(*p){
        while(*p==' '||*p=='\t')++p;
        if(*p=='\0'||*p=='\n')break;
        errno=0;
        char *end;
        long first=strtol(p,&end,10);
        if(errno||end==p||first<0||first>1048576){fprintf(stderr,"invalid CPU possible list: %s",line);return -1;}
        p=end;
        long last=first;
        if(*p=='-'){
            ++p;
            errno=0;
            last=strtol(p,&end,10);
            if(errno||end==p||last<first||last>1048576){fprintf(stderr,"invalid CPU possible range: %s",line);return -1;}
            p=end;
        }
        count+=last-first+1;
        if(count>1048576){fprintf(stderr,"too many possible CPUs\n");return -1;}
        while(*p==' '||*p=='\t')++p;
        if(*p==','){++p;continue;}
        if(*p=='\n'||*p=='\0')break;
        fprintf(stderr,"invalid CPU possible separator: %s",line);return -1;
    }
    if(count<1||count>8192){fprintf(stderr,"unsupported possible CPU count: %ld\n",count);return -1;}
    return count;
}

static int bpf_call(enum bpf_cmd cmd,union bpf_attr *a){return (int)syscall(__NR_bpf,cmd,a,sizeof(*a));}
int main(int argc,char **argv)
{
    if(argc!=3||strcmp(argv[1],"--map")){fprintf(stderr,"Usage: %s --map PINNED_FLOW_STATS\n",argv[0]);return 2;}
    union bpf_attr a={0};a.pathname=(uintptr_t)argv[2];
    int fd=bpf_call(BPF_OBJ_GET,&a);
    if(fd<0){perror("open map");return 1;}
    struct bpf_map_info info={0};
    memset(&a,0,sizeof(a));a.info.bpf_fd=fd;a.info.info=(uintptr_t)&info;a.info.info_len=sizeof(info);
    if(bpf_call(BPF_OBJ_GET_INFO_BY_FD,&a)<0||info.type!=BPF_MAP_TYPE_PERCPU_ARRAY||info.value_size!=sizeof(struct flow_metrics)){
        fprintf(stderr,"flow_stats ABI mismatch\n");close(fd);return 1;
    }
    long cpus=possible_cpu_count();
    long configured_cpus=sysconf(_SC_NPROCESSORS_CONF);
    fprintf(stderr,"flow_status cpu_possible=%ld cpu_configured=%ld map_value_size=%u\n",cpus,configured_cpus,info.value_size);
    if(cpus<=0||cpus>4096){fprintf(stderr,"bad CPU count\n");close(fd);return 1;}
    size_t stride=(sizeof(struct flow_metrics)+7U)&~7U;
    void *values=calloc((size_t)cpus,stride);
    if(!values){perror("calloc");close(fd);return 1;}
    uint32_t key=0;
    memset(&a,0,sizeof(a));a.map_fd=fd;a.key=(uintptr_t)&key;a.value=(uintptr_t)values;
    if(bpf_call(BPF_MAP_LOOKUP_ELEM,&a)<0){perror("BPF_MAP_LOOKUP_ELEM");free(values);close(fd);return 1;}
    struct flow_metrics agg = flow_metrics_sum_percpu(values, (size_t)cpus, stride);
#define OUT(F) printf(#F "=%llu\n",(unsigned long long)agg.F)
    OUT(seen);OUT(parsed);OUT(skipped);OUT(flows_created);OUT(flow_map_failures);
    OUT(windows_ready);OUT(windows_lost);OUT(timestamp_regressions);
    OUT(flow_rollovers);OUT(partial_windows_discarded);OUT(n_changes);
    OUT(gc_requests_processed);OUT(gc_deleted);OUT(gc_not_expired);
    OUT(gc_partial_protected);OUT(gc_missing);OUT(gc_delete_errors);
    OUT(gc_packet_bypassed);OUT(gc_partial_flows_discarded);
    OUT(gc_partial_packets_discarded);OUT(partial_rollover_packets_discarded);
#undef OUT
    free(values);close(fd);return 0;
}

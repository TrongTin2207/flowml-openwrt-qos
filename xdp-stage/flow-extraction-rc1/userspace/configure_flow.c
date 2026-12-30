// SPDX-License-Identifier: GPL-2.0
/* Configure the pinned flow_config map BEFORE attaching the XDP program. */
#define _GNU_SOURCE
#include <linux/bpf.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <arpa/inet.h>
#include <limits.h>
#include "flow_contract.h"

static int bpf_sys(enum bpf_cmd command,union bpf_attr *a)
{
    return (int)syscall(__NR_bpf,command,a,sizeof(*a));
}
static int parse_bound(const char *text,unsigned max,unsigned *out) {
    if(!text || !*text || text[0]=='-')return -1;
    char *end=NULL;
    errno=0;
    unsigned long v=strtoul(text,&end,10);
    if(errno || !end || *end || v>max)return -1;
    *out=(unsigned)v;
    return 0;
}
static int parse_lan(const char *text,__u32 *net,__u32 *mask) {
    if(!text || strlen(text)>40) return -1;
    char buf[48];snprintf(buf,sizeof(buf),"%s",text);
    char *slash=strchr(buf,'/');
    if(!slash || strchr(slash+1,'/'))return -1;
    *slash++='\0';
    unsigned bits=0;
    if(parse_bound(slash,32,&bits)!=0 || bits==0)return -1;
    struct in_addr addr;
    if(inet_pton(AF_INET,buf,&addr)!=1)return -1;
    __u32 host_mask = bits==32 ? 0xffffffffU : (~0U << (32U-bits));
    *mask=htonl(host_mask);
    *net=addr.s_addr & *mask;
    return 0;
}
int main(int argc,char **argv)
{
    const char *path=NULL,*lan_cidr=NULL;
    unsigned n=0,lenmode=0,dns=0,idle=0,active=0,gc_partial=0;
    int bad=0;
    for(int i=1;i<argc;i++){
        const char *option=argv[i];
        if(!strcmp(option,"--map") && i+1<argc) path=argv[++i];
        else if(!strcmp(option,"--n")&&i+1<argc) bad|=parse_bound(argv[++i],128,&n);
        else if(!strcmp(option,"--length-mode")&&i+1<argc){
            const char *mode=argv[++i];
            if(!strcmp(mode,"l2"))lenmode=0;
            else if(!strcmp(mode,"ipv4"))lenmode=1;
            else bad=1;
        }
        else if(!strcmp(option,"--exclude-dns")&&i+1<argc) bad|=parse_bound(argv[++i],1,&dns);
        else if(!strcmp(option,"--idle-sec")&&i+1<argc) bad|=parse_bound(argv[++i],86400,&idle);
        else if(!strcmp(option,"--active-sec")&&i+1<argc) bad|=parse_bound(argv[++i],86400,&active);
        else if(!strcmp(option,"--gc-allow-partial-discard")&&i+1<argc) bad|=parse_bound(argv[++i],1,&gc_partial);
        else if(!strcmp(option,"--lan-cidr")&&i+1<argc) lan_cidr=argv[++i];
        else bad=1;
    }
    __u32 lan_net=0,lan_mask=0;
    if(lan_cidr && parse_lan(lan_cidr,&lan_net,&lan_mask)!=0)bad=1;
    if(!path||!(n==8||n==16||n==32||n==64||n==128)||bad) {
        fprintf(stderr,"Usage: %s --map PIN --n {8,16,32,64,128} "
          "[--length-mode l2|ipv4] [--exclude-dns 0|1] "
          "[--idle-sec 0..86400] [--active-sec 0..86400] "
          "[--gc-allow-partial-discard 0|1] "
          "[--lan-cidr 192.168.180.0/24]\n",argv[0]);return 2;
    }
    union bpf_attr a={0};
    a.pathname=(uint64_t)(uintptr_t)path;
    int fd=bpf_sys(BPF_OBJ_GET,&a);
    if(fd<0){perror("BPF_OBJ_GET");return 1;}
    struct bpf_map_info info={0};
    memset(&a,0,sizeof(a));
    a.info.bpf_fd=(uint32_t)fd;
    a.info.info_len=sizeof(info);
    a.info.info=(uint64_t)(uintptr_t)&info;
    if(bpf_sys(BPF_OBJ_GET_INFO_BY_FD,&a)<0 ||
       info.type!=BPF_MAP_TYPE_ARRAY ||
       info.key_size!=sizeof(uint32_t) ||
       info.value_size!=sizeof(struct flow_runtime_config)){
        fprintf(stderr,"Config map ABI mismatch\n");close(fd);return 1;
    }
    uint32_t zero=0;
    struct flow_runtime_config cfg={.n=n,.length_mode=lenmode,.exclude_dns=dns,
       .idle_timeout_sec=idle,.active_timeout_sec=active,
       .gc_allow_partial_discard=gc_partial,.direction_mode=lan_cidr?1U:0U,
       .lan_net_be=lan_net,.lan_mask_be=lan_mask};
    memset(&a,0,sizeof(a));
    a.map_fd=(uint32_t)fd;
    a.key=(uint64_t)(uintptr_t)&zero;
    a.value=(uint64_t)(uintptr_t)&cfg;
    a.flags=BPF_ANY;
    if(bpf_sys(BPF_MAP_UPDATE_ELEM,&a)<0){perror("BPF_MAP_UPDATE_ELEM");close(fd);return 1;}
    printf("Configured N=%u length=%s exclude_dns=%u idle_sec=%u active_sec=%u "
           "gc_allow_partial_discard=%u direction=%s\n",n,lenmode?"ipv4":"l2",
           dns,idle,active,gc_partial,lan_cidr?lan_cidr:"legacy_prefixes");
    close(fd);return 0;
}

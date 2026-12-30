#include <arpa/inet.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>
#include "flow_contract.h"
#include "window_csv.h"

static uint32_t ip(const char *s)
{
    struct in_addr a;
    assert(inet_pton(AF_INET,s,&a)==1);
    return a.s_addr;
}
static void test_key(void)
{
    struct flow_key a={0},b={0},diff_port={0},diff_proto={0};
    flow_canonical_key(&a,ip("192.168.1.23"),53534,ip("8.8.8.8"),443,6);
    flow_canonical_key(&b,ip("8.8.8.8"),443,ip("192.168.1.23"),53534,6);
    assert(memcmp(&a,&b,sizeof(a))==0);
    flow_canonical_key(&diff_port,ip("192.168.1.23"),53535,ip("8.8.8.8"),443,6);
    flow_canonical_key(&diff_proto,ip("192.168.1.23"),53534,ip("8.8.8.8"),443,17);
    assert(memcmp(&a,&diff_port,sizeof(a))!=0);
    assert(memcmp(&a,&diff_proto,sizeof(a))!=0);
    assert(csv_flow_id(&a)==csv_flow_id(&b));
    printf("PASS canonical bidirectional 5-tuple, port/protocol separation\n");
}
static void test_dir(void)
{
    assert(flow_documented_direction(ip("192.168.101.99"))==1);
    assert(flow_documented_direction(ip("10.99.2.10"))==1);
    assert(flow_documented_direction(ip("172.220.1.1"))==1); /* documented text prefix */
    assert(flow_documented_direction(ip("8.8.4.4"))==0);
    struct flow_runtime_config cfg={.direction_mode=1,
        .lan_net_be=ip("192.168.180.0"), .lan_mask_be=ip("255.255.255.0")};
    assert(flow_packet_direction(ip("192.168.180.245"),&cfg)==1);
    assert(flow_packet_direction(ip("192.168.181.10"),&cfg)==0);
    assert(flow_packet_direction(ip("172.220.1.1"),&cfg)==0);
    assert(flow_packet_direction(ip("192.168.180.245"),NULL)==1);
    printf("PASS legacy and configured LAN CIDR direction matching\n");
}
static void test_windows(void)
{
    unsigned sizes[]={8,16,32,64,128};
    for(unsigned k=0;k<5;++k){
        unsigned n=sizes[k];
        struct flow_accumulator *a=calloc(1,sizeof(*a));
        assert(a);
        unsigned windows=0;
        for(unsigned i=0;i<3*n+n/2;++i){
            struct flow_packet p={.ts_ns=(uint64_t)(i+1)*1500,.len_bytes=100+i,.direction=(i%2)};
            int ret=flow_push(a,&p,n);
            assert(ret>=0);
            if(ret==1){
                assert(a->filled==n);
                assert(a->packets[0].len_bytes==100+windows*n);
                flow_advance_window(a);
                ++windows;
                assert(a->next_window_index==windows);
            }
        }
        assert(windows==3);
        assert(a->filled==n/2);
        assert(a->packets_seen==3*n+n/2);
        free(a);
    }
    printf("PASS all five N sizes, 3 completed windows + trailing remainder\n");
}
static void test_copy_n_packets(void)
{
    const unsigned sizes[]={8,16,32,64,128};
    struct flow_packet *src=calloc(FLOW_MAX_N,sizeof(*src));
    struct flow_packet *dst=calloc(FLOW_MAX_N,sizeof(*dst));
    assert(src && dst);
    for (unsigned j=0;j<FLOW_MAX_N;++j) {
        src[j].ts_ns=(uint64_t)(j+1)*1000000ULL;
        src[j].len_bytes=1000+j;
        src[j].ipv4_len_bytes=(uint16_t)(400+j);
        src[j].direction=(uint8_t)(j%2);
        src[j].reserved=(uint8_t)j;
    }
    for (unsigned k=0;k<sizeof(sizes)/sizeof(sizes[0]);++k) {
        unsigned n=sizes[k];
        memset(dst,0xA5,FLOW_MAX_N*sizeof(*dst));
        flow_copy_n_packets(dst,src,n);
        assert(memcmp(dst,src,n*sizeof(*src))==0);
        for (unsigned j=n;j<FLOW_MAX_N;++j) {
            const unsigned char *b=(const unsigned char *)&dst[j];
            for (size_t v=0;v<sizeof(dst[j]);++v) assert(b[v]==0xA5);
        }
    }
    free(src);free(dst);
    printf("PASS bounded packet copy for all five N values; trailing slots unchanged\n");
}
static void test_rollover(void)
{
    const uint64_t S=UINT64_C(1000000000);
    assert(flow_needs_rollover(0,0,3*S,0,8,0,0));
    assert(!flow_needs_rollover(S,3*S,4*S,8,8,1,10)); /* strict > */
    assert(flow_needs_rollover(S,3*S,5*S,8,8,1,10));
    assert(flow_needs_rollover(S,3*S,12*S,8,8,0,10));
    assert(flow_needs_rollover(S,3*S,4*S,8,16,0,0));
    assert(!flow_needs_rollover(S,3*S,4*S,8,8,0,0));
    struct flow_accumulator *a=calloc(1,sizeof(*a));
    assert(a);
    a->packets_seen=40;a->filled=3;a->next_window_index=4;
    flow_reset_accumulator(a);
    assert(a->packets_seen==0 && a->filled==0 && a->next_window_index==0);
    free(a);
    struct flow_window_key k={0};
    flow_canonical_key(&k.flow,ip("192.168.1.10"),5010,ip("8.8.8.8"),443,17);
    k.segment_started_ns=S;
    uint64_t before=csv_generation_flow_id(&k);
    k.segment_started_ns=2*S;
    assert(csv_generation_flow_id(&k)!=before);
    printf("PASS configurable strict timeouts, window-size rollover and generation flow IDs\n");
}
static void test_csv(const char *output)
{
    struct flow_window_key key={0};
    struct flow_window_record *v=calloc(1,sizeof(*v));
    assert(v);
    flow_canonical_key(&key.flow,ip("192.168.1.3"),5566,ip("9.9.9.9"),443,6);
    key.segment_started_ns=UINT64_C(1234000000000);
    FILE *f=fopen(output,"w");assert(f);
    assert(csv_header(f,8)==0);
    for(unsigned w=0;w<2;++w){
        key.index=w;
        v->version=FLOW_ABI_VERSION;v->n=8;
        v->observed_packets=(w+1)*8;
        for(unsigned i=0;i<8;++i){
            v->packets[i].len_bytes=400+w*8+i;
            v->packets[i].direction=(i%2);
            v->packets[i].ts_ns=1234000000000ULL +
                ((uint64_t)(w*8+i)*1500ULL);
        }
        assert(csv_record(f,"TEST",&key,v,8)==0);
    }
    assert(csv_record(f,"TEST",&key,v,64)<0); /* mismatch rejected */
    fclose(f);
    free(v);
    printf("PASS CSV formatting and contract validation\n");
}
int main(int argc,char **argv)
{
    assert(sizeof(struct flow_key)==24);
    assert(sizeof(struct flow_packet)==16);
    test_key();test_dir();test_windows();test_copy_n_packets();test_rollover();
    test_csv(argc>1?argv[1]:"/tmp/flow_window_test.csv");
    puts("ALL C HOST TESTS PASS");
    return 0;
}

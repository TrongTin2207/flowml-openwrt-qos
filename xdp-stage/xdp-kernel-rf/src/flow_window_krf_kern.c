// SPDX-License-Identifier: GPL-2.0
/* Observe-only Flow Window Collector, BIDIRECTIONAL variant.
 * Derived from src/xdp_flow_window_kern.c (Final RC1). Same maps, same ABI,
 * same window/GC logic; adds a second entry point for TC egress so that a
 * router can observe BOTH directions at its LAN port (pre-NAT addresses):
 *   - xdp_flow_window : XDP (generic) on the LAN port, ingress = uplink
 *   - tc_flow_window  : TC clsact egress on the SAME LAN port = downlink,
 *                       after de-NAT, so the canonical flow key matches.
 * Build -DFLOW_NO_XDP to get a TC-only object that is loaded AFTER the
 * proven RC1 XDP object and REUSES its pinned maps (see load_tc_pins.sh).
 * Observe-only:
 * XDP_PASS / TC_ACT_OK always.
 *
 * v2 (first-window-only, default): once window 0 of a flow has been emitted,
 * the state is marked first_window_done. Later packets only refresh
 * last_seen_ns: no idle/active rollover, no further windows. This prevents a
 * second "window 0" after a pause (or after ECM acceleration hides uplink
 * packets) from re-labelling a flow. The state is freed only by GC.
 * Build -DFLOW_ALL_WINDOWS to restore RC1 behaviour.
 *
 * v3 (no TC): TC on the VLAN port makes Qualcomm ECM choose SFE instead of
 * PPE (measured). The downlink is therefore observed by a SECOND XDP program
 * on the WAN port ingress (before de-NAT), built with -DFLOW_WAN_SIDE:
 *   - LAN XDP (uplink): when it creates a flow, it records
 *     flow_nat_index[{proto, remote ip, remote port, client port}] = client ip
 *   - WAN XDP (downlink): looks up {proto, src ip, src port, dst port} and
 *     rewrites the destination to the client ip, so the canonical flow key is
 *     the same pre-NAT key the LAN side uses. Miss -> packet ignored.
 * Assumption (same as qos_wan_ports): NAT keeps the client source port.
 */
#include <linux/bpf.h>
#include <linux/in.h>
#include <linux/if_ether.h>
#include <linux/ip.h>
#include <linux/tcp.h>
#include <linux/udp.h>
#include <linux/pkt_cls.h>
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_endian.h>
#include "flow_contract.h"

#ifndef ETH_P_8021Q
#define ETH_P_8021Q 0x8100
#endif
#ifndef ETH_P_8021AD
#define ETH_P_8021AD 0x88a8
#endif
#ifndef IP_MF
#define IP_MF 0x2000
#endif
#ifndef IP_OFFSET
#define IP_OFFSET 0x1fff
#endif
struct vlan_header {
    __be16 tci;
    __be16 proto;
};
#include "flow_state_internal.h"
#include "flow_gc_live_policy.h"
#include "rf_kern.h"

/* Ket qua phan loai trong kernel: khoa = flow_key chuan hoa (giong policy_map), gia tri = rf_result. */
struct {
    __uint(type, BPF_MAP_TYPE_LRU_HASH);
    __uint(max_entries, 4096);
    __type(key, struct flow_key);
    __type(value, struct rf_result);
} flow_class SEC(".maps");
_Static_assert(sizeof(struct flow_state) == sizeof(struct flow_state_template), "init layout");
_Static_assert(sizeof(struct flow_packet) == 16, "packet ABI");
_Static_assert(sizeof(struct flow_key) == 24, "key ABI");

struct {
    __uint(type, BPF_MAP_TYPE_ARRAY);
    __uint(max_entries, 1);
    __type(key, __u32);
    __type(value, struct flow_runtime_config);
} flow_config SEC(".maps");

/* v3: WAN-side key -> LAN client ip (host order not used; network order). */
struct flow_nat_index_key {
    __u32 remote_ip_be;
    __u16 remote_port;   /* host endian */
    __u16 client_port;   /* host endian, assumed unchanged by NAT */
    __u8  proto;
    __u8  pad[3];
};
_Static_assert(sizeof(struct flow_nat_index_key) == 12, "nat index key ABI");
#ifndef FLOW_NAT_INDEX_CAPACITY
#define FLOW_NAT_INDEX_CAPACITY 4096
#endif
struct {
    __uint(type, BPF_MAP_TYPE_LRU_HASH);
    __uint(max_entries, FLOW_NAT_INDEX_CAPACITY);
    __type(key, struct flow_nat_index_key);
    __type(value, __u32);
} flow_nat_index SEC(".maps");

struct flow_nat_stats {
    __u64 index_written;  /* LAN XDP: new uplink flow recorded */
    __u64 wan_hit;        /* WAN XDP: packet mapped to a LAN flow */
    __u64 wan_miss;       /* WAN XDP: no index entry, packet ignored */
};
struct {
    __uint(type, BPF_MAP_TYPE_PERCPU_ARRAY);
    __uint(max_entries, 1);
    __type(key, __u32);
    __type(value, struct flow_nat_stats);
} flow_nat_stats SEC(".maps");

struct {
    __uint(type, BPF_MAP_TYPE_HASH); /* spin_lock requires a hash map supporting locks */
    __uint(max_entries, FLOW_MAP_CAPACITY);
    __type(key, struct flow_key);
    __type(value, struct flow_state);
} flow_states SEC(".maps");

struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, FLOW_PENDING_CAPACITY);
    __type(key, struct flow_window_key);
    __type(value, struct flow_window_record);
} flow_windows SEC(".maps");

struct {
    __uint(type, BPF_MAP_TYPE_PERCPU_ARRAY);
    __uint(max_entries, 1);
    __type(key, __u32);
    __type(value, struct flow_state_template);
} flow_init_scratch SEC(".maps");

struct {
    __uint(type, BPF_MAP_TYPE_PERCPU_ARRAY);
    __uint(max_entries, 1);
    __type(key, __u32);
    __type(value, struct flow_window_record);
} flow_window_scratch SEC(".maps");

struct {
    __uint(type, BPF_MAP_TYPE_PERCPU_ARRAY);
    __uint(max_entries, 1);
    __type(key, __u32);
    __type(value, struct flow_metrics);
} flow_stats SEC(".maps");

/* Userspace can enqueue candidate keys but MUST NOT delete live states.
 * One request is consumed by XDP per incoming packet; no XDP attach needed
 * for bpftool prog run tests. Requests remain queued if traffic is idle.
 */
struct {
    __uint(type, BPF_MAP_TYPE_QUEUE);
    __uint(max_entries, FLOW_GC_QUEUE_CAPACITY);
    __type(value, struct flow_key);
} flow_gc_requests SEC(".maps");

static __always_inline void increment(__u64 *counter)
{
    if (counter) __sync_fetch_and_add(counter, 1);
}

/* data/end: linear packet bytes starting at the Ethernet header.
 * total_len: full frame length (XDP: end-data; TC: skb->len, which may be
 * larger than the linear part pulled for header parsing). */
static __always_inline int parse_observation(
    void *data, void *end, __u32 total_len,
    struct flow_key *key, struct flow_packet *packet,
    const struct flow_runtime_config *config,
    struct flow_nat_index_key *nat_out, __u32 *client_ip_out)
{
    struct ethhdr *eth=data;
    if ((void *)(eth+1)>end) return -1;
    __be16 etype=eth->h_proto;
    void *cursor=(void *)(eth+1);
    __u32 vlan_bytes=0;
#pragma unroll
    for (int i=0;i<2;i++) {
        if (etype == bpf_htons(ETH_P_8021Q) || etype == bpf_htons(ETH_P_8021AD)) {
            struct vlan_header *v=cursor;
            if ((void *)(v+1)>end) return -1;
            etype=v->proto;
            cursor=(void *)(v+1);
            vlan_bytes+=4;
        }
    }
    if (etype != bpf_htons(ETH_P_IP)) return -1;
    struct iphdr *ip=cursor;
    if ((void *)(ip+1)>end || ip->version != 4 || ip->ihl<5) return -1;
    __u32 ihl=(__u32)ip->ihl*4U;
    if ((void *)ip+ihl>end) return -1;
    __u32 ip_length=(__u32)bpf_ntohs(ip->tot_len);
    /* The BPF verifier may treat byte-swapped tot_len as an unbounded
     * scalar.  Avoid adding it to a packet pointer: compare scalar lengths
     * instead, after the fixed IPv4 header and ihl bounds checks above.
     * This still rejects truncated IPv4 frames. */
    __u32 ip_offset = (__u32)((char *)ip - (char *)data);
    if (ip_offset > total_len) return -1;
    __u32 captured_ipv4_len = total_len - ip_offset;
    if (ip_length < ihl || ip_length > captured_ipv4_len) return -1;
    /* First fragment carrying MF also excluded; subsequent fragments have no ports. */
    if (bpf_ntohs(ip->frag_off) & (IP_MF|IP_OFFSET)) return -1;

    __u16 src_port=0, dst_port=0;
    void *l4=(void *)ip+ihl;
    __u32 l4_len=ip_length-ihl;
    if (ip->protocol==IPPROTO_TCP) {
        struct tcphdr *tcp=l4;
        if (l4_len<sizeof(*tcp) || (void *)(tcp+1)>end) return -1;
        __u32 hlen=(__u32)tcp->doff*4U;
        /* The fixed TCP header was bounds-checked via tcp+1 above.
         * Since the complete IPv4 payload is present, hlen <= l4_len
         * also bounds the TCP options without packet-pointer arithmetic. */
        if (hlen < sizeof(*tcp) || hlen > l4_len) return -1;
        src_port=bpf_ntohs(tcp->source);
        dst_port=bpf_ntohs(tcp->dest);
    } else if(ip->protocol==IPPROTO_UDP) {
        struct udphdr *udp=l4;
        if (l4_len<sizeof(*udp) || (void *)(udp+1)>end) return -1;
        __u32 udp_len=(__u32)bpf_ntohs(udp->len);
        if (udp_len<sizeof(*udp) || udp_len>l4_len) return -1;
        src_port=bpf_ntohs(udp->source);
        dst_port=bpf_ntohs(udp->dest);
    } else return -1;
    if (config && config->exclude_dns && (src_port==53 || dst_port==53)) return -1;
    if ((flow_ip_sort_order(ip->saddr) & 0xf0000000U)==0xe0000000U ||
        (flow_ip_sort_order(ip->daddr) & 0xf0000000U)==0xe0000000U) return -1;
    if (ip->daddr == 0xffffffffU || ip->saddr==0xffffffffU) return -1;

    __u32 dst_ip_be = ip->daddr;
#ifdef FLOW_WAN_SIDE
    {
        __u32 z = 0;
        struct flow_nat_stats *ns = bpf_map_lookup_elem(&flow_nat_stats, &z);
        struct flow_nat_index_key nk = {};
        nk.remote_ip_be = ip->saddr;
        nk.remote_port = src_port;
        nk.client_port = dst_port;
        nk.proto = ip->protocol;
        __u32 *client = bpf_map_lookup_elem(&flow_nat_index, &nk);
        if (!client) { if (ns) ns->wan_miss++; return -1; }
        if (ns) ns->wan_hit++;
        dst_ip_be = *client;   /* undo NAT for the flow key only; packet untouched */
    }
#endif
    flow_canonical_key(key, ip->saddr, src_port, dst_ip_be, dst_port, ip->protocol);
    nat_out->remote_ip_be = ip->daddr;
    nat_out->remote_port = dst_port;
    nat_out->client_port = src_port;
    nat_out->proto = ip->protocol;
    *client_ip_out = ip->saddr;
    packet->len_bytes=total_len-vlan_bytes;
    if(config && config->length_mode == FLOW_MODE_IPV4_LENGTH)
        packet->len_bytes=ip_length;
    packet->ipv4_len_bytes=(__u16)ip_length;
    packet->direction=flow_packet_direction(ip->saddr, config);
    packet->ts_ns=bpf_ktime_get_ns();
    return 0;
}

static __always_inline struct flow_state *get_or_create(
    const struct flow_key *key, struct flow_metrics *m, int *created_out)
{
    struct flow_state *s=bpf_map_lookup_elem(&flow_states, key);
    if(s) return s;
#ifdef FLOW_WAN_SIDE
    /* WAN side never creates flows: a flow exists only if the LAN side saw
     * its first uplink packet (also avoids orphan flows after GC). */
    return 0;
#endif
    __u32 k=0;
    struct flow_state_template *init=bpf_map_lookup_elem(&flow_init_scratch,&k);
    if(!init) { if(m) increment(&m->flow_map_failures); return 0; }
    long created=bpf_map_update_elem(&flow_states,key,init,BPF_NOEXIST);
    if(!created) { *created_out = 1; if (m) increment(&m->flows_created); }
    s=bpf_map_lookup_elem(&flow_states,key);
    if(!s && m) increment(&m->flow_map_failures);
    return s;
}


/* One queued GC operation at most per packet. Delete is performed ONLY by
 * XDP after taking the state spin lock and marking the state retired.
 * Subsequent packet processors observing gc_retiring MUST NOT mutate it.
 * A packet that races with retirement can be bypassed; it is counted.
 * The GC request is advisory: expiration MUST be checked again here.
 */
static __always_inline void process_one_gc_request(
    struct flow_metrics *m, const struct flow_runtime_config *cfg)
{
    struct flow_key victim = {};
    if (bpf_map_pop_elem(&flow_gc_requests, &victim) != 0)
        return;
    if (m) m->gc_requests_processed++;
    struct flow_state *s = bpf_map_lookup_elem(&flow_states, &victim);
    if (!s) { if (m) m->gc_missing++; return; }
    __u64 now = bpf_ktime_get_ns();
    __u32 partial = 0;
    int retire = 0;
    bpf_spin_lock(&s->lock);
    __u32 decision = flow_gc_decide(s->last_seen_ns, now,
        cfg ? cfg->idle_timeout_sec : 0,
        s->acc.filled, cfg ? cfg->gc_allow_partial_discard : 0,
        s->gc_retiring);
    if (decision == FLOW_GC_KEEP_RETIRED) {
        if (m) m->gc_missing++; /* already being reclaimed */
    } else if (decision == FLOW_GC_KEEP_FRESH) {
        if (m) m->gc_not_expired++;
    } else if (decision == FLOW_GC_KEEP_PARTIAL) {
        if (m) m->gc_partial_protected++;
    } else {
        partial = s->acc.filled;
        s->gc_retiring = 1;
        retire = 1;
    }
    bpf_spin_unlock(&s->lock);
    if (!retire) return;
    long rc = bpf_map_delete_elem(&flow_states, &victim);
    if (rc == 0) {
        if (m) {
            m->gc_deleted++;
            if (partial) {
                m->gc_partial_flows_discarded++;
                m->gc_partial_packets_discarded += partial;
            }
        }
    } else {
        if (m) m->gc_delete_errors++;
        /* Failed deletion cannot leave the key permanently retired.
         * No other GC worker attempts deletion for the same key once
         * gc_retiring is set. An externally deleted entry may be absent.
         */
        struct flow_state *again = bpf_map_lookup_elem(&flow_states, &victim);
        if (again) {
            bpf_spin_lock(&again->lock);
            again->gc_retiring = 0;
            bpf_spin_unlock(&again->lock);
        }
    }
}

static __always_inline void observe(void *data, void *end, __u32 total_len)
{
    __u32 zero=0;
    struct flow_metrics *metrics=bpf_map_lookup_elem(&flow_stats,&zero);
    if(metrics) metrics->seen++;
    struct flow_runtime_config *cfg=bpf_map_lookup_elem(&flow_config,&zero);
    __u32 n=cfg && cfg->n ? cfg->n : FLOW_DEFAULT_N;
    if (n!=8 && n!=16 && n!=32 && n!=64 && n!=128) goto finish;
    struct flow_key key={};
    struct flow_packet packet={};
    struct flow_nat_index_key nat_key={};
    __u32 client_ip_be=0;
    int created=0;
    if(parse_observation(data,end,total_len,&key,&packet,cfg,&nat_key,&client_ip_be)) {
        if(metrics) metrics->skipped++;
        goto finish;
    }
    if(metrics) metrics->parsed++;
    struct flow_state *state=get_or_create(&key, metrics, &created);
    if(!state) goto finish;
#ifndef FLOW_WAN_SIDE
    /* LAN XDP sees the uplink pre-NAT: remember how the WAN side will see
     * this flow. Only for flows started from the LAN (direction 1 = up). */
    if (created && packet.direction == 1) {
        if (bpf_map_update_elem(&flow_nat_index, &nat_key, &client_ip_be, BPF_ANY) == 0) {
            struct flow_nat_stats *ns = bpf_map_lookup_elem(&flow_nat_stats, &zero);
            if (ns) ns->index_written++;
        }
    }
#endif
    struct flow_window_record *scratch=bpf_map_lookup_elem(&flow_window_scratch,&zero);
    if(!scratch) {if(metrics) increment(&metrics->windows_lost); goto finish;}
    struct flow_window_key win_key={};
    int ready=0;

    bpf_spin_lock(&state->lock);
    if(state->gc_retiring) {
        bpf_spin_unlock(&state->lock);
        if(metrics) metrics->gc_packet_bypassed++;
        goto finish;
    }
#ifndef FLOW_ALL_WINDOWS
    if(state->first_window_done) {
        if(packet.ts_ns>state->last_seen_ns) state->last_seen_ns=packet.ts_ns;
        bpf_spin_unlock(&state->lock);
        goto finish;
    }
#endif
    if(packet.ts_ns<state->last_seen_ns) {
        packet.ts_ns=state->last_seen_ns;
        if(metrics) increment(&metrics->timestamp_regressions);
    }
    __u64 segment_start_ns = state->segment_start_ns;
    int restart=flow_needs_rollover(segment_start_ns,state->last_seen_ns,
                                    packet.ts_ns,state->window_n,n,
                                    cfg ? cfg->idle_timeout_sec : 0,
                                    cfg ? cfg->active_timeout_sec : 0);
    if (restart) {
        if (segment_start_ns) {
            if(metrics) increment(&metrics->flow_rollovers);
            if(metrics && state->window_n != n) increment(&metrics->n_changes);
            if(metrics && state->acc.filled) {
                increment(&metrics->partial_windows_discarded);
                metrics->partial_rollover_packets_discarded += state->acc.filled;
            }
        }
        flow_reset_accumulator(&state->acc);
        state->segment_start_ns=packet.ts_ns;
        state->window_n=n;
    }
    state->last_seen_ns=packet.ts_ns;
    int result=flow_push(&state->acc,&packet,n);
    if(result==1) {
        scratch->version=FLOW_ABI_VERSION;
        scratch->emit_ts_ns=packet.ts_ns;
        scratch->observed_packets=state->acc.packets_seen;
        scratch->n=n;
        flow_copy_n_packets(scratch->packets, state->acc.packets, n);
        win_key.flow.a.ip_be = key.a.ip_be;
        win_key.flow.a.port = key.a.port;
        win_key.flow.b.ip_be = key.b.ip_be;
        win_key.flow.b.port = key.b.port;
        win_key.flow.proto = key.proto;
        win_key.segment_started_ns=state->segment_start_ns;
        win_key.index=state->acc.next_window_index;
        flow_advance_window(&state->acc);
#ifndef FLOW_ALL_WINDOWS
        state->first_window_done=1;
#endif
        ready=1;
    }
    bpf_spin_unlock(&state->lock);
    if(ready) {
        /* Phan loai ngay trong kernel tai goi thu 64 (model lab, so nguyen). */
        struct rf_result *rfr = rf_classify(scratch);
        if (rfr) bpf_map_update_elem(&flow_class, &win_key.flow, rfr, BPF_ANY);
#ifndef FLOW_KRF_ONLY
        /* Van day cua so sang flow_windows de rf_agent (che do chay thu) doi chieu tren cung cua so. */
        if(bpf_map_update_elem(&flow_windows,&win_key,scratch,BPF_NOEXIST)==0) {
            if(metrics) increment(&metrics->windows_ready);
        } else if(metrics) increment(&metrics->windows_lost);
#endif
    }
finish:
    process_one_gc_request(metrics,cfg);
}

#ifndef FLOW_NO_XDP
SEC("xdp")
#ifdef FLOW_WAN_SIDE
int xdp_flow_window_wan(struct xdp_md *ctx)
#else
int xdp_flow_window(struct xdp_md *ctx)
#endif
{
    void *data=(void *)(long)ctx->data;
    void *end=(void *)(long)ctx->data_end;
    observe(data, end, (__u32)((char *)end - (char *)data));
    return XDP_PASS;
}
#endif

#ifndef FLOW_NO_TC
/* Ethernet + 2 VLAN tags + max IPv4 header + max TCP header. */
#define FLOW_TC_PULL_BYTES (14U + 8U + 60U + 60U)

SEC("tc")
int tc_flow_window(struct __sk_buff *skb)
{
    __u32 len = skb->len;
    /* Make the headers linear for direct packet access. Failure is not
     * fatal: parsing below simply fails its bounds checks. */
    bpf_skb_pull_data(skb, len < FLOW_TC_PULL_BYTES ? len : FLOW_TC_PULL_BYTES);
    void *data=(void *)(long)skb->data;
    void *end=(void *)(long)skb->data_end;
    observe(data, end, len);
    return TC_ACT_OK;
}
#endif
char LICENSE[] SEC("license")="GPL";

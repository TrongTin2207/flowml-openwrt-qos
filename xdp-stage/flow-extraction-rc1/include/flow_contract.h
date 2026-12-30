#ifndef FLOW_CONTRACT_H
#define FLOW_CONTRACT_H

/* Flow Window Contract v1.3: bidirectional transport 5-tuple, sequential
 * non-overlapping N-packet windows, N in {8,16,32,64,128}.
 * This header is deliberately shared between the XDP object and host tests.
 */
#include <linux/types.h>

#define FLOW_ABI_VERSION 0x00020000U
#define FLOW_MAX_N 128U
/* Override ONLY for isolated host/Pi small-capacity tests; production stays 1024. */
#ifndef FLOW_MAP_CAPACITY
#define FLOW_MAP_CAPACITY 1024U
#endif
#ifndef FLOW_PENDING_CAPACITY
#define FLOW_PENDING_CAPACITY 2048U
#endif /* allow tiny queue only in isolated saturation tests */
#ifndef FLOW_GC_QUEUE_CAPACITY
#define FLOW_GC_QUEUE_CAPACITY 1024U
#endif
#define FLOW_DEFAULT_N 64U
#define FLOW_MODE_L2_NO_VLAN 0U
#define FLOW_MODE_IPV4_LENGTH 1U
#define FLOW_PASS 2U

struct flow_endpoint {
    __u32 ip_be;
    __u16 port;       /* host endian */
    __u16 reserved;
};
struct flow_key {
    struct flow_endpoint a, b; /* sorted endpoints */
    __u8 proto;               /* 6 TCP or 17 UDP */
    __u8 reserved[7];
};

/* Length is selected by config at packet capture time; for diagnostic
 * comparison, raw IPv4 size is also preserved. Wire timestamps use
 * bpf_ktime_get_ns() (monotonic clock), NOT capture wall-clock seconds. */
struct flow_packet {
    __u64 ts_ns;
    __u32 len_bytes;
    __u16 ipv4_len_bytes;
    __u8 direction;           /* source matches documented local prefixes: 1 or 0 */
    __u8 reserved;
};

struct flow_accumulator {
    __u64 packets_seen;
    __u64 next_window_index;
    __u32 filled;
    __u32 reserved;
    struct flow_packet packets[FLOW_MAX_N];
};
struct flow_window_key {
    struct flow_key flow;
    __u64 segment_started_ns;  /* monotonic first packet of this flow generation */
    __u64 index;
};
struct flow_window_record {
    __u64 emit_ts_ns;
    __u64 observed_packets;
    __u32 version;
    __u32 n;
    struct flow_packet packets[FLOW_MAX_N];
};
struct flow_runtime_config {
    __u32 n;                 /* 0 means default 64 */
    __u32 length_mode;       /* 0=L2 minus VLAN headers, 1=IPv4 total length */
    __u32 exclude_dns;       /* 1=exclude port 53; default 0 */
    __u32 idle_timeout_sec;  /* 0=disabled; lazy reset on next packet */
    __u32 active_timeout_sec;/* 0=disabled; lazy reset on next packet */
    __u32 gc_allow_partial_discard; /* requires explicit opt-in for live GC */
    __u32 direction_mode; /* 0=legacy prefixes, 1=configured LAN CIDR */
    __u32 lan_net_be; /* IPv4 address in network byte order */
    __u32 lan_mask_be; /* contiguous netmask in network byte order */
};
struct flow_metrics {
    __u64 seen;
    __u64 parsed;
    __u64 skipped;
    __u64 flows_created;
    __u64 flow_map_failures;
    __u64 windows_ready;
    __u64 windows_lost;
    __u64 timestamp_regressions;
    __u64 flow_rollovers;
    __u64 partial_windows_discarded;
    __u64 n_changes;
    __u64 gc_requests_processed;
    __u64 gc_deleted;
    __u64 gc_not_expired;
    __u64 gc_partial_protected;
    __u64 gc_missing;
    __u64 gc_delete_errors;
    __u64 gc_packet_bypassed;
    __u64 gc_partial_flows_discarded;
    __u64 gc_partial_packets_discarded;
    __u64 partial_rollover_packets_discarded;
};

static __inline __attribute__((always_inline)) __u32 flow_ip_sort_order(__u32 ip_be)
{
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    return __builtin_bswap32(ip_be);
#else
    return ip_be;
#endif
}
static __inline __attribute__((always_inline)) int flow_endpoint_gt(
    const struct flow_endpoint *a, const struct flow_endpoint *b)
{
    __u32 a_ip = flow_ip_sort_order(a->ip_be);
    __u32 b_ip = flow_ip_sort_order(b->ip_be);
    return a_ip > b_ip || (a_ip == b_ip && a->port > b->port);
}
static __inline __attribute__((always_inline)) void flow_canonical_key(
    struct flow_key *out, __u32 src_ip_be, __u16 src_port,
    __u32 dst_ip_be, __u16 dst_port, __u8 proto)
{
    struct flow_endpoint a = {.ip_be = src_ip_be, .port = src_port};
    struct flow_endpoint b = {.ip_be = dst_ip_be, .port = dst_port};
    if (flow_endpoint_gt(&a, &b)) {
        out->a = b;
        out->b = a;
    } else {
        out->a = a;
        out->b = b;
    }
    out->proto = proto;
}

/* Reproduce documented *text prefix* policy, including broad 172.* (not RFC1918).
 * IP must be supplied in NETWORK byte order. */
static __inline __attribute__((always_inline)) __u8 flow_documented_direction(__u32 src_ip_be)
{
    __u32 ip = flow_ip_sort_order(src_ip_be);
    return ((ip & 0xff000000U) == 0x0a000000U ||
            (ip & 0xffff0000U) == 0xc0a80000U ||
            (ip & 0xff000000U) == 0xac000000U) ? 1U : 0U;
}

/* Explicit LAN CIDR takes precedence over legacy ML-text prefix matching.
 * A /0 CIDR would label all traffic UL; do not allow it via the CLI.
 * For a capture on WAN/post-NAT interfaces source addresses may NOT identify
 * the LAN endpoint. Attach to LAN/pre-NAT observation point instead. */
static __inline __attribute__((always_inline)) __u8 flow_packet_direction(
    __u32 src_ip_be, const struct flow_runtime_config *cfg)
{
    if (cfg && cfg->direction_mode == 1U)
        return (src_ip_be & cfg->lan_mask_be) == (cfg->lan_net_be & cfg->lan_mask_be) ? 1U : 0U;
    return flow_documented_direction(src_ip_be);
}

/* Portable exact accumulation used by both kernel and host tests. */
static __inline __attribute__((always_inline)) int flow_push(
    struct flow_accumulator *a, const struct flow_packet *packet, __u32 n)
{
    if (!a || !packet || !(n==8 || n==16 || n==32 || n==64 || n==128))
        return -1;
    __u32 slot = a->filled;
    if (slot >= n || slot >= FLOW_MAX_N)
        return -1;
    a->packets[slot] = *packet;
    a->filled = slot + 1U;
    a->packets_seen++;
    return a->filled == n ? 1 : 0;
}
/* Copy a completed window without emitting a large llvm.memcpy.
 * BPF can use a bounded loop here; the upper bound is a compile-time
 * constant and the source/destination are BPF-map value arrays.
 * Copy only the n valid packets (not the unused trailing 128-n slots).
 */
static __inline __attribute__((always_inline)) void flow_copy_n_packets(
    struct flow_packet *dst, const struct flow_packet *src, __u32 n)
{
#ifdef __clang__
#pragma clang loop unroll(disable)
#endif
    for (__u32 i = 0; i < FLOW_MAX_N; ++i) {
        if (i >= n)
            break;
        dst[i].ts_ns = src[i].ts_ns;
        dst[i].len_bytes = src[i].len_bytes;
        dst[i].ipv4_len_bytes = src[i].ipv4_len_bytes;
        dst[i].direction = src[i].direction;
        dst[i].reserved = src[i].reserved;
    }
}
/* This is an online policy (separate from the offline groupby per capture).
 * A rollover starts a NEW generation without reusing the old window index.
 * Both timeout thresholds are strict >, and zero means disabled. */
static __inline __attribute__((always_inline)) int flow_needs_rollover(
    __u64 first_ns, __u64 last_ns, __u64 now_ns,
    __u32 current_n, __u32 requested_n,
    __u32 idle_seconds, __u32 active_seconds)
{
    if (!first_ns || current_n != requested_n) return 1;
    if (last_ns && now_ns >= last_ns && idle_seconds &&
        now_ns-last_ns > ((__u64)idle_seconds * 1000000000ULL)) return 1;
    if (now_ns >= first_ns && active_seconds &&
        now_ns-first_ns > ((__u64)active_seconds * 1000000000ULL)) return 1;
    return 0;
}
static __inline __attribute__((always_inline)) void flow_reset_accumulator(
    struct flow_accumulator *a)
{
    a->packets_seen = 0;
    a->next_window_index = 0;
    a->filled = 0;
    /* Old packet entries are intentionally left in place; every valid slot
     * is overwritten before it is copied to a completed window. */
}
static __inline __attribute__((always_inline)) void flow_advance_window(
    struct flow_accumulator *a)
{
    a->next_window_index++;
    a->filled = 0;
}
#endif

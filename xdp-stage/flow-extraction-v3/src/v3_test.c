/* Bo thu v3: XDP LAN (chieu len) + XDP WAN (chieu xuong, truoc de-NAT), chung map.
 * Chay: ./v3_test build/xdp_flow_window_v3.o build/xdp_flow_window_wan_v3.o  (BPF_PROG_TEST_RUN) */
#include <arpa/inet.h>
#include <bpf/bpf.h>
#include <bpf/libbpf.h>
#include <linux/if_ether.h>
#include <linux/ip.h>
#include <linux/udp.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "flow_state_internal.h"
struct nat_stats { unsigned long long written, hit, miss; };
static int lan, wan, win, states, nstat, nidx, fails;
#define CHECK(c, ...) do { if (c) printf("  PASS "); else { printf("  FAIL "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)
static int build(unsigned char *buf, const char *src, const char *dst, unsigned sp, unsigned dp, unsigned payload)
{
    struct ethhdr *e = (void *)buf; struct iphdr *ip = (void *)(e + 1); struct udphdr *u = (void *)(ip + 1);
    memset(buf, 0, 1600); e->h_proto = htons(ETH_P_IP);
    ip->version = 4; ip->ihl = 5; ip->ttl = 64; ip->protocol = 17; ip->tot_len = htons(20 + 8 + payload);
    inet_pton(AF_INET, src, &ip->saddr); inet_pton(AF_INET, dst, &ip->daddr);
    u->source = htons(sp); u->dest = htons(dp); u->len = htons(8 + payload);
    return 14 + 20 + 8 + payload;
}
static void run(int prog, const char *src, const char *dst, unsigned sp, unsigned dp, unsigned payload)
{
    unsigned char pkt[1600], out[1600]; int len = build(pkt, src, dst, sp, dp, payload);
    LIBBPF_OPTS(bpf_test_run_opts, o, .data_in = pkt, .data_size_in = len, .data_out = out, .data_size_out = sizeof(out), .repeat = 1);
    if (bpf_prog_test_run_opts(prog, &o) || o.retval != 2 /* XDP_PASS */) { printf("  test_run loi retval=%u\n", o.retval); fails++; }
}
static int count(int fd, int ksz)
{
    char k[64], nk[64]; void *p = NULL; int c = 0;
    while (bpf_map_get_next_key(fd, p, nk) == 0) { memcpy(k, nk, ksz); p = k; c++; }
    return c;
}
static struct nat_stats stats(void)
{
    int ncpu = libbpf_num_possible_cpus(); struct nat_stats v[ncpu], t = {0}; __u32 z = 0;
    bpf_map_lookup_elem(nstat, &z, v);
    for (int i = 0; i < ncpu; i++) { t.written += v[i].written; t.hit += v[i].hit; t.miss += v[i].miss; }
    return t;
}
int main(int argc, char **argv)
{
    struct bpf_object *lo = bpf_object__open_file(argv[1], NULL);
    if (!lo || bpf_object__load(lo)) { fprintf(stderr, "LOAD LAN FAIL\n"); return 1; }
    struct bpf_object *wo = bpf_object__open_file(argv[2], NULL);
    struct bpf_map *m;
    bpf_object__for_each_map(m, wo) {
        int fd = bpf_object__find_map_fd_by_name(lo, bpf_map__name(m));
        if (fd < 0 || bpf_map__reuse_fd(m, fd)) { fprintf(stderr, "REUSE FAIL %s\n", bpf_map__name(m)); return 1; }
    }
    if (bpf_object__load(wo)) { fprintf(stderr, "LOAD WAN FAIL\n"); return 1; }
    lan = bpf_program__fd(bpf_object__find_program_by_name(lo, "xdp_flow_window"));
    wan = bpf_program__fd(bpf_object__find_program_by_name(wo, "xdp_flow_window_wan"));
    win = bpf_object__find_map_fd_by_name(lo, "flow_windows");
    states = bpf_object__find_map_fd_by_name(lo, "flow_states");
    nstat = bpf_object__find_map_fd_by_name(lo, "flow_nat_stats");
    nidx = bpf_object__find_map_fd_by_name(lo, "flow_nat_index");
    int cfg = bpf_object__find_map_fd_by_name(lo, "flow_config");
    struct flow_runtime_config c = {.n = 8, .length_mode = 1, .exclude_dns = 1, .idle_timeout_sec = 10,
                                    .active_timeout_sec = 600, .gc_allow_partial_discard = 1, .direction_mode = 1};
    inet_pton(AF_INET, "192.168.1.0", &c.lan_net_be); inet_pton(AF_INET, "255.255.255.0", &c.lan_mask_be);
    __u32 z = 0; bpf_map_update_elem(cfg, &z, &c, BPF_ANY);

    printf("1) Goi chieu xuong toi truoc khi co flow (WAN): bi bo qua, khong tao flow\n");
    run(wan, "144.195.34.162", "100.64.0.2", 8801, 49666, 1000);
    CHECK(count(states, sizeof(struct flow_key)) == 0, "states = %d (can 0)", count(states, sizeof(struct flow_key)));
    CHECK(stats().miss == 1, "wan_miss = %llu (can 1)", stats().miss);

    printf("2) 8 goi xen ke: len o LAN (192.168.1.100:49666 -> Zoom), xuong o WAN (Zoom -> 100.64.0.2:49666)\n");
    for (int i = 0; i < 8; i++) {
        if (i % 2 == 0) run(lan, "192.168.1.100", "144.195.34.162", 49666, 8801, 100 + i);
        else            run(wan, "144.195.34.162", "100.64.0.2", 8801, 49666, 1000 + i);
    }
    struct nat_stats s = stats();
    CHECK(s.written == 1, "index_written = %llu (can 1: chi ghi khi tao flow)", s.written);
    CHECK(s.hit == 4, "wan_hit = %llu (can 4)", s.hit);
    CHECK(count(nidx, 12) == 1, "flow_nat_index co %d muc (can 1)", count(nidx, 12));
    CHECK(count(states, sizeof(struct flow_key)) == 1, "states = %d (can 1: hai chieu chung mot flow)", count(states, sizeof(struct flow_key)));
    struct flow_window_key wk; struct flow_window_record rec;
    int nw = count(win, sizeof(wk));
    CHECK(nw == 1, "windows = %d (can 1)", nw);
    if (nw == 1 && bpf_map_get_next_key(win, NULL, &wk) == 0 && bpf_map_lookup_elem(win, &wk, &rec) == 0) {
        char a[16], b[16]; inet_ntop(AF_INET, &wk.flow.a.ip_be, a, 16); inet_ntop(AF_INET, &wk.flow.b.ip_be, b, 16);
        printf("    window key: %s:%u <-> %s:%u proto %u\n", a, wk.flow.a.port, b, wk.flow.b.port, wk.flow.proto);
        int ok = 1;
        for (int i = 0; i < 8; i++) {
            int up = (i % 2 == 0); unsigned want = 20 + 8 + (up ? 100 + i : 1000 + i);
            printf("    goi %d: chieu=%u do_dai=%u\n", i, rec.packets[i].direction, rec.packets[i].len_bytes);
            if (rec.packets[i].direction != (up ? 1 : 0) || rec.packets[i].len_bytes != want) ok = 0;
        }
        CHECK(ok, "thu tu, chieu va do dai cua 8 goi dung");
        int keyok = (wk.flow.a.port == 8801 || wk.flow.b.port == 8801) && (wk.flow.a.port == 49666 || wk.flow.b.port == 49666);
        char ca[16]; struct in_addr cl; inet_pton(AF_INET, "192.168.1.100", &cl);
        keyok = keyok && (wk.flow.a.ip_be == cl.s_addr || wk.flow.b.ip_be == cl.s_addr);
        (void)ca; CHECK(keyok, "khoa flow mang dia chi LAN 192.168.1.100 (truoc NAT), khong phai 100.64.0.2");
    }
    printf("3) Goi WAN toi chinh router / cong khac: bo qua\n");
    run(wan, "8.8.8.8", "100.64.0.2", 443, 50001, 200);
    CHECK(stats().miss == 2, "wan_miss = %llu (can 2)", stats().miss);
    CHECK(count(states, sizeof(struct flow_key)) == 1, "states van = %d", count(states, sizeof(struct flow_key)));
    printf("KET QUA: %s (%d loi)\n", fails ? "FAIL" : "PASS", fails);
    return fails != 0;
}

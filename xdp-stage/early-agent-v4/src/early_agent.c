/* early_agent.c - Agent userspace cho bo thu phan loai som (v4).
 *
 *   early_agent config --dir D --lan 192.168.103.0/24 [--cut 1] [--tcp-min 100] [--udp-min 200] [--dns 1] [--enable 1]
 *   early_agent stats  --dir D
 *   early_agent run    --dir D --models M [--theta 0.9] [--timeout-ms 3000] [--log F.csv] [--dump F.bin]
 *                      [--idle-sec 60] [--stats-sec 10] [--duration S] [--stop 1]
 *   early_agent replay --models M --events F.bin --out F.csv        (kiem tra vang, khong can kernel)
 *
 * D = thu muc map da ghim (iproute2: /sys/fs/bpf/tc/globals). M = thu muc chua rf_early_n{8,16,32,64}.bin.
 * Vong lap "run": cho su kien tren ring buffer (epoll, khong polling) -> 20 dac trung tu n goi ->
 * RF cua moc n -> neu p_max >= theta hoac n = 64 thi quyet dinh, ghi early_decided (kernel ngung thu);
 * neu khong co su kien tiep theo trong timeout-ms thi quyet dinh bang ket qua moc cuoi.
 * Moi su kien ghi mot dong CSV kem moc thoi gian (CLOCK_MONOTONIC, cung dong ho voi bpf_ktime_get_ns):
 *   first_ns (goi dau flow), last_pkt_ns (goi thu n), emit_ns (kernel day), recv_ns (agent nhan),
 *   feat_ns (xong dac trung), inf_ns (xong RF).  Chi dung libc + libm, build tinh cho aarch64. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <linux/bpf.h>
#include <signal.h>
#include <stdatomic.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "rf_core.h"

#define ABI 0x00040001U
#define MAXN 64
#define NCLS_MAX 16

struct ekey { uint32_t a_ip; uint16_t a_port, a_res; uint32_t b_ip; uint16_t b_port, b_res; uint8_t proto, res[7]; };
struct epkt { uint64_t ts_ns; uint16_t ip_len; uint8_t dir, res[5]; };
struct ecfg { uint32_t lan_net_be, lan_mask_be, cut_mode, tcp_data_min, udp_data_min, exclude_dns, enabled, res; };
struct eevent { uint32_t abi, n; uint64_t emit_ns, first_ns; uint32_t pre_skipped, seen; struct ekey key; struct epkt pk[MAXN]; };
struct estate { uint32_t lock, filled; uint64_t first_ns, last_ns; uint32_t pre_skipped, seen; uint8_t cut_open, done, res[6]; struct epkt pk[MAXN]; };
struct estats { uint64_t seen, parsed, skipped, created, create_fail, pre_skipped, events, events_lost, stopped_by_agent, ts_regress, nat_written, wan_hit, wan_miss, done_pkts; };
_Static_assert(sizeof(struct ekey) == 24, "key");
_Static_assert(sizeof(struct epkt) == 16, "pkt");
_Static_assert(sizeof(struct eevent) == 56 + 64 * 16, "event");
_Static_assert(sizeof(struct estate) == 40 + 64 * 16, "state");

/* ---------------- bpf syscall tho ---------------- */
static long sys_bpf(int cmd, union bpf_attr *a) { return syscall(__NR_bpf, cmd, a, sizeof(*a)); }
static int obj_get(const char *path)
{
    union bpf_attr a; memset(&a, 0, sizeof(a)); a.pathname = (uint64_t)(unsigned long)path;
    return (int)sys_bpf(BPF_OBJ_GET, &a);
}
static int map_op(int cmd, int fd, const void *k, void *v, uint64_t flags)
{
    union bpf_attr a; memset(&a, 0, sizeof(a));
    a.map_fd = fd; a.key = (uint64_t)(unsigned long)k; a.value = (uint64_t)(unsigned long)v; a.flags = flags;
    return (int)sys_bpf(cmd, &a);
}
static int map_next(int fd, const void *k, void *nk)
{
    union bpf_attr a; memset(&a, 0, sizeof(a));
    a.map_fd = fd; a.key = (uint64_t)(unsigned long)k; a.next_key = (uint64_t)(unsigned long)nk;
    return (int)sys_bpf(BPF_MAP_GET_NEXT_KEY, &a);
}
static int map_info(int fd, struct bpf_map_info *info)
{
    union bpf_attr a; memset(&a, 0, sizeof(a)); memset(info, 0, sizeof(*info));
    a.info.bpf_fd = fd; a.info.info_len = sizeof(*info); a.info.info = (uint64_t)(unsigned long)info;
    return (int)sys_bpf(BPF_OBJ_GET_INFO_BY_FD, &a);
}
static int open_map(const char *dir, const char *name, uint32_t ksz, uint32_t vsz)
{
    char p[512]; snprintf(p, sizeof(p), "%s/%s", dir, name);
    int fd = obj_get(p);
    if (fd < 0) { fprintf(stderr, "LOI: khong mo duoc %s: %s\n", p, strerror(errno)); exit(1); }
    struct bpf_map_info in;
    if (map_info(fd, &in) == 0 && ksz && (in.key_size != ksz || in.value_size != vsz)) {
        fprintf(stderr, "LOI: %s key/value %u/%u, can %u/%u (sai phien ban chuong trinh eBPF?)\n", name, in.key_size, in.value_size, ksz, vsz);
        exit(1);
    }
    return fd;
}
static uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec; }

/* ---------------- tham so ---------------- */
static const char *o_dir = "/sys/fs/bpf/tc/globals", *o_models, *o_log, *o_dump, *o_events, *o_out, *o_lan;
static double o_theta = 0.9;
static int o_timeout_ms = 3000, o_idle = 60, o_stats = 10, o_duration = 0, o_stop = 1;
static int o_cut = 1, o_tcp_min = 100, o_udp_min = 200, o_dns = 1, o_enable = 1;
static void parse(int argc, char **argv)
{
    for (int i = 2; i < argc; i++) {
        const char *k = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!v) { fprintf(stderr, "thieu gia tri cho %s\n", k); exit(2); }
        i++;
        if (!strcmp(k, "--dir")) o_dir = v; else if (!strcmp(k, "--models")) o_models = v;
        else if (!strcmp(k, "--log")) o_log = v; else if (!strcmp(k, "--dump")) o_dump = v;
        else if (!strcmp(k, "--events")) o_events = v; else if (!strcmp(k, "--out")) o_out = v;
        else if (!strcmp(k, "--lan")) o_lan = v; else if (!strcmp(k, "--theta")) o_theta = atof(v);
        else if (!strcmp(k, "--timeout-ms")) o_timeout_ms = atoi(v); else if (!strcmp(k, "--idle-sec")) o_idle = atoi(v);
        else if (!strcmp(k, "--stats-sec")) o_stats = atoi(v); else if (!strcmp(k, "--duration")) o_duration = atoi(v);
        else if (!strcmp(k, "--stop")) o_stop = atoi(v); else if (!strcmp(k, "--cut")) o_cut = atoi(v);
        else if (!strcmp(k, "--tcp-min")) o_tcp_min = atoi(v); else if (!strcmp(k, "--udp-min")) o_udp_min = atoi(v);
        else if (!strcmp(k, "--dns")) o_dns = atoi(v); else if (!strcmp(k, "--enable")) o_enable = atoi(v);
        else { fprintf(stderr, "tham so la: %s\n", k); exit(2); }
    }
}

/* ---------------- model ---------------- */
static struct rf_model models[4];
static const int NS[4] = {8, 16, 32, 64};
static int ncls;
static void load_models(void)
{
    if (!o_models) { fprintf(stderr, "can --models\n"); exit(2); }
    for (int i = 0; i < 4; i++) {
        char p[512]; snprintf(p, sizeof(p), "%s/rf_early_n%d.bin", o_models, NS[i]);
        if (rf_load(&models[i], p) || (int)models[i].window_n != NS[i]) { fprintf(stderr, "LOI: nap model %s\n", p); exit(1); }
        if (i && models[i].n_classes != models[0].n_classes) { fprintf(stderr, "LOI: so lop khac nhau\n"); exit(1); }
    }
    ncls = (int)models[0].n_classes;
}
static int midx(uint32_t n) { return n == 8 ? 0 : n == 16 ? 1 : n == 32 ? 2 : n == 64 ? 3 : -1; }
/* dac trung giong offline: do dai = min(ip.len + 14, 1514), chieu xuong < 60 -> 60; IAT lam tron 1 us */
static void event_features(const struct eevent *e, float *f)
{
    double len[MAXN] = {0}, iat[MAXN] = {0}; uint8_t dir[MAXN] = {0}; int n = e->n > MAXN ? MAXN : (int)e->n;
    for (int i = 0; i < n; i++) {
        double l = e->pk[i].ip_len + 14.0; if (l > 1514) l = 1514;
        if (!e->pk[i].dir && l < 60) l = 60;
        len[i] = l; dir[i] = e->pk[i].dir;
        iat[i] = i ? (double)llround((double)(e->pk[i].ts_ns - e->pk[i - 1].ts_ns) / 1000.0) / 1e6 : 0.0;
        if (iat[i] < 0) iat[i] = 0;
    }
    rf_features(len, iat, dir, n, f);
}

/* ---------------- bang flow trong agent ---------------- */
struct pend { struct ekey key; uint8_t used, decided; uint32_t n; double p[NCLS_MAX]; uint64_t recv_ns, first_ns; };
#define PCAP 16384
static struct pend *tab; static int tab_used, tab_tomb;
static uint32_t khash(const struct ekey *k) { const uint8_t *b = (const void *)k; uint32_t h = 2166136261u; for (int i = 0; i < 24; i++) h = (h ^ b[i]) * 16777619u; return h; }
static struct pend *find(const struct ekey *k, int create)
{
    uint32_t h = khash(k) & (PCAP - 1); struct pend *tomb = NULL;
    for (int i = 0; i < PCAP; i++, h = (h + 1) & (PCAP - 1)) {
        struct pend *p = &tab[h];
        if (p->used == 1 && !memcmp(&p->key, k, 24)) return p;
        if (p->used == 2 && !tomb) tomb = p;
        if (p->used == 0) {
            if (!create) return NULL;
            if (tab_used + tab_tomb > PCAP * 3 / 4) return NULL;
            if (tomb) { p = tomb; tab_tomb--; }
            memset(p, 0, sizeof(*p)); p->used = 1; p->key = *k; tab_used++; return p;
        }
    }
    return NULL;
}
static void drop(struct pend *p) { p->used = 2; tab_used--; tab_tomb++; }
static void rebuild(void)
{
    struct pend *old = tab; tab = calloc(PCAP, sizeof(*tab)); tab_used = tab_tomb = 0;
    for (int i = 0; i < PCAP; i++) if (old[i].used == 1) { struct pend *q = find(&old[i].key, 1); if (q) *q = old[i]; }
    free(old);
}

/* ---------------- dau ra ---------------- */
static FILE *flog, *fdump;
static uint32_t lan_net, lan_mask;
static uint64_t c_events, c_dec[5], c_cls[NCLS_MAX], c_dup, c_full, c_gc, c_badabi;
static double sum_tev, sum_tfe, sum_tinf; static uint64_t n_t;
static void endpoints(const struct ekey *k, char *cl, unsigned *cp, char *sv, unsigned *sp)
{
    int a_lan = (k->a_ip & lan_mask) == (lan_net & lan_mask);
    uint32_t cip = a_lan ? k->a_ip : k->b_ip, sip = a_lan ? k->b_ip : k->a_ip;
    *cp = a_lan ? k->a_port : k->b_port; *sp = a_lan ? k->b_port : k->a_port;
    inet_ntop(AF_INET, &cip, cl, 16); inet_ntop(AF_INET, &sip, sv, 16);
}
static const char *REASON[5] = {"", "conf", "n64", "timeout", "-"};
static void log_row(const struct ekey *k, uint32_t n, const double *p, int reason, const struct eevent *e,
                    uint64_t recv, uint64_t feat, uint64_t inf)
{
    if (!flog) return;
    char cl[16], sv[16]; unsigned cp, sp; endpoints(k, cl, &cp, sv, &sp);
    int b = 0, s2 = -1; for (int c = 1; c < ncls; c++) if (p[c] > p[b]) b = c;
    for (int c = 0; c < ncls; c++) if (c != b && (s2 < 0 || p[c] > p[s2])) s2 = c;
    fprintf(flog, "%u,%s,%u,%s,%u,%u,%s,%s,%.6f,%.6f,%llu,%llu,%llu,%llu,%llu,%llu,%u,%u",
            k->proto, cl, cp, sv, sp, n, reason ? REASON[reason] : "", models[0].class_name[b], p[b], s2 >= 0 ? p[s2] : 0.0,
            (unsigned long long)(e ? e->first_ns : 0), (unsigned long long)(e ? e->pk[n - 1].ts_ns : 0), (unsigned long long)(e ? e->emit_ns : 0),
            (unsigned long long)recv, (unsigned long long)feat, (unsigned long long)inf, e ? e->pre_skipped : 0, e ? e->seen : 0);
    for (int c = 0; c < ncls; c++) fprintf(flog, ",%.6f", p[c]);
    fputc('\n', flog);
}
static void log_header(void)
{
    if (!flog) return;
    fprintf(flog, "proto,client,cport,server,sport,n,decision,class,pmax,p2,first_ns,last_pkt_ns,emit_ns,recv_ns,feat_ns,inf_ns,pre_skipped,seen");
    for (int c = 0; c < ncls; c++) fprintf(flog, ",p_%s", models[0].class_name[c]);
    fputc('\n', flog); fflush(flog);
}

/* ---------------- xu ly mot su kien ---------------- */
static int fd_dec = -1;
static void decide(struct pend *p, int reason)
{
    int b = 0; for (int c = 1; c < ncls; c++) if (p->p[c] > p->p[b]) b = c;
    p->decided = 1; c_dec[reason]++; c_cls[b]++;
    if (o_stop && fd_dec >= 0) { uint32_t v = (uint32_t)b; map_op(BPF_MAP_UPDATE_ELEM, fd_dec, &p->key, &v, BPF_ANY); }
}
static void handle(const void *data, uint32_t len, uint64_t recv)
{
    struct eevent e; memset(&e, 0, sizeof(e)); memcpy(&e, data, len < sizeof(e) ? len : sizeof(e));
    int mi = midx(e.n);
    if (e.abi != ABI || mi < 0 || len < 56 + e.n * 16) { c_badabi++; return; }
    c_events++;
    if (fdump) { fwrite(&len, 4, 1, fdump); fwrite(data, 1, len, fdump); }
    struct pend *p = find(&e.key, 1);
    if (!p) { c_full++; return; }
    if (p->decided) { c_dup++; return; }
    float f[RF_N_FEATURES]; double pr[NCLS_MAX] = {0};
    event_features(&e, f); uint64_t feat = now_ns();
    rf_predict(&models[mi], f, pr); uint64_t inf = now_ns();
    p->n = e.n; p->recv_ns = recv; p->first_ns = e.first_ns; memcpy(p->p, pr, sizeof(pr));
    double pm = 0; for (int c = 0; c < ncls; c++) if (pr[c] > pm) pm = pr[c];
    int reason = pm >= o_theta ? 1 : (e.n == MAXN ? 2 : 0);
    if (reason) decide(p, reason);
    sum_tev += (double)(recv - e.emit_ns); sum_tfe += (double)(feat - recv); sum_tinf += (double)(inf - feat); n_t++;
    log_row(&e.key, e.n, pr, reason, &e, recv, feat, inf);
}
static void check_timeouts(uint64_t now)
{
    for (int i = 0; i < PCAP; i++) {
        struct pend *p = &tab[i];
        if (p->used != 1) continue;
        if (!p->decided && now - p->recv_ns > (uint64_t)o_timeout_ms * 1000000ull) {
            decide(p, 3);
            log_row(&p->key, p->n, p->p, 3, NULL, now, now, now);
        }
        if (now - p->recv_ns > (uint64_t)o_idle * 1000000000ull) drop(p);
    }
    if (tab_tomb > PCAP / 4) rebuild();
}

/* ---------------- ring buffer (mmap, giong libbpf) ---------------- */
struct ring { int fd; unsigned long mask; size_t psz; _Atomic unsigned long *cons; _Atomic unsigned long *prod; uint8_t *data; };
static int ring_open(struct ring *r, int fd)
{
    struct bpf_map_info in;
    if (map_info(fd, &in) || in.type != BPF_MAP_TYPE_RINGBUF) return -1;
    r->fd = fd; r->psz = (size_t)sysconf(_SC_PAGESIZE); r->mask = in.max_entries - 1;
    void *c = mmap(NULL, r->psz, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (c == MAP_FAILED) return -1;
    void *p = mmap(NULL, r->psz + 2 * (size_t)in.max_entries, PROT_READ, MAP_SHARED, fd, (off_t)r->psz);
    if (p == MAP_FAILED) return -1;
    r->cons = c; r->prod = p; r->data = (uint8_t *)p + r->psz;
    return 0;
}
static int ring_consume(struct ring *r)
{
    int cnt = 0;
    unsigned long cons = atomic_load_explicit(r->cons, memory_order_acquire);
    for (;;) {
        unsigned long prod = atomic_load_explicit(r->prod, memory_order_acquire);
        if (cons >= prod) break;
        while (cons < prod) {
            _Atomic uint32_t *lp = (void *)(r->data + (cons & r->mask));
            uint32_t len = atomic_load_explicit(lp, memory_order_acquire);
            if (len & BPF_RINGBUF_BUSY_BIT) goto done;
            uint32_t sz = len & ~(BPF_RINGBUF_BUSY_BIT | BPF_RINGBUF_DISCARD_BIT);
            cons += (sz + BPF_RINGBUF_HDR_SZ + 7) & ~7u;
            if (!(len & BPF_RINGBUF_DISCARD_BIT)) { handle((uint8_t *)lp + BPF_RINGBUF_HDR_SZ, sz, now_ns()); cnt++; }
            atomic_store_explicit(r->cons, cons, memory_order_release);
        }
    }
done:
    return cnt;
}

/* ---------------- lenh ---------------- */
static void sum_stats(int fd, struct estats *t)
{
    int ncpu = (int)sysconf(_SC_NPROCESSORS_CONF); if (ncpu < 1) ncpu = 1;
    /* per-CPU: kernel tra ve possible CPUs; doc /sys de chac chan */
    FILE *f = fopen("/sys/devices/system/cpu/possible", "r"); int a = 0, b = ncpu - 1;
    if (f) { if (fscanf(f, "%d-%d", &a, &b) < 1) b = ncpu - 1; fclose(f); ncpu = b + 1; }
    struct estats *v = calloc((size_t)ncpu, sizeof(*v)); uint32_t z = 0;
    memset(t, 0, sizeof(*t));
    if (map_op(BPF_MAP_LOOKUP_ELEM, fd, &z, v, 0) == 0)
        for (int i = 0; i < ncpu; i++) { uint64_t *x = (uint64_t *)t, *y = (uint64_t *)&v[i]; for (unsigned j = 0; j < sizeof(*t) / 8; j++) x[j] += y[j]; }
    free(v);
}
static void print_stats(int fd)
{
    struct estats t; sum_stats(fd, &t);
    printf("kernel: seen %llu parsed %llu skipped %llu created %llu create_fail %llu pre_skipped %llu events %llu lost %llu "
           "stopped %llu ts_regress %llu nat %llu wan_hit %llu wan_miss %llu done_pkts %llu\n",
           (unsigned long long)t.seen, (unsigned long long)t.parsed, (unsigned long long)t.skipped, (unsigned long long)t.created,
           (unsigned long long)t.create_fail, (unsigned long long)t.pre_skipped, (unsigned long long)t.events, (unsigned long long)t.events_lost,
           (unsigned long long)t.stopped_by_agent, (unsigned long long)t.ts_regress, (unsigned long long)t.nat_written,
           (unsigned long long)t.wan_hit, (unsigned long long)t.wan_miss, (unsigned long long)t.done_pkts);
}
static int parse_cidr(const char *s, uint32_t *net, uint32_t *mask)
{
    char ip[32]; int bits = 32; const char *sl = strchr(s, '/');
    if (!sl || sl - s >= 31) return -1;
    memcpy(ip, s, sl - s); ip[sl - s] = 0; bits = atoi(sl + 1);
    if (bits < 8 || bits > 32 || inet_pton(AF_INET, ip, net) != 1) return -1;
    *mask = htonl(bits == 32 ? 0xffffffffu : ~((1u << (32 - bits)) - 1));
    return 0;
}
static void read_lan(void)
{
    int fd = open_map(o_dir, "early_config", 4, sizeof(struct ecfg)); struct ecfg c; uint32_t z = 0;
    if (map_op(BPF_MAP_LOOKUP_ELEM, fd, &z, &c, 0)) { fprintf(stderr, "LOI doc early_config\n"); exit(1); }
    lan_net = c.lan_net_be; lan_mask = c.lan_mask_be; close(fd);
}
static volatile sig_atomic_t stop_flag;
static void on_sig(int s) { (void)s; stop_flag = 1; }
static void gc_states(int fd_st, uint64_t now)
{
    struct ekey k, nk, *pk = NULL; struct estate v; int n = 0;
    struct ekey del[1024]; int nd = 0;
    while (map_next(fd_st, pk, &nk) == 0 && n < 100000) {
        k = nk; pk = &k; n++;
        if (map_op(BPF_MAP_LOOKUP_ELEM, fd_st, &k, &v, 0) == 0 && v.last_ns && now > v.last_ns &&
            now - v.last_ns > (uint64_t)o_idle * 1000000000ull && nd < 1024) del[nd++] = k;
    }
    for (int i = 0; i < nd; i++) {
        if (map_op(BPF_MAP_DELETE_ELEM, fd_st, &del[i], NULL, 0) == 0) c_gc++;
        if (fd_dec >= 0) map_op(BPF_MAP_DELETE_ELEM, fd_dec, &del[i], NULL, 0);
    }
}
static int cmd_run(void)
{
    load_models(); read_lan();
    int fd_ev = open_map(o_dir, "early_events", 0, 0);
    int fd_st = open_map(o_dir, "early_states", 24, sizeof(struct estate));
    int fd_stats = open_map(o_dir, "early_stats", 4, sizeof(struct estats));
    fd_dec = open_map(o_dir, "early_decided", 24, 4);
    struct ring r; if (ring_open(&r, fd_ev)) { fprintf(stderr, "LOI: mmap ring buffer: %s\n", strerror(errno)); return 1; }
    tab = calloc(PCAP, sizeof(*tab));
    if (o_log) { flog = fopen(o_log, "w"); if (!flog) { perror(o_log); return 1; } log_header(); }
    if (o_dump) { fdump = fopen(o_dump, "wb"); if (!fdump) { perror(o_dump); return 1; } }
    int ep = epoll_create1(0); struct epoll_event ev = {.events = EPOLLIN}; ev.data.fd = fd_ev;
    if (epoll_ctl(ep, EPOLL_CTL_ADD, fd_ev, &ev)) { perror("epoll"); return 1; }
    signal(SIGINT, on_sig); signal(SIGTERM, on_sig);
    uint64_t t0 = now_ns(), last_stats = t0, last_gc = t0, last_to = t0;
    fprintf(stderr, "early_agent: %d lop, theta %.2f, timeout %d ms, stop %d, cho su kien...\n", ncls, o_theta, o_timeout_ms, o_stop);
    while (!stop_flag) {
        struct epoll_event out;
        int rc = epoll_wait(ep, &out, 1, 100);
        if (rc < 0 && errno != EINTR) { perror("epoll_wait"); break; }
        ring_consume(&r);
        uint64_t now = now_ns();
        if (now - last_to > 100000000ull) { check_timeouts(now); last_to = now; }
        if (now - last_gc > 5000000000ull) { gc_states(fd_st, now); last_gc = now; }
        if (o_stats && now - last_stats > (uint64_t)o_stats * 1000000000ull) {
            fprintf(stderr, "[%5.0fs] su kien %llu | quyet dinh: tin cay %llu, du 64 %llu, het gio %llu | lap %llu, bang day %llu, gc %llu | "
                    "T_event %.1f us, T_dac_trung %.1f us, T_RF %.1f us (trung binh)\n",
                    (now - t0) / 1e9, (unsigned long long)c_events, (unsigned long long)c_dec[1], (unsigned long long)c_dec[2],
                    (unsigned long long)c_dec[3], (unsigned long long)c_dup, (unsigned long long)c_full, (unsigned long long)c_gc,
                    n_t ? sum_tev / n_t / 1e3 : 0, n_t ? sum_tfe / n_t / 1e3 : 0, n_t ? sum_tinf / n_t / 1e3 : 0);
            last_stats = now;
            if (flog) fflush(flog);
            if (fdump) fflush(fdump);
        }
        if (o_duration && now - t0 > (uint64_t)o_duration * 1000000000ull) break;
    }
    ring_consume(&r); check_timeouts(now_ns() + (uint64_t)o_timeout_ms * 1000000ull + 1);
    fprintf(stderr, "ket thuc: su kien %llu, quyet dinh %llu (tin cay %llu, du 64 %llu, het gio %llu), loi ABI %llu\n",
            (unsigned long long)c_events, (unsigned long long)(c_dec[1] + c_dec[2] + c_dec[3]), (unsigned long long)c_dec[1],
            (unsigned long long)c_dec[2], (unsigned long long)c_dec[3], (unsigned long long)c_badabi);
    for (int c = 0; c < ncls; c++) fprintf(stderr, "  %-12s %llu\n", models[0].class_name[c], (unsigned long long)c_cls[c]);
    print_stats(fd_stats);
    if (flog) fclose(flog);
    if (fdump) fclose(fdump);
    return 0;
}
static int cmd_replay(void)
{
    load_models();
    if (!o_events || !o_out) { fprintf(stderr, "can --events va --out\n"); return 2; }
    FILE *in = fopen(o_events, "rb"); FILE *out = fopen(o_out, "w");
    if (!in || !out) { perror("mo file"); return 1; }
    fprintf(out, "row,n"); for (int c = 0; c < ncls; c++) fprintf(out, ",%s", models[0].class_name[c]); fputc('\n', out);
    uint32_t len; uint8_t buf[sizeof(struct eevent)]; int cnt = 0;
    while (fread(&len, 4, 1, in) == 1) {
        if (len > sizeof(buf) || fread(buf, 1, len, in) != len) { fprintf(stderr, "file hong\n"); return 1; }
        struct eevent e; memset(&e, 0, sizeof(e)); memcpy(&e, buf, len);
        int mi = midx(e.n); if (mi < 0) continue;
        float f[RF_N_FEATURES]; double p[NCLS_MAX];
        event_features(&e, f); rf_predict(&models[mi], f, p);
        fprintf(out, "%u,%u", e.key.a_ip, e.n); for (int c = 0; c < ncls; c++) fprintf(out, ",%.17g", p[c]); fputc('\n', out);
        cnt++;
    }
    fclose(out); fclose(in); fprintf(stderr, "replay: %d su kien\n", cnt);
    return 0;
}
static int cmd_config(void)
{
    struct ecfg c = {0}; uint32_t z = 0;
    if (!o_lan || parse_cidr(o_lan, &c.lan_net_be, &c.lan_mask_be)) { fprintf(stderr, "can --lan dang a.b.c.d/nn\n"); return 2; }
    c.cut_mode = (uint32_t)o_cut; c.tcp_data_min = (uint32_t)o_tcp_min; c.udp_data_min = (uint32_t)o_udp_min;
    c.exclude_dns = (uint32_t)o_dns; c.enabled = (uint32_t)o_enable;
    int fd = open_map(o_dir, "early_config", 4, sizeof(c));
    if (map_op(BPF_MAP_UPDATE_ELEM, fd, &z, &c, BPF_ANY)) { fprintf(stderr, "LOI ghi early_config: %s\n", strerror(errno)); return 1; }
    struct ecfg r; map_op(BPF_MAP_LOOKUP_ELEM, fd, &z, &r, 0);
    char ip[16]; inet_ntop(AF_INET, &r.lan_net_be, ip, 16);
    printf("OK cau hinh: LAN %s mask %08x, cut %u, tcp_min %u, udp_min %u, bo DNS %u, bat %u\n", ip, ntohl(r.lan_mask_be), r.cut_mode,
           r.tcp_data_min, r.udp_data_min, r.exclude_dns, r.enabled);
    return 0;
}
int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "dung: early_agent config|stats|run|replay [tham so]\n"); return 2; }
    parse(argc, argv);
    if (!strcmp(argv[1], "config")) return cmd_config();
    if (!strcmp(argv[1], "stats")) { print_stats(open_map(o_dir, "early_stats", 4, sizeof(struct estats))); return 0; }
    if (!strcmp(argv[1], "run")) return cmd_run();
    if (!strcmp(argv[1], "replay")) return cmd_replay();
    fprintf(stderr, "lenh la: %s\n", argv[1]); return 2;
}

/* rf_agent.c - Agent phan loai bang Random Forest, thay cho mock_policy_agent.
 *
 * Che do board:  doc flow_windows (XDP) -> 20 dac trung -> RF -> ghi policy_map.
 * Che do --csv:  doc file CSV (cot len_i, iat_i, dir_i) -> in nhan; dung de doi chieu
 *                voi Python truoc khi chay tren board.
 *
 * Bo cuc map (suy ra tu flow_contract.h va tu ban dump policy_map tren board):
 *   flow_windows: key 40B  = flow_key(24) + segment_started_ns(8) + index(8)
 *                 value 2072B = emit_ts_ns, observed_packets, version, n, packets[128]
 *   policy_map:   key 24B  = flow_key (chep nguyen tu key cua window)
 *                 value 16B = class_id(u8) dscp(u8) pad(u16) generation(u32) expire_ns(u64, CLOCK_MONOTONIC)
 * Agent kiem tra kich thuoc key/value cua hai map luc khoi dong va dung neu khong khop.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <linux/bpf.h>
#include <signal.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "rf_core.h"

struct flow_packet {
    uint64_t ts_ns;
    uint32_t len_bytes;
    uint16_t ipv4_len_bytes;
    uint8_t direction;
    uint8_t reserved;
};
struct flow_window_record {
    uint64_t emit_ts_ns;
    uint64_t observed_packets;
    uint32_t version;
    uint32_t n;
    struct flow_packet packets[128];
};
struct flow_window_key {
    uint8_t flow[24]; /* a.addr(4, network) a.port(2, host) pad(2) | b... | proto(1) pad(7) */
    uint64_t segment_started_ns;
    uint64_t index;
};
struct policy_value {
    uint8_t class_id;
    uint8_t dscp;
    uint16_t pad;
    uint32_t generation;
    uint64_t expire_ns;
};
_Static_assert(sizeof(struct flow_packet) == 16, "flow_packet");
_Static_assert(sizeof(struct flow_window_record) == 2072, "flow_window_record");
_Static_assert(sizeof(struct flow_window_key) == 40, "flow_window_key");
_Static_assert(sizeof(struct policy_value) == 16, "policy_value");

struct class_map { uint8_t class_id, dscp; };

struct options {
    const char *model, *windows, *policy, *csv, *csv_out, *run_id, *gc_states, *gc_queue;
    int l2_add, min_len_down, ttl_sec, max_age_sec, interval_ms;
    int watch, dry_run, consume, first_only, verbose, proto, overwrite;
    int gc_interval_sec, gc_idle_sec, gc_done_idle_sec;
    int csv_max_kb, csv_keep;
    double min_proba;
    struct class_map map[RF_MAX_CLASSES];
};

static volatile sig_atomic_t stop_flag;
static void on_signal(int s) { (void)s; stop_flag = 1; }

static uint64_t ptr_u64(const void *p) { return (uint64_t)(unsigned long)p; }
static long sys_bpf(int cmd, union bpf_attr *attr) { return syscall(__NR_bpf, cmd, attr, sizeof(*attr)); }

static int map_open(const char *path)
{
    union bpf_attr a;
    memset(&a, 0, sizeof(a));
    a.pathname = ptr_u64(path);
    return (int)sys_bpf(BPF_OBJ_GET, &a);
}
static int map_sizes(int fd, uint32_t *key, uint32_t *value)
{
    struct bpf_map_info info;
    union bpf_attr a;
    memset(&info, 0, sizeof(info));
    memset(&a, 0, sizeof(a));
    a.info.bpf_fd = (uint32_t)fd;
    a.info.info_len = sizeof(info);
    a.info.info = ptr_u64(&info);
    if (sys_bpf(BPF_OBJ_GET_INFO_BY_FD, &a)) return -1;
    *key = info.key_size; *value = info.value_size;
    return 0;
}
static int map_next(int fd, const void *key, void *next)
{
    union bpf_attr a;
    memset(&a, 0, sizeof(a));
    a.map_fd = (uint32_t)fd; a.key = ptr_u64(key); a.next_key = ptr_u64(next);
    return (int)sys_bpf(BPF_MAP_GET_NEXT_KEY, &a);
}
static int map_lookup(int fd, const void *key, void *value)
{
    union bpf_attr a;
    memset(&a, 0, sizeof(a));
    a.map_fd = (uint32_t)fd; a.key = ptr_u64(key); a.value = ptr_u64(value);
    return (int)sys_bpf(BPF_MAP_LOOKUP_ELEM, &a);
}
static int map_lookup_locked(int fd, const void *key, void *value)
{
    union bpf_attr a;
    memset(&a, 0, sizeof(a));
    a.map_fd = (uint32_t)fd; a.key = ptr_u64(key); a.value = ptr_u64(value); a.flags = BPF_F_LOCK;
    return (int)sys_bpf(BPF_MAP_LOOKUP_ELEM, &a);
}
static int queue_push(int fd, const void *value)
{
    union bpf_attr a;
    memset(&a, 0, sizeof(a));
    a.map_fd = (uint32_t)fd; a.key = 0; a.value = ptr_u64(value); a.flags = BPF_ANY;
    return (int)sys_bpf(BPF_MAP_UPDATE_ELEM, &a);
}
static int map_update(int fd, const void *key, const void *value)
{
    union bpf_attr a;
    memset(&a, 0, sizeof(a));
    a.map_fd = (uint32_t)fd; a.key = ptr_u64(key); a.value = ptr_u64(value); a.flags = BPF_ANY;
    return (int)sys_bpf(BPF_MAP_UPDATE_ELEM, &a);
}
static int map_delete(int fd, const void *key)
{
    union bpf_attr a;
    memset(&a, 0, sizeof(a));
    a.map_fd = (uint32_t)fd; a.key = ptr_u64(key);
    return (int)sys_bpf(BPF_MAP_DELETE_ELEM, &a);
}

static uint64_t now_mono_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* ---- bo nho cac window da xu ly (flow_windows toi da 128 phan tu) ---- */
#define SEEN_MAX 2048
static struct flow_window_key seen[SEEN_MAX];
static unsigned seen_count, seen_next;
static int seen_has(const struct flow_window_key *k)
{
    for (unsigned i = 0; i < seen_count; i++)
        if (!memcmp(&seen[i], k, sizeof(*k))) return 1;
    return 0;
}
static void seen_add(const struct flow_window_key *k)
{
    seen[seen_next] = *k;
    seen_next = (seen_next + 1) % SEEN_MAX;
    if (seen_count < SEEN_MAX) seen_count++;
}

static void set_default_map(const struct rf_model *m, struct options *o)
{
    /* class_id: 1 Online_Gaming(1:10) 2 Video_Call(1:20) 3 Video_Streaming(1:30) 4 File_Download(1:40); 0 = khong ghi */
    for (uint32_t c = 0; c < m->n_classes; c++) {
        const char *n = m->class_name[c];
        struct class_map v = {0, 0};
        if (!strcmp(n, "Game")) v = (struct class_map){1, 46};
        else if (!strcmp(n, "Voice")) v = (struct class_map){2, 46};
        else if (!strcmp(n, "RTVideo")) v = (struct class_map){2, 34};
        else if (!strcmp(n, "VStream")) v = (struct class_map){3, 26};
        o->map[c] = v; /* Background va lop la: khong ghi policy -> hang doi mac dinh */
    }
}

/* --map "Game=1:46,Voice=2:46,Background=0:0" */
static int parse_map(const struct rf_model *m, struct options *o, const char *spec)
{
    char buf[512], *tok, *save = NULL;
    snprintf(buf, sizeof(buf), "%s", spec);
    for (tok = strtok_r(buf, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
        char name[32];
        int cid, dscp, found = 0;
        if (sscanf(tok, "%31[^=]=%d:%d", name, &cid, &dscp) != 3 || cid < 0 || cid > 255 || dscp < 0 || dscp > 63) return -1;
        for (uint32_t c = 0; c < m->n_classes; c++)
            if (!strcmp(m->class_name[c], name)) { o->map[c] = (struct class_map){(uint8_t)cid, (uint8_t)dscp}; found = 1; }
        if (!found) return -1;
    }
    return 0;
}

static void print_features(const float *f)
{
    printf("FEATURES");
    for (int i = 0; i < RF_N_FEATURES; i++) printf(" %.9g", f[i]);
    printf("\n");
}

/* ------------------------------ che do CSV ------------------------------ */
static int run_csv(const struct rf_model *m, const struct options *o)
{
    FILE *f = fopen(o->csv, "r");
    size_t cap = 1 << 16;
    char *line = malloc(cap);
    int n = (int)m->window_n, col_len[RF_MAX_N], col_iat[RF_MAX_N], col_dir[RF_MAX_N], ncol = 0, row = 0;
    if (!f || !line) { fprintf(stderr, "ERROR: khong mo duoc %s\n", o->csv); return 1; }
    for (int i = 0; i < n; i++) col_len[i] = col_iat[i] = col_dir[i] = -1;
    if (getline(&line, &cap, f) < 0) { fprintf(stderr, "ERROR: file rong\n"); return 1; }
    for (char *p = line, *tok; (tok = strsep(&p, ",\r\n")) != NULL; ncol++) {
        int idx;
        char tail;
        if (sscanf(tok, "len_%d%c", &idx, &tail) == 1 && idx >= 1 && idx <= n) col_len[idx - 1] = ncol;
        else if (sscanf(tok, "iat_%d%c", &idx, &tail) == 1 && idx >= 1 && idx <= n) col_iat[idx - 1] = ncol;
        else if (sscanf(tok, "dir_%d%c", &idx, &tail) == 1 && idx >= 1 && idx <= n) col_dir[idx - 1] = ncol;
    }
    for (int i = 0; i < n; i++)
        if (col_len[i] < 0 || col_iat[i] < 0 || col_dir[i] < 0) {
            fprintf(stderr, "ERROR: CSV thieu cot len_%d/iat_%d/dir_%d (model can N=%d)\n", i + 1, i + 1, i + 1, n);
            return 1;
        }
    printf("row,pred,label,proba\n");
    while (getline(&line, &cap, f) >= 0) {
        static double cell[4096];
        double len[RF_MAX_N], iat[RF_MAX_N], proba[RF_MAX_CLASSES];
        uint8_t dir[RF_MAX_N];
        float feat[RF_N_FEATURES];
        int c = 0, pred;
        for (char *p = line, *tok; (tok = strsep(&p, ",\r\n")) != NULL && c < 4096; c++) cell[c] = atof(tok);
        if (c < 3 * n) continue;
        for (int i = 0; i < n; i++) {
            double l = cell[col_len[i]] + o->l2_add;
            dir[i] = cell[col_dir[i]] != 0;
            if (!dir[i] && l < o->min_len_down) l = o->min_len_down;
            len[i] = l > 1514 ? 1514 : l;
            iat[i] = cell[col_iat[i]];
        }
        rf_features(len, iat, dir, n, feat);
        pred = rf_predict(m, feat, proba);
        printf("%d,%d,%s,%.4f\n", row++, pred, m->class_name[pred], proba[pred]);
        if (o->verbose) print_features(feat);
    }
    return 0;
}

/* ------------------- ghi CSV co xoay vong (gioi han dung luong) -------------------
 * File dang ghi: PATH. Khi vuot --csv-max-kb: PATH -> PATH.1 -> ... -> PATH.<keep>, ban cu nhat bi xoa.
 * Dung luong toi da tren dia ~ (keep + 1) * max_kb. Cot len/iat/dir cung ten voi export_windows
 * nen doc lai duoc bang "rf_agent --csv". */
struct csv_log { FILE *f; long bytes; unsigned rows, rotations, errors; };
static struct csv_log clog;

static int csv_open(const struct options *o, int n)
{
    clog.f = fopen(o->csv_out, "a");
    if (!clog.f) return -1;
    fseek(clog.f, 0, SEEK_END);
    clog.bytes = ftell(clog.f);
    if (clog.bytes == 0) {
        clog.bytes += fprintf(clog.f, "file,category,app,platform,flow_id,subflow_idx,num_packets");
        for (int i = 1; i <= n; i++) clog.bytes += fprintf(clog.f, ",len_%d", i);
        for (int i = 1; i <= n; i++) clog.bytes += fprintf(clog.f, ",iat_%d", i);
        for (int i = 1; i <= n; i++) clog.bytes += fprintf(clog.f, ",dir_%d", i);
        clog.bytes += fprintf(clog.f, ",emit_ts_ns,ip_a,port_a,ip_b,port_b,proto,pred,label,proba,class_id\n");
        fflush(clog.f);
    }
    return 0;
}

static void csv_rotate(const struct options *o, int n)
{
    char from[512], to[512];
    fclose(clog.f);
    clog.f = NULL;
    if (o->csv_keep <= 0) {
        remove(o->csv_out);
    } else {
        snprintf(to, sizeof(to), "%s.%d", o->csv_out, o->csv_keep);
        remove(to);
        for (int i = o->csv_keep - 1; i >= 1; i--) {
            snprintf(from, sizeof(from), "%s.%d", o->csv_out, i);
            snprintf(to, sizeof(to), "%s.%d", o->csv_out, i + 1);
            rename(from, to);
        }
        snprintf(to, sizeof(to), "%s.1", o->csv_out);
        rename(o->csv_out, to);
    }
    clog.rotations++;
    if (csv_open(o, n)) clog.errors++;
}

static uint64_t flow_id64(const uint8_t *k) /* FNV-1a 64 tren flow key; KHAC flow_id cua export_windows */
{
    uint64_t h = 1469598103934665603ull;
    for (int i = 0; i < 24; i++) { h ^= k[i]; h *= 1099511628211ull; }
    return h;
}

static void csv_write(const struct options *o, const struct flow_window_key *key, uint64_t emit_ts, int n,
                      const double *len, const double *iat, const uint8_t *dir, int pred, const char *label, double proba, int class_id)
{
    const uint8_t *k = key->flow;
    uint16_t pa, pb;
    int w;
    if (!clog.f) return;
    memcpy(&pa, k + 4, 2);
    memcpy(&pb, k + 12, 2);
    w = fprintf(clog.f, "%s,,,,%llu,%llu,%d", o->run_id, (unsigned long long)flow_id64(k), (unsigned long long)key->index, n);
    for (int i = 0; i < n; i++) w += fprintf(clog.f, ",%.0f", len[i]);
    for (int i = 0; i < n; i++) w += fprintf(clog.f, ",%.6f", iat[i]);
    for (int i = 0; i < n; i++) w += fprintf(clog.f, ",%u", dir[i]);
    w += fprintf(clog.f, ",%llu,%u.%u.%u.%u,%u,%u.%u.%u.%u,%u,%u,%d,%s,%.4f,%d\n", (unsigned long long)emit_ts,
                 k[0], k[1], k[2], k[3], pa, k[8], k[9], k[10], k[11], pb, k[16], pred, label, proba, class_id);
    if (w < 0 || fflush(clog.f)) { clog.errors++; return; }
    clog.bytes += w;
    clog.rows++;
    if (clog.bytes >= (long)o->csv_max_kb * 1024) csv_rotate(o, n);
}

/* ------------------------------ che do board ------------------------------ */
struct counters { unsigned visited, classified, writes, no_policy, low_conf, old, n_mismatch, filtered, failures, consumed, kept; };

static void describe_flow(const uint8_t *k, char *out, size_t len)
{
    uint16_t pa, pb;
    memcpy(&pa, k + 4, 2);
    memcpy(&pb, k + 12, 2);
    snprintf(out, len, "%u.%u.%u.%u:%u <-> %u.%u.%u.%u:%u proto=%u", k[0], k[1], k[2], k[3], pa, k[8], k[9], k[10], k[11], pb, k[16]);
}

static void scan_once(const struct rf_model *m, const struct options *o, int wfd, int pfd, struct counters *ct)
{
    struct flow_window_key key, next;
    static struct flow_window_record rec;
    const void *prev = NULL;
    int n = (int)m->window_n, guard = 0;
    static int warned_n;

    while (!stop_flag && guard++ < 100000 && map_next(wfd, prev, &next) == 0) {
        double len[RF_MAX_N], iat[RF_MAX_N], proba[RF_MAX_CLASSES];
        uint8_t dir[RF_MAX_N];
        float feat[RF_N_FEATURES];
        char desc[96];
        uint64_t now;
        int pred;

        key = next;
        prev = &key;
        ct->visited++;
        if (seen_has(&key)) continue;
        if (map_lookup(wfd, &key, &rec)) continue; /* vua bi exporter xoa: bo qua */

        /* window bi loc / cu / sai N: van xoa khi --consume, de flow_windows khong day */
/* khong boc do{}while(0): "continue" phai thoat vong while ben ngoai */
#define SKIP_WINDOW() { seen_add(&key); \
            if (o->consume && map_delete(wfd, &key) == 0) { ct->consumed++; prev = NULL; } \
            continue; }
        if (o->proto && key.flow[16] != o->proto) { ct->filtered++; SKIP_WINDOW(); }
        if (o->first_only && key.index != 0) { ct->filtered++; SKIP_WINDOW(); }
        if (rec.n != (uint32_t)n) {
            ct->n_mismatch++;
            if (!warned_n) {
                fprintf(stderr, "WARNING: window co n=%u nhung model can N=%d. Cau hinh lai XDP: configure_flow --n %d\n", rec.n, n, n);
                warned_n = 1;
            }
            SKIP_WINDOW();
        }
        now = now_mono_ns();
        if (o->max_age_sec > 0 && now > rec.emit_ts_ns && now - rec.emit_ts_ns > (uint64_t)o->max_age_sec * 1000000000ull) {
            ct->old++;
            SKIP_WINDOW();
        }

        for (int i = 0; i < n; i++) {
            double l = (double)rec.packets[i].len_bytes + o->l2_add;
            dir[i] = rec.packets[i].direction != 0;
            if (!dir[i] && l < o->min_len_down) l = o->min_len_down; /* dem Ethernet nhu luc capture */
            len[i] = l > 1514 ? 1514 : l;
            if (i == 0 || rec.packets[i].ts_ns < rec.packets[i - 1].ts_ns) iat[i] = 0;
            else iat[i] = rint((double)(rec.packets[i].ts_ns - rec.packets[i - 1].ts_ns) / 1000.0) / 1e6;
        }
        rf_features(len, iat, dir, n, feat);
        pred = rf_predict(m, feat, proba);
        ct->classified++;
        seen_add(&key);
        describe_flow(key.flow, desc, sizeof(desc));
        if (o->verbose) print_features(feat);
        csv_write(o, &key, rec.emit_ts_ns, n, len, iat, dir, pred, m->class_name[pred], proba[pred],
                  proba[pred] < o->min_proba ? 0 : o->map[pred].class_id);

        if (o->map[pred].class_id == 0) {
            ct->no_policy++;
            printf("CLASSIFY %s win=%llu => %s p=%.2f (khong ghi policy)\n", desc, (unsigned long long)key.index, m->class_name[pred], proba[pred]);
        } else if (proba[pred] < o->min_proba) {
            ct->low_conf++;
            printf("CLASSIFY %s win=%llu => %s p=%.2f (duoi nguong %.2f, khong ghi)\n", desc, (unsigned long long)key.index, m->class_name[pred], proba[pred], o->min_proba);
        } else {
            struct policy_value pv = {0};
            pv.class_id = o->map[pred].class_id;
            pv.dscp = o->map[pred].dscp;
            pv.generation = 1;
            pv.expire_ns = now + (uint64_t)o->ttl_sec * 1000000000ull;
            struct policy_value cur;
            if (!o->dry_run && !o->overwrite && map_lookup(pfd, key.flow, &cur) == 0 && cur.expire_ns > now) {
                /* nhan cu con han: khong ghi de (vd window moi sinh ra sau khi ECM da tang toc flow) */
                ct->kept++;
                printf("KEEP %s win=%llu => %s p=%.2f bo qua, giu nhan cu class_id=%u (con %llus)\n", desc, (unsigned long long)key.index,
                       m->class_name[pred], proba[pred], cur.class_id, (unsigned long long)((cur.expire_ns - now) / 1000000000ull));
            } else if (o->dry_run) {
                printf("DRY-RUN %s win=%llu => %s p=%.2f class_id=%u dscp=%u ttl=%ds\n", desc, (unsigned long long)key.index, m->class_name[pred], proba[pred], pv.class_id, pv.dscp, o->ttl_sec);
            } else if (map_update(pfd, key.flow, &pv)) {
                ct->failures++;
                fprintf(stderr, "ERROR: ghi policy_map that bai: %s\n", strerror(errno));
            } else {
                ct->writes++;
                printf("POLICY %s win=%llu => %s p=%.2f class_id=%u dscp=%u ttl=%ds\n", desc, (unsigned long long)key.index, m->class_name[pred], proba[pred], pv.class_id, pv.dscp, o->ttl_sec);
            }
        }
        if (o->consume) {
            if (map_delete(wfd, &key) == 0) { ct->consumed++; prev = NULL; } /* xoa xong thi duyet lai tu dau */
        }
    }
}

/* ---------- don flow_states (GC) va gia han nhan cho flow con song ----------
 * flow_state (RC1 + bidir v2): lock u32 | pad u32 | last_seen_ns u64 @8 | segment_start_ns u64 @16 |
 * window_n u32 @24 | first_window_done u32 @28 | gc_retiring u32 @32 | pad u32 | acc: packets_seen @40,
 * next_window_index @48, filled u32 @56 ... Tong 2112 byte (FLOW_MAX_N = 128).
 * Agent chi DAY khoa vao flow_gc_requests; kernel kiem tra lai (idle-sec cua flow_config) roi moi xoa. */
#define FS_SIZE 2112u
struct gc_counters { unsigned scans, states, done, queued, refreshed, queue_full; };
/* khoa da dua vao hang doi gan day: kernel chi lay 1 yeu cau moi goi tin, nen khong day lai cung khoa
 * cho toi khi no bien mat hoac qua QREC_HOLD_S giay (kernel co the da tu choi vi flow vua co goi moi) */
#define QREC_MAX 1024
#define QREC_HOLD_S 30
static struct { uint8_t key[24]; uint64_t t; } qrec[QREC_MAX];
static unsigned qrec_n;
static int qrec_recent(const uint8_t *k, uint64_t now)
{
    for (unsigned i = 0; i < qrec_n; i++)
        if (!memcmp(qrec[i].key, k, 24)) return now - qrec[i].t < (uint64_t)QREC_HOLD_S * 1000000000ull;
    return 0;
}
static void qrec_add(const uint8_t *k, uint64_t now)
{
    unsigned slot = qrec_n, oldest = 0;
    for (unsigned i = 0; i < qrec_n; i++) {
        if (!memcmp(qrec[i].key, k, 24)) { slot = i; break; }
        if (qrec[i].t < qrec[oldest].t) oldest = i;
    }
    if (slot == qrec_n) { if (qrec_n < QREC_MAX) qrec_n++; else slot = oldest; }
    memcpy(qrec[slot].key, k, 24); qrec[slot].t = now;
}
static void gc_once(const struct options *o, int sfd, int qfd, int pfd, struct gc_counters *g)
{
    static uint8_t val[FS_SIZE];
    uint8_t key[24], next[24];
    const void *prev = NULL;
    uint64_t now = now_mono_ns();
    unsigned states = 0, done_n = 0, queued = 0, refreshed = 0, guard = 0;
    int full = 0;
    while (guard++ < 65536 && map_next(sfd, prev, next) == 0) {
        uint64_t last; uint32_t done, retiring, filled;
        memcpy(key, next, sizeof(key)); prev = key;
        if (map_lookup_locked(sfd, key, val)) continue;
        states++;
        memcpy(&last, val + 8, 8); memcpy(&done, val + 28, 4); memcpy(&retiring, val + 32, 4); memcpy(&filled, val + 56, 4);
        (void)filled;
        if (done) done_n++;
        uint64_t idle = now > last ? now - last : 0;
        uint64_t limit = (uint64_t)(done ? o->gc_done_idle_sec : o->gc_idle_sec) * 1000000000ull;
        if (!retiring && idle > limit) {
            if (full || qrec_recent(key, now)) continue;
            if (queue_push(qfd, key) == 0) { queued++; qrec_add(key, now); }
            else if (errno == E2BIG || errno == ENOSPC) full = 1;
            continue;
        }
        /* flow da co nhan va van thay goi gan day: gia han nhan de cuoc goi dai khong roi ve lop mac dinh */
        if (done && pfd >= 0 && !o->dry_run && idle <= (uint64_t)o->gc_idle_sec * 1000000000ull) {
            struct policy_value pv;
            uint64_t ttl = (uint64_t)o->ttl_sec * 1000000000ull;
            if (map_lookup(pfd, key, &pv) == 0 && pv.expire_ns > now && pv.expire_ns - now < ttl / 2) {
                pv.expire_ns = now + ttl;
                if (map_update(pfd, key, &pv) == 0) refreshed++;
            }
        }
    }
    g->scans++; g->states = states; g->done = done_n; g->queued += queued; g->refreshed += refreshed; g->queue_full += (unsigned)full;
    if (queued || refreshed || full)
        printf("GC states=%u done=%u queued=%u refreshed=%u%s (tong queued=%u refreshed=%u)\n", states, done_n, queued, refreshed,
               full ? " QUEUE_FULL" : "", g->queued, g->refreshed);
}

static void usage(void)
{
    fprintf(stderr,
        "Dung:\n"
        "  rf_agent --model M.bin --windows PIN --policy PIN [tuy chon]     (tren board)\n"
        "  rf_agent --model M.bin --csv FILE [--l2-add K] [--verbose]       (doi chieu offline)\n"
        "Tuy chon:\n"
        "  --l2-add K        cong K byte vao Length truoc khi tinh (0 neu XDP --length-mode l2; 14 neu ipv4). Mac dinh 0\n"
        "  --min-len-down L  goi chieu xuong ngan hon L byte duoc tinh la L (dem toi thieu Ethernet, giong\n"
        "                    cach may client ghi PCAP khi train), mac dinh 60; 0 = tat\n"
        "  --ttl-sec S       thoi han policy, mac dinh 60\n"
        "  --max-age-sec S   bo qua window cu hon S giay, mac dinh 5 (0 = khong gioi han)\n"
        "  --interval-ms MS  chu ky quet khi --watch, mac dinh 200\n"
        "  --watch           chay lien tuc den khi Ctrl+C\n"
        "  --dry-run         chi in nhan, khong ghi policy_map\n"
        "  --consume         xoa window khoi flow_windows sau khi phan loai, ke ca khi --dry-run (khong dung chung voi export_windows)\n"
        "  --csv-out PATH    ghi moi window da phan loai ra CSV (len/iat/dir + nhan), co xoay vong\n"
        "  --csv-max-kb K    xoay file khi vuot K KB, mac dinh 1024\n"
        "  --csv-keep R      so file cu giu lai (PATH.1..PATH.R), mac dinh 1; 0 = chi giu file dang ghi\n"
        "  --run-id TEN      gia tri cot dau tien cua CSV, mac dinh rf_agent\n"
        "  --first-only      chi phan loai window dau tien cua moi flow\n"
        "  --proto any|udp|tcp   mac dinh any\n"
        "  --min-proba P     chi ghi policy khi xac suat >= P, mac dinh 0\n"
        "  --map SPEC        vi du Game=1:46,Voice=2:46,RTVideo=2:34,VStream=3:26,Background=0:0 (class_id 0 = khong ghi)\n"
        "  --verbose         in 20 dac trung cua moi window\n"
        "  --overwrite       cho phep ghi de nhan con han (mac dinh: giu nhan cu, in KEEP)\n"
        "GC flow_states (mac dinh bat khi co --watch; can XDP/TC bidir v2 va configure_flow --gc-allow-partial-discard 1):\n"
        "  --gc-interval-sec S   chu ky quet flow_states, mac dinh 5; 0 = tat GC\n"
        "  --gc-idle-sec S       flow CHUA co window 0 im lang qua S giay -> dua vao hang doi GC, mac dinh 30\n"
        "  --gc-done-idle-sec S  flow DA co window 0 im lang qua S giay -> dua vao hang doi GC, mac dinh 120\n"
        "  --gc-states PIN / --gc-queue PIN   mac dinh: flow_states / flow_gc_requests cung thu muc voi --windows\n"
        "  Flow da co nhan va con thay goi trong --gc-idle-sec duoc gia han nhan (khi con < 1/2 TTL).\n");
}

int main(int argc, char **argv)
{
    struct options o = {.min_len_down = 60, .ttl_sec = 60, .max_age_sec = 5, .interval_ms = 200, .csv_max_kb = 1024, .csv_keep = 1, .run_id = "rf_agent",
                        .gc_interval_sec = 5, .gc_idle_sec = 30, .gc_done_idle_sec = 120};
    struct gc_counters gcc = {0};
    int sfd = -1, qfd = -1;
    uint64_t next_gc = 0;
    static char sp_buf[512], qp_buf[512];
    struct rf_model m;
    struct counters ct = {0};
    const char *map_spec = NULL;
    uint32_t ks, vs;
    int wfd, pfd = -1;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--watch")) o.watch = 1;
        else if (!strcmp(a, "--dry-run")) o.dry_run = 1;
        else if (!strcmp(a, "--consume")) o.consume = 1;
        else if (!strcmp(a, "--first-only")) o.first_only = 1;
        else if (!strcmp(a, "--verbose")) o.verbose = 1;
        else if (!strcmp(a, "--overwrite")) o.overwrite = 1;
        else if (!v) { usage(); return 2; }
        else if (!strcmp(a, "--model")) { o.model = v; i++; }
        else if (!strcmp(a, "--windows")) { o.windows = v; i++; }
        else if (!strcmp(a, "--policy")) { o.policy = v; i++; }
        else if (!strcmp(a, "--csv")) { o.csv = v; i++; }
        else if (!strcmp(a, "--csv-out")) { o.csv_out = v; i++; }
        else if (!strcmp(a, "--csv-max-kb")) { o.csv_max_kb = atoi(v); i++; }
        else if (!strcmp(a, "--csv-keep")) { o.csv_keep = atoi(v); i++; }
        else if (!strcmp(a, "--run-id")) { o.run_id = v; i++; }
        else if (!strcmp(a, "--l2-add")) { o.l2_add = atoi(v); i++; }
        else if (!strcmp(a, "--min-len-down")) { o.min_len_down = atoi(v); i++; }
        else if (!strcmp(a, "--ttl-sec")) { o.ttl_sec = atoi(v); i++; }
        else if (!strcmp(a, "--max-age-sec")) { o.max_age_sec = atoi(v); i++; }
        else if (!strcmp(a, "--interval-ms")) { o.interval_ms = atoi(v); i++; }
        else if (!strcmp(a, "--min-proba")) { o.min_proba = atof(v); i++; }
        else if (!strcmp(a, "--map")) { map_spec = v; i++; }
        else if (!strcmp(a, "--gc-interval-sec")) { o.gc_interval_sec = atoi(v); i++; }
        else if (!strcmp(a, "--gc-idle-sec")) { o.gc_idle_sec = atoi(v); i++; }
        else if (!strcmp(a, "--gc-done-idle-sec")) { o.gc_done_idle_sec = atoi(v); i++; }
        else if (!strcmp(a, "--gc-states")) { o.gc_states = v; i++; }
        else if (!strcmp(a, "--gc-queue")) { o.gc_queue = v; i++; }
        else if (!strcmp(a, "--proto")) {
            if (!strcmp(v, "udp")) o.proto = 17; else if (!strcmp(v, "tcp")) o.proto = 6; else if (!strcmp(v, "any")) o.proto = 0; else { usage(); return 2; }
            i++;
        } else { usage(); return 2; }
    }
    if (o.gc_interval_sec < 0 || o.gc_idle_sec < 1 || o.gc_done_idle_sec < 1) { usage(); return 2; }
    if (!o.model || (!o.csv && !o.windows) || o.ttl_sec <= 0 || o.interval_ms < 10 || o.l2_add < 0 || o.l2_add > 64 || o.min_len_down < 0 || o.min_len_down > 128) { usage(); return 2; }
    if (rf_load(&m, o.model)) { fprintf(stderr, "ERROR: khong nap duoc model %s\n", o.model); return 1; }
    set_default_map(&m, &o);
    if (map_spec && parse_map(&m, &o, map_spec)) { fprintf(stderr, "ERROR: --map khong hop le\n"); return 2; }

    fprintf(stderr, "Model: %u cay, N=%u, %u lop:", m.n_trees, m.window_n, m.n_classes);
    for (uint32_t c = 0; c < m.n_classes; c++) fprintf(stderr, " %s->%u/%u", m.class_name[c], o.map[c].class_id, o.map[c].dscp);
    fprintf(stderr, "\n");

    if (o.csv) return run_csv(&m, &o);

    if (!o.policy && !o.dry_run) { fprintf(stderr, "ERROR: can --policy (hoac --dry-run)\n"); return 2; }
    wfd = map_open(o.windows);
    if (wfd < 0) { fprintf(stderr, "ERROR: khong mo duoc %s: %s\n", o.windows, strerror(errno)); return 1; }
    if (map_sizes(wfd, &ks, &vs) || ks != sizeof(struct flow_window_key) || vs != sizeof(struct flow_window_record)) {
        fprintf(stderr, "ERROR: flow_windows co key=%u value=%u, can 40/2072. Dung de tranh doc sai.\n", ks, vs);
        return 1;
    }
    if (o.policy) {
        pfd = map_open(o.policy);
        if (pfd < 0) { fprintf(stderr, "ERROR: khong mo duoc %s: %s\n", o.policy, strerror(errno)); return 1; }
        if (map_sizes(pfd, &ks, &vs) || ks != 24 || vs != sizeof(struct policy_value)) {
            fprintf(stderr, "ERROR: policy_map co key=%u value=%u, can 24/16. Dung de tranh ghi sai.\n", ks, vs);
            return 1;
        }
    }
    if (o.watch && o.gc_interval_sec > 0) {
        const char *slash = strrchr(o.windows, '/');
        int dl = slash ? (int)(slash - o.windows) : 1;
        const char *dir = slash ? o.windows : ".";
        if (!o.gc_states) { snprintf(sp_buf, sizeof(sp_buf), "%.*s/flow_states", dl, dir); o.gc_states = sp_buf; }
        if (!o.gc_queue) { snprintf(qp_buf, sizeof(qp_buf), "%.*s/flow_gc_requests", dl, dir); o.gc_queue = qp_buf; }
        sfd = map_open(o.gc_states); qfd = map_open(o.gc_queue);
        if (sfd < 0 || qfd < 0) { fprintf(stderr, "ERROR: khong mo duoc %s / %s: %s (tat GC bang --gc-interval-sec 0)\n", o.gc_states, o.gc_queue, strerror(errno)); return 1; }
        if (map_sizes(sfd, &ks, &vs) || ks != 24 || vs != FS_SIZE) {
            fprintf(stderr, "ERROR: flow_states co key=%u value=%u, can 24/%u. Dung de tranh doc sai.\n", ks, vs, FS_SIZE);
            return 1;
        }
        fprintf(stderr, "GC: moi %ds; flow chua xong > %ds, flow da xong > %ds -> hang doi GC; gia han nhan khi flow con song\n",
                o.gc_interval_sec, o.gc_idle_sec, o.gc_done_idle_sec);
    }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    if (o.csv_out) {
        if (o.csv_max_kb < 16 || o.csv_keep < 0 || o.csv_keep > 99 || strlen(o.csv_out) > 480 || strchr(o.run_id, ',')) { usage(); return 2; }
        if (csv_open(&o, (int)m.window_n)) { fprintf(stderr, "ERROR: khong mo duoc %s: %s\n", o.csv_out, strerror(errno)); return 1; }
        fprintf(stderr, "CSV: %s, xoay khi vuot %d KB, giu %d file cu (toi da ~%d KB)\n", o.csv_out, o.csv_max_kb, o.csv_keep, o.csv_max_kb * (o.csv_keep + 1));
    }
    fprintf(stderr, "Agent: watch=%d dry-run=%d consume=%d l2-add=%d min-len-down=%d ttl=%ds max-age=%ds\n", o.watch, o.dry_run, o.consume, o.l2_add, o.min_len_down, o.ttl_sec, o.max_age_sec);

    do {
        struct counters before = ct;
        scan_once(&m, &o, wfd, pfd, &ct);
        if (!o.watch || ct.classified != before.classified || ct.n_mismatch != before.n_mismatch || ct.failures != before.failures)
            printf("RESULT visited=%u classified=%u policy_writes=%u kept=%u no_policy=%u low_conf=%u old=%u n_mismatch=%u filtered=%u consumed=%u failures=%u csv_rows=%u csv_rotations=%u csv_errors=%u\n",
                   ct.visited, ct.classified, ct.writes, ct.kept, ct.no_policy, ct.low_conf, ct.old, ct.n_mismatch, ct.filtered, ct.consumed, ct.failures, clog.rows, clog.rotations, clog.errors);
        if (sfd >= 0) {
            uint64_t t = now_mono_ns();
            if (t >= next_gc) { gc_once(&o, sfd, qfd, pfd, &gcc); next_gc = t + (uint64_t)o.gc_interval_sec * 1000000000ull; }
        }
        fflush(stdout);
        if (o.watch && !stop_flag) usleep((useconds_t)o.interval_ms * 1000);
    } while (o.watch && !stop_flag);
    if (clog.f) fclose(clog.f);
    return ct.failures ? 1 : 0;
}

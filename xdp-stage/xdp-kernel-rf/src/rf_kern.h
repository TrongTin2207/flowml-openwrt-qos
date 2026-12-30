/* SPDX-License-Identifier: GPL-2.0 */
/* Random Forest cua lab chay trong kernel (eBPF), so nguyen hoan toan.
 *
 * Phep tinh dac trung va so sanh nguong khop tung buoc voi /home/claude/kml/emul.py
 * (da do: trung nhan 99,998% voi rf_agent tren 358.042 cua so).
 *
 * Dau vao: ban ghi cua so 64 goi cua bo thu (flow_window_record).
 *   len  = min(len_bytes + RF_L2_ADD, 1514); chieu xuong < 60 -> 60     (giong rf_agent --l2-add 14)
 *   iat  = rint((ts_i - ts_{i-1}) / 1000) micro giay, lam tron nua ve so chan; iat[0] bo
 *   dir  = direction (1 = chieu len)
 * Dac trung V[20] (int64, xem emul.py):
 *   0..7  len: min max mean std p25 p75 (x 2^16, byte) skew kurt (x 2^24)
 *   8..15 iat: min max mean std p25 p75 (x 2^16, micro giay) skew kurt (x 2^24)
 *   16 ti le goi chieu len (x 2^16)  17 ti le byte chieu len (x 2^24)
 *   18 thoi luong (x 2^16, micro giay)  19 toc do goi/s (x 2^16)
 * Cay: mang nut toan cuc rf_nodes; nut la co feat < 0; nguong da doi san sang cung thang
 * voi V (tools/rf_export.py). Gia tri la: xac suat lop x 2^30.
 */
#ifndef RF_KERN_H
#define RF_KERN_H

#define RF_N 64U
#define RF_NF 20U
#define RF_NC 5U
#define RF_MAX_TREES 16U
#define RF_MAX_NODES 65536U
#define RF_MAX_DEPTH 32U
#define RF_L2_ADD 14U
#define RF_MIN_LEN_DOWN 60U
#define RF_QF 16
#define RF_QR 24
#define RF_QZ 24
#define RF_K 25

struct rf_node {
    __s32 feat;          /* < 0: la */
    __s32 left;          /* chi so toan cuc */
    __s32 right;
    __u32 pad;
    __s64 thr;           /* re trai neu V[feat] <= thr */
    __u32 val[RF_NC];    /* xac suat lop x 2^30 (chi dung o la) */
    __u32 pad2;
};

struct rf_meta {
    __u32 n_trees;
    __u32 n_nodes;
    __u32 root[RF_MAX_TREES];
};

struct rf_result {
    __u64 t_first_ns;    /* goi dau tien cua cua so */
    __u64 t_last_ns;     /* goi thu 64 (cua so du) */
    __u64 t_done_ns;     /* phan loai xong */
    __u64 sum[RF_NC];    /* tong xac suat 10 cay x 2^30 */
    __s64 V[RF_NF];
    __u32 cls;
    __u32 status;        /* 0 = ok, khac 0 = loi (map, model) */
};

/* Vung lam viec per-CPU (stack eBPF chi 512 byte). Moi vong lap 64 phan tu chay qua bpf_loop
 * de verifier chi kiem than vong lap mot lan. */
struct rf_work {
    __u64 x[RF_N];
    __u64 s[RF_N];
    __u8 rank[RF_N];
    __u32 m, k;
    __u64 S, S2, Q2, sq, e;
    __s64 s3, s4;
    __u64 iq_n, iq_res, iq_bit;
    __u64 up, upb, tot, dur;
    struct rf_result r;
};

struct {
    __uint(type, BPF_MAP_TYPE_ARRAY);
    __uint(max_entries, RF_MAX_NODES);
    __type(key, __u32);
    __type(value, struct rf_node);
} rf_nodes SEC(".maps");

struct {
    __uint(type, BPF_MAP_TYPE_ARRAY);
    __uint(max_entries, 1);
    __type(key, __u32);
    __type(value, struct rf_meta);
} rf_meta SEC(".maps");

struct {
    __uint(type, BPF_MAP_TYPE_PERCPU_ARRAY);
    __uint(max_entries, 1);
    __type(key, __u32);
    __type(value, struct rf_work);
} rf_work_map SEC(".maps");

/* Ep trinh bien dich giu phep AND ngay truoc khi dung lam chi so (cho verifier thay gioi han). */
#define RF_MASK(v, m) ({ __u64 __t = (v); asm volatile("%0 &= " #m : "+r"(__t)); __t; })

static __always_inline __u32 rf_bitlen(__u64 v)
{
    __u32 n = 0;
    if (v >> 32) { n += 32; v >>= 32; }
    if (v >> 16) { n += 16; v >>= 16; }
    if (v >> 8)  { n += 8;  v >>= 8; }
    if (v >> 4)  { n += 4;  v >>= 4; }
    if (v >> 2)  { n += 2;  v >>= 2; }
    if (v >> 1)  { n += 1;  v >>= 1; }
    return n + (__u32)v;
}

static __always_inline struct rf_work *rf_w(void)
{
    __u32 z = 0;
    return bpf_map_lookup_elem(&rf_work_map, &z);
}

/* sap xep theo hang: s[rank(x_i)] = x_i (bang nhau giu thu tu).
 * Vong trong khong re nhanh: gia tri < 2^62 nen a < b <=> bit 63 cua (a - b) bat. */
#define RF_LT(a, b) (((__u64)(a) - (__u64)(b)) >> 63)
/* Mot vong bpf_loop phang 64 x 64 (khong long nhau, de chay ca tren kernel cu):
 * k -> (i = k / 64, j = k % 64); rank[i] += [x_j dung truoc x_i]. Than vong khong re nhanh. */
static long rf_cmp_cb(__u32 k, void *ctx)
{
    struct rf_work *w = rf_w();
    if (!w) return 1;
    __u64 i = (k >> 6) & 63, j = k & 63, m = w->m;
    __u64 xi = w->x[i], xj = w->x[j];
    __u64 lt = RF_LT(xj, xi), gt = RF_LT(xi, xj);
    __u64 eq = 1 - lt - gt;
    w->rank[i] += (lt | (eq & RF_LT(j, i))) & RF_LT(j, m);
    return 0;
}

static long rf_place_cb(__u32 i, void *ctx)
{
    struct rf_work *w = rf_w();
    if (!w || i >= w->m || i >= RF_N) return 1;
    __u32 ii = RF_MASK(i, 63);
    w->s[RF_MASK(w->rank[ii], 63)] = w->x[ii];
    return 0;
}

static long rf_sum_cb(__u32 i, void *ctx)
{
    struct rf_work *w = rf_w();
    if (!w || i >= w->m || i >= RF_N) return 1;
    __u64 x = w->x[RF_MASK(i, 63)];
    __u64 v = x >> RF_MASK(w->k, 63);
    w->S += x; w->S2 += v; w->Q2 += v * v;
    return 0;
}

/* mot buoc cua thuat toan can bac hai so nguyen theo bit */
static long rf_isqrt_cb(__u32 i, void *ctx)
{
    struct rf_work *w = rf_w();
    if (!w || !w->iq_bit) return 1;
    __u64 b = w->iq_bit, r = w->iq_res, n = w->iq_n;
    if (n >= r + b) { w->iq_n = n - (r + b); w->iq_res = (r >> 1) + b; }
    else w->iq_res = r >> 1;
    w->iq_bit = b >> 2;
    return 0;
}

static __always_inline __u64 rf_isqrt(struct rf_work *w, __u64 n)
{
    w->iq_n = n; w->iq_res = 0;
    __u32 bl = rf_bitlen(n);
    w->iq_bit = n ? (1ULL << RF_MASK((bl - 1) & ~1U, 63)) : 0;
    bpf_loop(32, rf_isqrt_cb, NULL, 0);
    return w->iq_res;
}

static long rf_mom_cb(__u32 i, void *ctx)
{
    struct rf_work *w = rf_w();
    if (!w || i >= w->m || i >= RF_N || !w->sq) return 1;
    __u64 v = w->x[RF_MASK(i, 63)] >> RF_MASK(w->k, 63);
    __u64 mv = (__u64)w->m * v, S2 = w->S2;
    __u64 neg = mv < S2;
    __u64 ad = neg ? S2 - mv : mv - S2;
    __u64 za = (ad << RF_MASK(RF_QZ + w->e, 63)) / w->sq;   /* |z| x 2^24 */
    __u64 z2 = (za * za) >> RF_QZ;
    __s64 z3 = (__s64)((z2 * za) >> RF_QZ);
    __u64 z4 = (z2 * z2) >> RF_QZ;
    w->s3 += neg ? -z3 : z3;
    w->s4 += (__s64)z4;
    return 0;
}

/* 8 thong ke cua w->x[0..m-1] -> out[0..7] (xem dau file). */
static __always_inline int rf_stats8(struct rf_work *w, __s64 *out)
{
    __u32 m = w->m;
    if (m != 64 && m != 63) return -1;
    __builtin_memset(w->rank, 0, sizeof(w->rank));
    bpf_loop(RF_N * RF_N, rf_cmp_cb, NULL, 0);
    bpf_loop(m, rf_place_cb, NULL, 0);
    __u64 smin = w->s[0], smax = w->s[RF_MASK(m - 1, 63)];
    __u32 bl = rf_bitlen(smax);
    w->k = bl > RF_K ? bl - RF_K : 0;
    w->S = w->S2 = w->Q2 = 0;
    bpf_loop(m, rf_sum_cb, NULL, 0);
    __u64 S = w->S;
    out[0] = (__s64)(smin << RF_QF);
    out[1] = (__s64)(smax << RF_QF);
    out[2] = (__s64)((S << RF_QF) / m);
    if (m == 64) {   /* phan vi kieu numpy, noi suy tuyen tinh */
        out[4] = (__s64)((w->s[15] * 1 + w->s[16] * 3) << (RF_QF - 2));
        out[5] = (__s64)((w->s[47] * 3 + w->s[48] * 1) << (RF_QF - 2));
    } else {
        out[4] = (__s64)((w->s[15] * 2 + w->s[16] * 2) << (RF_QF - 2));
        out[5] = (__s64)((w->s[46] * 2 + w->s[47] * 2) << (RF_QF - 2));
    }
    __u64 A = (__u64)m * w->Q2 - w->S2 * w->S2;      /* m^2 * phuong sai (thang da thu nho) */
    __u32 bA = rf_bitlen(A);
    __u32 e = bA < 62 ? (62 - bA) / 2 : 0;
    if (e > 31) e = 31;
    __u64 sq = rf_isqrt(w, A << RF_MASK(2 * e, 63));  /* sqrt(A) * 2^e */
    w->sq = sq; w->e = e;
    __s32 sh = RF_QF - (__s32)e + (__s32)w->k;
    __u64 stdv = sh >= 0 ? (sq << RF_MASK(sh, 63)) / m : (sq >> RF_MASK(-sh, 63)) / m;
    out[3] = (__s64)stdv;
    if (A == 0 || sq == 0) { out[6] = 0; out[7] = 0; return 0; }
    w->s3 = 0; w->s4 = 0;
    bpf_loop(m, rf_mom_cb, NULL, 0);
    __s64 s3 = w->s3;
    __u64 a3 = s3 < 0 ? (__u64)(-s3) : (__u64)s3;
    __s64 sk = (__s64)(a3 / m);
    out[6] = s3 < 0 ? -sk : sk;
    out[7] = (__s64)((__u64)w->s4 / m) - ((__s64)3 << RF_QZ);
    return 0;
}

/* rint(dns / 1000) voi lam tron nua ve so chan (nhu rf_agent) */
static __always_inline __u64 rf_ns_to_us(__u64 dns)
{
    __u64 q = dns / 1000, r = dns - q * 1000;
    if (r > 500 || (r == 500 && (q & 1))) q++;
    return q;
}

struct rf_in_ctx { const struct flow_window_record *rec; };

static long rf_len_cb(__u32 i, void *ctx)
{
    struct rf_in_ctx *c = ctx;
    struct rf_work *w = rf_w();
    if (!w || i >= RF_N) return 1;
    __u32 ii = RF_MASK(i, 63);
    const struct flow_packet *p = &c->rec->packets[ii];
    __u64 l = (__u64)p->len_bytes + RF_L2_ADD;
    __u64 d = p->direction != 0;
    if (!d && l < RF_MIN_LEN_DOWN) l = RF_MIN_LEN_DOWN;
    if (l > 1514) l = 1514;
    w->x[ii] = l;
    w->tot += l; w->up += d; w->upb += d ? l : 0;
    return 0;
}

static long rf_iat_cb(__u32 i, void *ctx)
{
    struct rf_in_ctx *c = ctx;
    struct rf_work *w = rf_w();
    if (!w || i + 1 >= RF_N) return 1;
    __u32 ii = RF_MASK(i, 63), jj = RF_MASK(i + 1, 63);
    __u64 a = c->rec->packets[ii].ts_ns, b = c->rec->packets[jj].ts_ns;
    __u64 us = b >= a ? rf_ns_to_us(b - a) : 0;
    w->x[ii] = us;
    w->dur += us;
    return 0;
}

static long rf_tree_cb(__u32 t, void *ctx)
{
    __u32 z = 0;
    struct rf_work *w = rf_w();
    struct rf_meta *mt = bpf_map_lookup_elem(&rf_meta, &z);
    if (!w || !mt || t >= RF_MAX_TREES) return 1;
    __u32 node = mt->root[RF_MASK(t, 15)];
    for (__u32 d = 0; d < RF_MAX_DEPTH + 1; d++) {
        struct rf_node *nd = bpf_map_lookup_elem(&rf_nodes, &node);
        if (!nd) { w->r.status = 2; return 1; }
        if (nd->feat < 0) {
            for (__u32 c = 0; c < RF_NC; c++) w->r.sum[c] += nd->val[c];
            return 0;
        }
        __u32 f = (__u32)nd->feat;
        if (f >= RF_NF) { w->r.status = 3; return 1; }
        node = (w->r.V[RF_MASK(f, 31)] <= nd->thr) ? (__u32)nd->left : (__u32)nd->right;
    }
    w->r.status = 4;            /* sau hon RF_MAX_DEPTH: model khong hop le */
    return 1;
}

/* Phan loai mot cua so. Tra ve con tro ket qua trong rf_work (per-CPU), hoac NULL. */
static __always_inline struct rf_result *rf_classify(const struct flow_window_record *rec)
{
    __u32 z = 0;
    struct rf_work *w = rf_w();
    struct rf_meta *mt = bpf_map_lookup_elem(&rf_meta, &z);
    if (!w || !mt) return NULL;
    if (rec->n != RF_N) return NULL;
    __builtin_memset(&w->r, 0, sizeof(w->r));
    w->r.t_first_ns = rec->packets[0].ts_ns;
    w->r.t_last_ns = rec->packets[RF_N - 1].ts_ns;
    struct rf_in_ctx c = { .rec = rec };
    w->up = w->upb = w->tot = w->dur = 0;
    bpf_loop(RF_N, rf_len_cb, &c, 0);
    w->m = RF_N;
    if (rf_stats8(w, &w->r.V[0])) { w->r.status = 1; return &w->r; }
    bpf_loop(RF_N - 1, rf_iat_cb, &c, 0);
    w->m = RF_N - 1;
    if (rf_stats8(w, &w->r.V[8])) { w->r.status = 1; return &w->r; }
    __u64 up = w->up, upb = w->upb, tot = w->tot, dur = w->dur;
    w->r.V[16] = (__s64)((up << RF_QF) / RF_N);
    w->r.V[17] = tot ? (__s64)((upb << RF_QR) / tot) : (__s64)(1ULL << (RF_QR - 1));
    w->r.V[18] = (__s64)(dur << RF_QF);
    w->r.V[19] = dur ? (__s64)(((__u64)RF_N * 1000000ULL << RF_QF) / dur) : 0;
    __u32 nt = mt->n_trees;
    if (nt == 0 || nt > RF_MAX_TREES) { w->r.status = 5; return &w->r; }
    bpf_loop(nt, rf_tree_cb, NULL, 0);
    __u32 best = 0;
    for (__u32 c2 = 1; c2 < RF_NC; c2++)
        if (w->r.sum[c2] > w->r.sum[best]) best = c2;
    w->r.cls = best;
    w->r.t_done_ns = bpf_ktime_get_ns();
    return &w->r;
}

#endif

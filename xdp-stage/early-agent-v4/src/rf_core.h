/* rf_core.h - nap model RFB1, tinh 20 dac trung va suy luan Random Forest.
 * Khong phu thuoc thu vien ngoai (chi libc + libm).
 *
 * Dac trung theo feature_spec cua rf_v2_n64_t10_d20.json:
 *   len_* : stats8 tren len_1..len_N
 *   iat_* : stats8 tren iat_2..iat_N (giay, lam tron 1 us)
 *   fwd_ratio, fwd_bytes_ratio, duration, rate
 *   stats8 = min, max, mean, std(ddof=0), q25, q75 (noi suy tuyen tinh),
 *            skew, kurt (bias=True, excess Fisher); NaN/inf -> 0; ep ve float32.
 */
#ifndef RF_CORE_H
#define RF_CORE_H
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RF_MAX_N 128
#define RF_MAX_CLASSES 16
#define RF_N_FEATURES 20

struct rf_tree {
    uint32_t n_nodes;
    int32_t *feature;
    double *threshold;
    int32_t *left;
    int32_t *right;
    double *value; /* n_nodes * n_classes */
};

struct rf_model {
    uint32_t n_trees, n_features, n_classes, window_n;
    char class_name[RF_MAX_CLASSES][16];
    struct rf_tree *trees;
};

static int rf_read(FILE *f, void *p, size_t n) { return fread(p, 1, n, f) == n ? 0 : -1; }

static int rf_load(struct rf_model *m, const char *path)
{
    FILE *f = fopen(path, "rb");
    char magic[4];
    uint32_t hdr[4];
    if (!f) return -1;
    memset(m, 0, sizeof(*m));
    if (rf_read(f, magic, 4) || memcmp(magic, "RFB1", 4) || rf_read(f, hdr, sizeof(hdr))) goto bad;
    m->n_trees = hdr[0]; m->n_features = hdr[1]; m->n_classes = hdr[2]; m->window_n = hdr[3];
    if (m->n_features != RF_N_FEATURES || m->n_classes == 0 || m->n_classes > RF_MAX_CLASSES ||
        m->n_trees == 0 || m->n_trees > 4096 || m->window_n < 2 || m->window_n > RF_MAX_N) goto bad;
    for (uint32_t c = 0; c < m->n_classes; c++) {
        if (rf_read(f, m->class_name[c], 16)) goto bad;
        m->class_name[c][15] = 0;
    }
    m->trees = calloc(m->n_trees, sizeof(*m->trees));
    if (!m->trees) goto bad;
    for (uint32_t t = 0; t < m->n_trees; t++) {
        struct rf_tree *tr = &m->trees[t];
        uint32_t n;
        if (rf_read(f, &n, 4) || n == 0 || n > (1u << 24)) goto bad;
        tr->n_nodes = n;
        tr->feature = malloc(n * sizeof(int32_t));
        tr->threshold = malloc(n * sizeof(double));
        tr->left = malloc(n * sizeof(int32_t));
        tr->right = malloc(n * sizeof(int32_t));
        tr->value = malloc((size_t)n * m->n_classes * sizeof(double));
        if (!tr->feature || !tr->threshold || !tr->left || !tr->right || !tr->value) goto bad;
        if (rf_read(f, tr->feature, n * sizeof(int32_t)) || rf_read(f, tr->threshold, n * sizeof(double)) ||
            rf_read(f, tr->left, n * sizeof(int32_t)) || rf_read(f, tr->right, n * sizeof(int32_t)) ||
            rf_read(f, tr->value, (size_t)n * m->n_classes * sizeof(double))) goto bad;
        for (uint32_t i = 0; i < n; i++) { /* kiem tra chi so de khong doc ngoai mang */
            if (tr->feature[i] >= 0) {
                if (tr->feature[i] >= (int32_t)m->n_features || tr->left[i] < 0 || tr->right[i] < 0 ||
                    (uint32_t)tr->left[i] >= n || (uint32_t)tr->right[i] >= n) goto bad;
            }
        }
    }
    fclose(f);
    return 0;
bad:
    fclose(f);
    return -1;
}

static int rf_cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

/* np.percentile(..., method="linear") tren mang da sap xep */
static double rf_percentile_sorted(const double *s, int n, double q)
{
    double pos = (n - 1) * q / 100.0;
    int lo = (int)floor(pos);
    int hi = lo + 1 < n ? lo + 1 : lo;
    double frac = pos - lo;
    return s[lo] + (s[hi] - s[lo]) * frac;
}

static float rf_clean(double v) { return isfinite(v) ? (float)v : 0.0f; }

static void rf_stats8(const double *x, int n, float *out)
{
    double s[RF_MAX_N], sum = 0, mean, m2 = 0, m3 = 0, m4 = 0, skew, kurt, lim;
    for (int i = 0; i < n; i++) { s[i] = x[i]; sum += x[i]; }
    qsort(s, n, sizeof(double), rf_cmp_double);
    mean = sum / n;
    for (int i = 0; i < n; i++) {
        double d = x[i] - mean, d2 = d * d;
        m2 += d2; m3 += d2 * d; m4 += d2 * d2;
    }
    m2 /= n; m3 /= n; m4 /= n;
    /* scipy.stats: phuong sai ~0 so voi mean -> NaN (o day: -> 0) */
    lim = 1e-15 * mean; lim *= lim;
    if (m2 <= lim) { skew = NAN; kurt = NAN; }
    else { skew = m3 / pow(m2, 1.5); kurt = m4 / (m2 * m2) - 3.0; }
    out[0] = rf_clean(s[0]);
    out[1] = rf_clean(s[n - 1]);
    out[2] = rf_clean(mean);
    out[3] = rf_clean(sqrt(m2));
    out[4] = rf_clean(rf_percentile_sorted(s, n, 25.0));
    out[5] = rf_clean(rf_percentile_sorted(s, n, 75.0));
    out[6] = rf_clean(skew);
    out[7] = rf_clean(kurt);
}

/* len[i]: do dai frame Ethernet (byte, da cat 1514); iat[i]: giay (iat[0] bi bo);
 * dir[i]: 1 = chieu len (thiet bi -> xa), 0 = chieu xuong. */
static void rf_features(const double *len, const double *iat, const uint8_t *dir, int n, float *f)
{
    double up = 0, up_bytes = 0, bytes = 0, dur = 0;
    rf_stats8(len, n, f);
    rf_stats8(iat + 1, n - 1, f + 8);
    for (int i = 0; i < n; i++) {
        bytes += len[i];
        if (dir[i]) { up += 1; up_bytes += len[i]; }
        if (i > 0) dur += iat[i];
    }
    f[16] = rf_clean(up / n);
    f[17] = rf_clean(bytes > 0 ? up_bytes / bytes : 0.5);
    f[18] = rf_clean(dur);
    f[19] = rf_clean(dur > 0 ? n / dur : 0.0);
}

/* Tra ve chi so lop; proba[] (neu khac NULL) nhan xac suat trung binh cua rung. */
static int rf_predict(const struct rf_model *m, const float *x, double *proba)
{
    double acc[RF_MAX_CLASSES] = {0};
    int best = 0;
    for (uint32_t t = 0; t < m->n_trees; t++) {
        const struct rf_tree *tr = &m->trees[t];
        uint32_t node = 0;
        while (tr->feature[node] >= 0)
            node = ((double)x[tr->feature[node]] <= tr->threshold[node]) ? (uint32_t)tr->left[node]
                                                                         : (uint32_t)tr->right[node];
        for (uint32_t c = 0; c < m->n_classes; c++) acc[c] += tr->value[(size_t)node * m->n_classes + c];
    }
    for (uint32_t c = 0; c < m->n_classes; c++) {
        acc[c] /= m->n_trees;
        if (acc[c] > acc[best]) best = (int)c;
        if (proba) proba[c] = acc[c];
    }
    return best;
}
#endif

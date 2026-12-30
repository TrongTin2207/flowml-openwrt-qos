/* SPDX-License-Identifier: GPL-2.0 */
/*
 * flowml policy: pure functions (model blob validation, feature extraction,
 * tree ensemble inference, drift decision). Integer only, no allocation.
 * Built into flowml_policy.ko and, unchanged, into the userspace tools
 * (flowml-fbd, the host verifier), so both sides compute the same thing.
 */
#ifndef FLOWML_EVAL_H
#define FLOWML_EVAL_H

#include "flowml_uapi.h"

#ifdef __KERNEL__
#include <linux/kernel.h>
#include <linux/math64.h>
#include <linux/string.h>
#include <linux/errno.h>
#define fe_div(a, b)		div64_u64((a), (b))
#define fe_sdiv(a, b)		div64_s64((a), (b))
#define fe_muldiv(a, b, c)	mul_u64_u64_div_u64((a), (b), (c))
#define fe_sqrt(x)		((u64)int_sqrt64(x))
#else
#include <stdint.h>
#include <string.h>
#include <errno.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
#define fe_div(a, b)		((u64)(a) / (u64)(b))
#define fe_sdiv(a, b)		((s64)(a) / (s64)(b))
#define fe_muldiv(a, b, c)	((u64)(((unsigned __int128)(a) * (b)) / (c)))
static inline u64 fe_sqrt(u64 x)
{
	u64 r = 0, b = 1ULL << 62;

	while (b > x)
		b >>= 2;
	while (b) {
		if (x >= r + b) { x -= r + b; r = (r >> 1) + b; }
		else r >>= 1;
		b >>= 2;
	}
	return r;
}
#endif

#define FE_ONE	((s64)1 << FLOWML_FP)

#include "flowml_off32.h"

/* parsed view of a validated blob */
struct flowml_model {
	const struct flowml_blob_hdr *h;
	const struct flowml_feat *feat;
	const struct flowml_class_info *cls;
	const u32 *root;
	const struct flowml_node *node;
	const u8 *leaf;
};

/* one (quantity, direction) selection of a window, with what the ops need */
struct flowml_sel {
	u8  valid;
	u8  n;
	u32 raw[FLOWML_MAX_PKTS];
	u32 sorted[FLOWML_MAX_PKTS];
	u64 sum;
	u64 m2;				/* sum((n*x - sum)^2) = n^3 * variance */
};

struct flowml_scratch {
	struct flowml_sel sel[2][3];	/* [qty][dir] */
	struct flowml_off32 off;
};

static inline int flowml_model_map(const void *blob, size_t len, struct flowml_model *m)
{
	const struct flowml_blob_hdr *h = blob;
	size_t off = FLOWML_ALIGN8(sizeof(*h));

	if (len < sizeof(*h) || h->magic != FLOWML_BLOB_MAGIC || h->version != FLOWML_BLOB_VERSION)
		return -EINVAL;
	if (h->total_len != len || len > FLOWML_BLOB_MAX)
		return -EINVAL;
	if (h->type != FLOWML_MODEL_TREES)
		return -EOPNOTSUPP;
	if (!h->n_class || h->n_class > FLOWML_MAX_CLASSES || !h->n_feat || h->n_feat > FLOWML_MAX_FEATURES)
		return -EINVAL;
	if (h->n_pkts < 2 || h->n_pkts > FLOWML_MAX_PKTS)
		return -EINVAL;
	if (!h->n_trees || h->n_trees > 4096 || !h->n_nodes || !h->n_leaves)
		return -EINVAL;
	if (h->n_nodes > FLOWML_BLOB_MAX / sizeof(struct flowml_node) || h->n_leaves > FLOWML_BLOB_MAX)
		return -EINVAL;

	m->h = h;
	m->feat = blob + off;	off = FLOWML_ALIGN8(off + h->n_feat * sizeof(struct flowml_feat));
	m->cls = blob + off;	off = FLOWML_ALIGN8(off + h->n_class * sizeof(struct flowml_class_info));
	m->root = blob + off;	off = FLOWML_ALIGN8(off + (size_t)h->n_trees * sizeof(u32));
	m->node = blob + off;	off = FLOWML_ALIGN8(off + (size_t)h->n_nodes * sizeof(struct flowml_node));
	m->leaf = blob + off;	off = off + (size_t)h->n_leaves * h->n_class;
	if (off > len)
		return -EINVAL;
	return 0;
}

/* Full check of a blob before it may be used: every index in range, trees acyclic. */
static inline int flowml_blob_validate(const void *blob, size_t len)
{
	struct flowml_model m;
	u32 i;
	int ret = flowml_model_map(blob, len, &m);

	if (ret)
		return ret;
	for (i = 0; i < m.h->n_feat; i++) {
		const struct flowml_feat *f = &m.feat[i];

		if (f->op >= FLOWML_OP_MAX_ || f->qty > FLOWML_Q_IAT || f->dir > FLOWML_D_DOWN)
			return -EINVAL;
		if (f->op == FLOWML_OP_PCTL && f->arg > 100)
			return -EINVAL;
		if (f->op == FLOWML_OP_RAW && f->arg >= FLOWML_MAX_PKTS)
			return -EINVAL;
		if (f->op == FLOWML_OP_OFF32 && f->arg >= FLOWML_OFF32_N)
			return -EINVAL;
	}
	for (i = 0; i < m.h->n_class; i++)
		if (m.cls[i].name[sizeof(m.cls[i].name) - 1])
			return -EINVAL;
	for (i = 0; i < m.h->n_trees; i++)
		if (m.root[i] >= m.h->n_nodes)
			return -EINVAL;
	for (i = 0; i < m.h->n_nodes; i++) {
		const struct flowml_node *nd = &m.node[i];

		if (nd->feat == FLOWML_NODE_LEAF) {
			if (nd->right >= m.h->n_leaves)
				return -EINVAL;
			continue;
		}
		/* children are i + 1 and right > i: a walk only moves forward, so it ends */
		if (nd->feat >= m.h->n_feat || nd->right <= i || nd->right >= m.h->n_nodes ||
		    i + 1 >= m.h->n_nodes)
			return -EINVAL;
	}
	return 0;
}

static inline void fe_sort(u32 *a, int n)
{
	int i, j;

	for (i = 1; i < n; i++) {
		u32 v = a[i];

		for (j = i - 1; j >= 0 && a[j] > v; j--)
			a[j + 1] = a[j];
		a[j + 1] = v;
	}
}

static inline const struct flowml_sel *
fe_select(const struct flowml_model *m, struct flowml_scratch *sc, const u32 *ring, int n, u8 qty, u8 dir)
{
	struct flowml_sel *s = &sc->sel[qty][dir];
	int i, k = 0;
	u64 sum = 0, m2 = 0;

	if (s->valid)
		return s;
	for (i = (qty == FLOWML_Q_IAT) ? 1 : 0; i < n; i++) {
		u32 r = ring[i], v;

		if (dir == FLOWML_D_UP && !FLOWML_REC_DIR(r))
			continue;
		if (dir == FLOWML_D_DOWN && FLOWML_REC_DIR(r))
			continue;
		if (qty == FLOWML_Q_IAT) {
			v = FLOWML_REC_IAT(r);
		} else {
			s32 sz = (s32)FLOWML_REC_SIZE(r) + m->h->size_off;

			v = sz > 0 ? sz : 0;
		}
		s->raw[k] = v;
		s->sorted[k++] = v;
		sum += v;
	}
	fe_sort(s->sorted, k);
	for (i = 0; i < k; i++) {
		s64 d = (s64)k * s->sorted[i] - (s64)sum;

		m2 += (u64)(d * d);
	}
	s->n = k;
	s->sum = sum;
	s->m2 = m2;
	s->valid = 1;
	return s;
}

/* sqrt(num / den) in fixed point, keeping as many bits as fit in 64 */
static inline u64 fe_sqrt_ratio(u64 num, u64 den)
{
	u64 q = fe_div(num, den), a;
	int k = 62;

	while (k > 0 && (q >> (62 - k)))
		k -= 2;
	a = fe_sqrt(fe_muldiv(num, 1ULL << k, den));		/* sqrt(num/den) * 2^(k/2) */
	return k / 2 >= FLOWML_FP ? a >> (k / 2 - FLOWML_FP) : a << (FLOWML_FP - k / 2);
}

/* scipy: skew/kurtosis of (nearly) constant data is nan, which the dataset turns into 0 */
static inline int fe_near_const(const struct flowml_sel *s)
{
	if (!s->m2)
		return 1;
	/* variance <= (1e-6 * mean)^2  <=>  m2 * 1e12 <= n * sum^2 */
	return (unsigned __int128)s->m2 * 1000000000000ULL <=
	       (unsigned __int128)s->sum * s->sum * s->n;
}

static inline s64 fe_skew(const struct flowml_sel *s)
{
	s64 acc = 0;
	int i;

	if (s->n < 2 || fe_near_const(s))
		return 0;
	for (i = 0; i < s->n; i++) {
		s64 d = (s64)s->n * s->sorted[i] - (s64)s->sum;
		u64 t = fe_muldiv((u64)(d * d), 1ULL << 30, s->m2);	/* d^2 / m2, Q30 */
		u64 term = (t * fe_sqrt(t << 30)) >> 30;		/* t^1.5, Q30 */

		acc += d < 0 ? -(s64)term : (s64)term;
	}
	/* skew = sqrt(n) * sum(sign * t^1.5); acc is Q30, sqrt(n) Q28 */
	return (s64)(((__int128)acc * (s64)fe_sqrt((u64)s->n << 56)) >> (58 - FLOWML_FP));
}

static inline s64 fe_kurt(const struct flowml_sel *s)
{
	u64 acc = 0;
	int i;

	if (s->n < 2 || fe_near_const(s))
		return 0;
	for (i = 0; i < s->n; i++) {
		s64 d = (s64)s->n * s->sorted[i] - (s64)s->sum;
		u64 t = fe_muldiv((u64)(d * d), 1ULL << 30, s->m2);

		acc += t * t;						/* Q60, sum <= 2^60 */
	}
	/* kurt = n * sum(t^2) - 3 */
	return (s64)(((unsigned __int128)acc * s->n) >> (60 - FLOWML_FP)) - 3 * FE_ONE;
}

static inline s64 fe_feature(const struct flowml_model *m, struct flowml_scratch *sc,
			     const u32 *ring, int n, const struct flowml_feat *f)
{
	const struct flowml_sel *s;

	switch (f->op) {
	case FLOWML_OP_UP_RATIO: {
		int i, up = 0;

		for (i = 0; i < n; i++)
			up += FLOWML_REC_DIR(ring[i]);
		return n ? fe_sdiv((s64)up << FLOWML_FP, n) : 0;
	}
	case FLOWML_OP_UP_BYTES_RATIO: {
		const struct flowml_sel *a = fe_select(m, sc, ring, n, FLOWML_Q_SIZE, FLOWML_D_BOTH);
		const struct flowml_sel *u = fe_select(m, sc, ring, n, FLOWML_Q_SIZE, FLOWML_D_UP);

		return a->sum ? (s64)fe_div(u->sum << FLOWML_FP, a->sum) : FE_ONE / 2;
	}
	case FLOWML_OP_RATE: {
		const struct flowml_sel *a = fe_select(m, sc, ring, n, FLOWML_Q_IAT, FLOWML_D_BOTH);

		return a->sum ? (s64)fe_div(((u64)n * 1000000ULL) << FLOWML_FP, a->sum) : 0;
	}
	case FLOWML_OP_OFF32:
		if (!sc->off.valid)
			flowml_off32(&sc->off, ring, n);
		return sc->off.v[f->arg] * FE_ONE;
	default:
		break;
	}

	s = fe_select(m, sc, ring, n, f->qty, f->dir);
	if (f->op == FLOWML_OP_COUNT)
		return (s64)s->n << FLOWML_FP;
	if (!s->n)
		return 0;

	switch (f->op) {
	case FLOWML_OP_MIN:
		return (s64)s->sorted[0] << FLOWML_FP;
	case FLOWML_OP_MAX:
		return (s64)s->sorted[s->n - 1] << FLOWML_FP;
	case FLOWML_OP_SUM:
		return (s64)s->sum << FLOWML_FP;
	case FLOWML_OP_MEAN:
		return (s64)fe_div(s->sum << FLOWML_FP, s->n);
	case FLOWML_OP_STD:
		return (s64)fe_sqrt_ratio(s->m2, (u64)s->n * s->n * s->n);
	case FLOWML_OP_PCTL: {
		u32 pos = (u32)f->arg * (s->n - 1), lo = pos / 100, fr = pos % 100;
		u32 hi = lo + 1 < s->n ? lo + 1 : lo;

		return ((s64)s->sorted[lo] << FLOWML_FP) +
		       (s64)fe_div(((u64)(s->sorted[hi] - s->sorted[lo]) * fr) << FLOWML_FP, 100);
	}
	case FLOWML_OP_SKEW:
		return fe_skew(s);
	case FLOWML_OP_KURT:
		return fe_kurt(s);
	case FLOWML_OP_RAW:
		return f->arg < s->n ? (s64)s->raw[f->arg] << FLOWML_FP : 0;
	}
	return 0;
}

/* feats must hold m->h->n_feat values */
static inline void flowml_features(const struct flowml_model *m, struct flowml_scratch *sc,
				   const u32 *ring, int n, s64 *feats)
{
	int i, q, d;

	for (q = 0; q < 2; q++)
		for (d = 0; d < 3; d++)
			sc->sel[q][d].valid = 0;
	sc->off.valid = 0;
	for (i = 0; i < m->h->n_feat; i++)
		feats[i] = fe_feature(m, sc, ring, n, &m->feat[i]);
}

/* class = most votes over the trees; conf = share of the winner, 0..255 */
static inline void flowml_predict(const struct flowml_model *m, const s64 *feats, u8 *cls, u8 *conf)
{
	u32 votes[FLOWML_MAX_CLASSES] = { 0 };
	u32 t, c, best = 0;

	for (t = 0; t < m->h->n_trees; t++) {
		u32 i = m->root[t];
		const u8 *row;

		while (m->node[i].feat != FLOWML_NODE_LEAF)
			i = feats[m->node[i].feat] <= m->node[i].thr ? i + 1 : m->node[i].right;
		row = m->leaf + (size_t)m->node[i].right * m->h->n_class;
		for (c = 0; c < m->h->n_class; c++)
			votes[c] += row[c];
	}
	for (c = 1; c < m->h->n_class; c++)
		if (votes[c] > votes[best])
			best = c;
	*cls = (u8)best;
	*conf = (u8)(votes[best] / m->h->n_trees);
}

static inline u32 fe_median(u32 *a, int n)
{
	fe_sort(a, n);
	return n & 1 ? a[n / 2] : (u32)(((u64)a[n / 2 - 1] + a[n / 2]) / 2);
}

static inline u32 fe_ratio_x16(u32 a, u32 b)
{
	u32 hi = a > b ? a : b, lo = a > b ? b : a;
	u64 r = fe_div((u64)hi * 16, lo ? lo : 1);

	return r > 0xffff ? 0xffff : (u32)r;
}

/*
 * Drift decision over the sync history of an offloaded flow.
 * hist[head] is the newest window; `filled` windows are valid (newest included).
 * A window is "off" when, in either direction, its byte count or mean packet
 * size differs from the median of the earlier windows by more than
 * drift_ratio. Returns 1 once drift_len consecutive windows are off.
 */
static inline int flowml_drift(const struct flowml_params *p, const struct flowml_sync *hist,
			       u8 head, u8 filled, u8 *run, u32 *score_x16)
{
	u32 score = 16, min_bytes;
	int d, i, k;

	*score_x16 = 16;
	if (filled < 4) {
		*run = 0;
		return 0;
	}
	min_bytes = (u32)fe_div((u64)p->min_rate_bps * p->sync_period_ms, 1000);
	for (d = 0; d < 2; d++) {
		u32 b[FLOWML_HIST_K], sz[FLOWML_HIST_K], cur_b, cur_sz, med_b, med_sz, r;

		for (i = 1, k = 0; i < filled; i++, k++) {
			const struct flowml_sync *w = &hist[(head + FLOWML_HIST_K - i) % FLOWML_HIST_K];

			b[k] = w->bytes[d];
			sz[k] = w->pkts[d] ? w->bytes[d] / w->pkts[d] : 0;
		}
		cur_b = hist[head].bytes[d];
		cur_sz = hist[head].pkts[d] ? cur_b / hist[head].pkts[d] : 0;
		med_b = fe_median(b, k);
		med_sz = fe_median(sz, k);
		if (cur_b < min_bytes && med_b < min_bytes)
			continue;
		r = fe_ratio_x16(cur_b, med_b);
		if (r > score)
			score = r;
		if (cur_sz && med_sz) {
			r = fe_ratio_x16(cur_sz, med_sz);
			if (r > score)
				score = r;
		}
	}
	*score_x16 = score;
	if (score > p->drift_ratio_x16)
		(*run)++;
	else
		*run = 0;
	return p->drift_len && *run >= p->drift_len;
}

#endif

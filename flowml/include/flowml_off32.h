/* SPDX-License-Identifier: GPL-2.0 */
/*
 * flowml: request/response structure and timing of the first packets of a flow
 * (FLOWML_OP_OFF32, arg = index). Integer only. Same code in the kernel and in
 * the host tool that makes the training table, so both see the same numbers.
 * Sizes are L3 lengths as captured (size_off is not applied), times are us.
 */
#ifndef FLOWML_OFF32_H
#define FLOWML_OFF32_H

#define FLOWML_OFF32_N	33

struct fe_chunk {
	u32 t, dur, dn;		/* ms since the first packet, ms, downlink bytes */
	u16 req, ndn, ack;	/* request length (0 = none), downlink segments, uplink small segments */
};

struct flowml_off32 {
	u8  valid;
	s64 v[FLOWML_OFF32_N];
	struct fe_chunk ch[FLOWML_MAX_PKTS + 1];
	u32 a[FLOWML_MAX_PKTS + 1], b[FLOWML_MAX_PKTS + 1], c[FLOWML_MAX_PKTS + 1];
};

static inline void fe_sort32(u32 *a, int n)
{
	int i, j;

	for (i = 1; i < n; i++) {
		u32 v = a[i];

		for (j = i - 1; j >= 0 && a[j] > v; j--)
			a[j + 1] = a[j];
		a[j + 1] = v;
	}
}

static inline void flowml_off32(struct flowml_off32 *o, const u32 *ring, int n)
{
	struct fe_chunk *ch = o->ch, *c = NULL;
	u32 *ob = o->a, *rs = o->b, *gp = o->c;
	u32 t = 0, lastreq = 0, last, s16;
	int i, nch = 0, have_req = 0, open = 0;
	int no = 0, nr = 0, ng = 0, nb = 0;
	u64 tot = 0, rm = 0, r2 = 0, ack = 0, nd = 0, du = 0, dmx = 0;
	s64 lt = -1, rtt = -1, pd = -1;
	u32 r1, r_2, r3;
	int nu = 0, full = 0, mx = 0, big = -1, lu = -1;
	u32 bigdt = 0;
	u64 ud = 0, dd = 0, hb = 0, d16 = 0;
	s64 *v = o->v;

	/* ---- chunks: a request (uplink > 120 bytes), then what came down ---- */
	for (i = 0; i < n; i++) {
		u32 r = ring[i];
		int up = FLOWML_REC_DIR(r), len = FLOWML_REC_SIZE(r);
		int hd = len < 40 ? len - 1 : 40, seg = len > hd ? (len - hd + 1459) / 1460 : 1;

		if (i)
			t += FLOWML_REC_IAT(r);
		c = open ? &ch[nch - 1] : NULL;
		if (up && len > 120) {
			if (c && c->ndn == 0 && have_req && t - lastreq < 2000) {
				lastreq = t;
				continue;
			}
			lastreq = t;
			have_req = 1;
			ch[nch] = (struct fe_chunk){ t / 1000, 0, 0, (u16)len, 0, 0 };
			nch++;
			open = 1;
			continue;
		}
		if (!c) {
			ch[nch] = (struct fe_chunk){ t / 1000, 0, 0, 0, 0, 0 };
			c = &ch[nch++];
			open = 1;
		}
		if (up) {
			c->ack += seg;
		} else {
			c->dn += len;
			c->ndn += seg;
			c->dur = t / 1000 - c->t;
		}
	}
	/* ---- objects ---- */
	for (i = 0; i < nch; i++) {
		c = &ch[i];
		if (c->req || !no) {
			ob[no++] = 0;
			if (c->req) {
				rs[nr++] = c->req;
				rm += c->req;
				r2 += (u64)c->req * c->req;
				if (lt >= 0)
					gp[ng++] = c->t - (u32)lt;
				lt = c->t;
			}
			du = 0;
		}
		ob[no - 1] += c->dn;
		du += c->dur;
		if (du > dmx)
			dmx = du;
		tot += c->dn;
		ack += c->ack;
		nd += c->ndn;
	}
	for (i = 0; i < no; i++)
		if (ob[i] > 2000)
			ob[nb++] = ob[i];
	r1 = nr ? rs[0] : 0;
	r_2 = nr > 1 ? rs[1] : 0;
	r3 = nr > 2 ? rs[2] : 0;
	fe_sort32(ob, nb);
	fe_sort32(rs, nr);
	fe_sort32(gp, ng);
	v[0] = nr;
	v[1] = nb;
	v[2] = nb ? ob[nb / 2] : 0;
	v[3] = nb ? ob[nb - 1] : 0;
	v[4] = fe_div(tot, nr ? nr : 1);
	v[5] = nr ? fe_div(rm, nr) : 0;
	v[6] = nr ? (s64)fe_div(nr * r2 - rm * rm, (u64)nr * nr) : 0;	/* variance of the request sizes */
	v[7] = nr ? rs[nr / 2] : 0;
	v[8] = ng ? gp[ng / 2] : 0;
	v[9] = ng ? gp[ng - 1] : 0;
	v[10] = fe_div(ack << 16, nd ? nd : 1);
	v[11] = fe_div(tot, nd ? nd : 1);
	v[12] = tot;
	v[13] = dmx;
	v[14] = r1;
	v[15] = r_2;
	v[16] = r3;
	/* ---- packets ---- */
	t = 0;
	last = 0;
	s16 = 0;
	ng = 0;
	for (i = 0; i < n; i++) {
		u32 r = ring[i];
		int up = FLOWML_REC_DIR(r), len = FLOWML_REC_SIZE(r);

		if (i)
			t += FLOWML_REC_IAT(r);
		if (n > 16 && i == n - 17)
			s16 = t;
		if (up) {
			nu++;
			ud += len;
			lu = i;
		} else {
			if (rtt < 0)
				rtt = t;
			dd += len;
			if (len > mx)
				mx = len;
			if (len > 1200) {
				full++;
				if (big < 0) {
					big = i;
					bigdt = t;
				}
			}
			if (pd >= 0)
				gp[ng++] = t - (u32)pd;
			pd = t;
			if (i >= n - 16)
				d16 += len;
		}
		if (i < 12 && !up)
			hb += len;
	}
	last = t;
	s16 = n > 16 ? last - s16 : last;
	fe_sort32(gp, ng);
	v[17] = n;
	v[18] = rtt < 0 ? 0 : rtt;
	v[19] = last;
	v[20] = rtt > 0 ? (s64)fe_div((u64)last << 8, (u64)rtt) : 0;
	v[21] = n ? (s64)fe_div((u64)nu << 16, n) : 0;
	v[22] = ud;
	v[23] = dd;
	v[24] = mx;
	v[25] = full;
	v[26] = big;
	v[27] = big >= 0 ? (s64)bigdt : -1;
	v[28] = ng ? (s64)gp[ng / 2] : -1;
	v[29] = ng ? (s64)gp[ng - 1] : -1;
	v[30] = fe_div(d16 * 1000000ULL, (u64)s16 + 100);
	v[31] = hb;
	v[32] = n - 1 - lu;
	o->valid = 1;
}

#endif

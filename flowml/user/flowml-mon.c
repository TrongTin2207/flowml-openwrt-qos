/*
 * flowml-mon: monitor of flowml_core (B10) with a built-in read-only web server (B12).
 *
 *   flowml-mon [--http PORT] [--bind IFACES|any] [--interval MS] [--watch] [--log FILE]
 *
 * Periodically dumps GET_STATS (always) and GET_FLOWS (only while somebody looks), subscribes to
 * the monitor group, and serves the latest snapshot:
 *   /            the page (embedded)
 *   /api/stats   /api/flows?state=&cls=&q=&sort=&limit=&offset=   /api/flow?id=FID   /api/events?since=N
 * Nothing here writes to the kernel except MON_ON.
 */
#include <stdarg.h>
#include <time.h>
#include <poll.h>
#include <signal.h>
#include <fcntl.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include "nl.h"
#include "web_page.h"
#include "web_debug.h"

#define MAX_EVENTS	512
#define MAX_LISTEN	8
#define FLOWS_IDLE_MS	10000		/* stop dumping flows this long after the last viewer */

struct event { unsigned long long seq, t_ms; int cmd; struct flowml_flow_info f; };

static struct flowml_stats st;
static int have_st;
static struct flowml_flow_info *flows, *flows_new;
static size_t n_flows, n_new, cap_new, cap_flows;
static struct event events[MAX_EVENTS];
static unsigned long long ev_seq, ev_lost, n_dumps, t_start, t_last_view, t_flows;
static unsigned dump_ms;
static FILE *logf;
static volatile int stop;

static unsigned long long now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000ULL + ts.tv_nsec / 1000000;
}

/* ---- growing string ---------------------------------------------------------- */
struct buf { char *p; size_t len, cap; };

static void bpf(struct buf *b, const char *fmt, ...)
{
	va_list ap;
	int n;

	for (;;) {
		va_start(ap, fmt);
		n = vsnprintf(b->p + b->len, b->cap - b->len, fmt, ap);
		va_end(ap);
		if (n >= 0 && (size_t)n < b->cap - b->len) { b->len += n; return; }
		b->cap = b->cap ? b->cap * 2 + n : 65536 + n;
		b->p = realloc(b->p, b->cap);
	}
}

/* ---- JSON ---------------------------------------------------------------------- */
static const char *cls_name(int c) { return flowml_cls_name(have_st ? &st : NULL, c); }

static void json_flow(struct buf *b, const struct flowml_flow_info *i, int with_hist)
{
	char s[64], d[64], n[64];
	int k;

	bpf(b, "{\"fid\":%u,\"ct_id\":%u,\"proto\":\"%s\",\"src\":\"%s\",\"dst\":\"%s\",\"nat\":\"%s\","
	       "\"state\":\"%s\",\"cls\":\"%s\",\"conf\":%u,\"source\":\"%s\",\"k_cls\":\"%s\",\"k_conf\":%u,"
	       "\"prio_up\":\"%x:%x\",\"prio_down\":\"%x:%x\",\"seq\":%u,\"model_ver\":%u,\"n_cap\":%u,\"n_recap\":%u,"
	       "\"age_ms\":%u,\"cap_us\":%u,\"queue_us\":%u,\"infer_us\":%u,\"user_us\":%u,\"total_us\":%u,"
	       "\"since_recap_ms\":%u,\"drift\":%.2f,\"drift_run\":%u,"
	       "\"bytes_up\":%llu,\"bytes_down\":%llu,\"pkts_up\":%llu,\"pkts_down\":%llu",
	    i->fid, i->ct_id, i->proto == 6 ? "tcp" : "udp",
	    flowml_ep(s, sizeof(s), i->l3, i->o_src, i->o_sport), flowml_ep(d, sizeof(d), i->l3, i->o_dst, i->o_dport),
	    flowml_ep(n, sizeof(n), i->l3, i->r_dst, i->r_dport),
	    flowml_state_names[i->state < FLOWML_ST_MAX ? i->state : 0], cls_name(i->cls), i->conf * 100 / 255,
	    flowml_src_names[i->src < FLOWML_SRC_MAX ? i->src : 0], cls_name(i->k_cls), i->k_conf * 100 / 255,
	    i->prio_up >> 16, i->prio_up & 0xffff, i->prio_down >> 16, i->prio_down & 0xffff,
	    i->seq, i->model_ver, i->n_cap, i->n_recap, i->age_ms, i->cap_us, i->queue_us, i->infer_us, i->user_us,
	    i->total_us, i->since_recap_ms, i->drift_score_x16 / 16.0, i->drift_run,
	    (unsigned long long)i->bytes[0], (unsigned long long)i->bytes[1],
	    (unsigned long long)i->pkts[0], (unsigned long long)i->pkts[1]);
	if (with_hist) {
		bpf(b, ",\"hist\":[");
		for (k = 0; k < FLOWML_HIST_K; k++) {	/* oldest first */
			const struct flowml_sync *w = &i->hist[(i->hist_head + 1 + k) % FLOWML_HIST_K];

			bpf(b, "%s{\"bytes_up\":%u,\"pkts_up\":%u,\"bytes_down\":%u,\"pkts_down\":%u}", k ? "," : "",
			    w->bytes[0], w->pkts[0], w->bytes[1], w->pkts[1]);
		}
		bpf(b, "]");
	}
	bpf(b, "}");
}

static void json_hist(struct buf *b, const char *name, const __u32 *h, int last)
{
	unsigned long long tot = 0;
	int i;

	for (i = 0; i < FLOWML_LOG2_BUCKETS; i++) tot += h[i];
	bpf(b, "\"%s\":{\"n\":%llu,\"p50_us\":%.0f,\"p90_us\":%.0f,\"p99_us\":%.0f,\"buckets\":[", name, tot,
	    flowml_hist_q(h, 0.5), flowml_hist_q(h, 0.9), flowml_hist_q(h, 0.99));
	for (i = 0; i < FLOWML_LOG2_BUCKETS; i++) bpf(b, "%s%u", i ? "," : "", h[i]);
	bpf(b, "]}%s", last ? "" : ",");
}

/* a flow counts as labelled when the model gave its class: not waiting, and not the default class of a flow
 * that ended its capture with too few packets */
static int by_model(const struct flowml_flow_info *f)
{
	return f->cls != FLOWML_CLS_NONE && f->src != FLOWML_SRC_NONE && f->src != FLOWML_SRC_DEFAULT &&
	       f->conf >= st.params.accept_thresh;	/* under the threshold and waiting for its recapture: not shown */
}

static void json_stats(struct buf *b)
{
	const struct flowml_params *p = &st.params;
	unsigned int m_cls[FLOWML_MAX_CLASSES] = { 0 }, m_all = 0, m_off = 0;
	size_t k;
	int i;

	for (k = 0; k < n_flows; k++) {
		if (!by_model(&flows[k])) continue;
		m_all++;
		if (flows[k].cls < FLOWML_MAX_CLASSES) m_cls[flows[k].cls]++;
		if (!strcmp(flowml_state_names[flows[k].state < FLOWML_ST_MAX ? flows[k].state : 0], "OFFLOADED")) m_off++;
	}

	bpf(b, "{\"ok\":%s,\"mon\":{\"uptime_s\":%llu,\"dumps\":%llu,\"dump_ms\":%u,\"events\":%llu,\"events_lost\":%llu,"
	       "\"flows_snapshot\":%zu,\"flows_age_ms\":%llu},",
	    have_st ? "true" : "false", (now_ms() - t_start) / 1000, n_dumps, dump_ms, ev_seq, ev_lost, n_flows,
	    t_flows ? now_ms() - t_flows : 0);
	bpf(b, "\"flows\":%u,\"pending_user\":%u,\"recap_now\":%u,", st.flows, st.pending_user, st.recap_now);
	bpf(b, "\"model\":{\"policy\":%u,\"loaded\":%u,\"ver\":%u,\"bytes\":%u,\"n_pkts\":%u,\"n_class\":%u,\"n_feat\":%u},",
	    st.policy_loaded, st.model_loaded, st.model_ver, st.model_len, st.model_n_pkts, st.n_class, st.n_feat);
	bpf(b, "\"states\":[");
	for (i = 0; i < FLOWML_ST_MAX; i++)
		bpf(b, "%s{\"name\":\"%s\",\"n\":%u}", i ? "," : "", flowml_state_names[i], st.by_state[i]);
	bpf(b, "],\"classes\":[");
	for (i = 0; i < st.n_class; i++)
		bpf(b, "%s{\"name\":\"%s\",\"n\":%u,\"prio_up\":\"%x:%x\",\"prio_down\":\"%x:%x\"}", i ? "," : "",
		    st.cls[i].name, st.by_class[i], st.cls[i].prio_up >> 16, st.cls[i].prio_up & 0xffff,
		    st.cls[i].prio_down >> 16, st.cls[i].prio_down & 0xffff);
	bpf(b, "],\"labelled\":{\"n\":%u,\"offloaded\":%u,\"classes\":[", m_all, m_off);
	for (i = 0; i < st.n_class; i++) bpf(b, "%s%u", i ? "," : "", m_cls[i]);
	bpf(b, "]},\"unclassified\":%u,\"sources\":[", st.by_class[FLOWML_MAX_CLASSES]);
	for (i = 0; i < FLOWML_SRC_MAX; i++)
		bpf(b, "%s{\"name\":\"%s\",\"n\":%u}", i ? "," : "", flowml_src_names[i], st.by_src[i]);
	bpf(b, "],\"counters\":{");
	for (i = 0; i < FLOWML_CNT_MAX; i++)
		bpf(b, "%s\"%s\":%llu", i ? "," : "", flowml_cnt_names[i], (unsigned long long)st.cnt[i]);
	bpf(b, "},\"latency\":{");
	json_hist(b, "capture", st.h_capture, 0); json_hist(b, "queue", st.h_queue, 0);
	json_hist(b, "infer", st.h_infer, 0); json_hist(b, "fallback", st.h_user, 0); json_hist(b, "total", st.h_total, 1);
	bpf(b, "},\"params\":{\"enable\":%u,\"n_pkts\":%u,\"min_pkts\":%u,\"capture_timeout_ms\":%u,\"accept_thresh_pct\":%u,\"conf_thresh_pct\":%u,"
	       "\"user_timeout_ms\":%u,\"max_pending_user\":%u,\"setprio_timeout_ms\":%u,\"sync_period_ms\":%u,"
	       "\"drift_ratio\":%.2f,\"drift_len\":%u,\"min_rate_bps\":%u,\"min_recap_gap_ms\":%u,\"max_recap_concurrent\":%u,"
	       "\"default_prio_up\":\"%x:%x\",\"default_prio_down\":\"%x:%x\",\"mon_events\":%u,\"bypass_ports\":[",
	    p->enable, p->n_pkts, p->min_pkts, p->capture_timeout_ms, p->accept_thresh * 100 / 255, p->conf_thresh * 100 / 255, p->user_timeout_ms,
	    p->max_pending_user, p->setprio_timeout_ms, p->sync_period_ms, p->drift_ratio_x16 / 16.0, p->drift_len,
	    p->min_rate_bps, p->min_recap_gap_ms, p->max_recap_concurrent, p->default_prio_up >> 16,
	    p->default_prio_up & 0xffff, p->default_prio_down >> 16, p->default_prio_down & 0xffff, p->mon_events);
	for (i = 0; i < 8; i++)
		if (p->bypass_ports[i]) bpf(b, "%s%u", b->p[b->len - 1] == '[' ? "" : ",", p->bypass_ports[i]);
	bpf(b, "]}}");
}

/* ---- kernel side ------------------------------------------------------------------- */
static int cb_stats(int cmd, struct nlattr **tb, void *arg)
{
	if (tb[FLOWML_A_STATS] && nla_len_(tb[FLOWML_A_STATS]) >= (int)sizeof(st)) {
		memcpy(&st, nla_data_(tb[FLOWML_A_STATS]), sizeof(st)); have_st = 1;
	}
	return 0;
}

static int cb_flow(int cmd, struct nlattr **tb, void *arg)
{
	if (!tb[FLOWML_A_FLOW] || nla_len_(tb[FLOWML_A_FLOW]) < (int)sizeof(struct flowml_flow_info)) return 0;
	if (n_new == cap_new) {
		cap_new = cap_new ? cap_new * 2 : 1024;
		flows_new = realloc(flows_new, cap_new * sizeof(*flows_new));
	}
	memcpy(&flows_new[n_new++], nla_data_(tb[FLOWML_A_FLOW]), sizeof(struct flowml_flow_info));
	return 0;
}

static void dump(struct nlg *n, int want_flows)
{
	unsigned long long t0 = now_ms();
	int r;

	nlg_begin(n, n->family, FLOWML_CMD_GET_STATS, 0);
	r = nlg_call(n, cb_stats, NULL);
	if (r) { have_st = 0; return; }
	if (want_flows) {
		struct flowml_flow_info *t; size_t c;

		n_new = 0;
		nlg_begin(n, n->family, FLOWML_CMD_GET_FLOWS, NLM_F_DUMP);
		if (!nlg_send(n) && !nlg_recv(n, n->seq, cb_flow, NULL)) {
			t = flows; flows = flows_new; flows_new = t;
			c = cap_flows; cap_flows = cap_new; cap_new = c;
			n_flows = n_new; t_flows = now_ms();
		}
	}
	n_dumps++;
	dump_ms = now_ms() - t0;
}

static const char *ev_name(int cmd)
{
	return cmd == FLOWML_EV_CLASSIFIED ? "CLASSIFIED" : cmd == FLOWML_EV_DRIFT ? "DRIFT" :
	       cmd == FLOWML_EV_DESTROY ? "DESTROY" : "?";
}

static int cb_event(int cmd, struct nlattr **tb, void *arg)
{
	struct event *e;

	if (!tb[FLOWML_A_FLOW] || nla_len_(tb[FLOWML_A_FLOW]) < (int)sizeof(struct flowml_flow_info)) return 0;
	if (cmd != FLOWML_EV_CLASSIFIED && cmd != FLOWML_EV_DRIFT && cmd != FLOWML_EV_DESTROY) return 0;
	e = &events[ev_seq % MAX_EVENTS];
	e->seq = ++ev_seq; e->t_ms = now_ms() - t_start; e->cmd = cmd;
	memcpy(&e->f, nla_data_(tb[FLOWML_A_FLOW]), sizeof(e->f));
	if (logf) {
		struct buf b = { 0 };

		bpf(&b, "{\"t\":%ld,\"event\":\"%s\",\"flow\":", (long)time(NULL), ev_name(cmd));
		json_flow(&b, &e->f, 0);
		fprintf(logf, "%s}\n", b.p); fflush(logf); free(b.p);
	}
	return 0;
}

/* ---- HTTP ------------------------------------------------------------------------------ */
static int qparam(const char *q, const char *key, char *out, size_t sz)
{
	size_t kl = strlen(key);

	out[0] = 0;
	while (q && *q) {
		if (!strncmp(q, key, kl) && q[kl] == '=') {
			size_t i = 0;

			for (q += kl + 1; *q && *q != '&' && i + 1 < sz; q++) {
				if (*q == '%' && q[1] && q[2]) { char h[3] = { q[1], q[2], 0 }; out[i++] = strtol(h, NULL, 16); q += 2; }
				else out[i++] = *q == '+' ? ' ' : *q;
			}
			out[i] = 0;
			return 1;
		}
		q = strchr(q, '&');
		if (q) q++;
	}
	return 0;
}

static int sort_key;	/* 0 bytes, 1 newest, 2 confidence, 3 time to permit */
static int cmp_flow(const void *a, const void *b)
{
	const struct flowml_flow_info *x = *(void *const *)a, *y = *(void *const *)b;
	unsigned long long vx, vy;

	switch (sort_key) {
	case 1: vx = x->fid; vy = y->fid; break;
	case 2: vx = x->conf; vy = y->conf; break;
	case 3: vx = x->total_us; vy = y->total_us; break;
	default: vx = x->bytes[0] + x->bytes[1]; vy = y->bytes[0] + y->bytes[1];
	}
	return vx < vy ? 1 : vx > vy ? -1 : (x->fid > y->fid) - (x->fid < y->fid);
}

static void api_flows(struct buf *b, const char *q)
{
	char state[24], cls[24], pat[64], v[24];
	const struct flowml_flow_info **sel = malloc((n_flows + 1) * sizeof(*sel));
	size_t i, n = 0, limit = 200, offset = 0;
	int nodef;

	qparam(q, "state", state, sizeof(state)); qparam(q, "cls", cls, sizeof(cls)); qparam(q, "q", pat, sizeof(pat));
	if (qparam(q, "limit", v, sizeof(v))) limit = strtoul(v, NULL, 10);
	if (qparam(q, "offset", v, sizeof(v))) offset = strtoul(v, NULL, 10);
	if (limit > 2000) limit = 2000;
	nodef = qparam(q, "nodef", v, sizeof(v)) && v[0] == '1';
	qparam(q, "sort", v, sizeof(v));
	sort_key = !strcmp(v, "new") ? 1 : !strcmp(v, "conf") ? 2 : !strcmp(v, "total") ? 3 : 0;
	for (i = 0; i < n_flows; i++) {
		const struct flowml_flow_info *f = &flows[i];

		if (state[0] && strcasecmp(state, flowml_state_names[f->state < FLOWML_ST_MAX ? f->state : 0])) continue;
		if (cls[0] && strcasecmp(cls, f->cls == FLOWML_CLS_NONE ? "none" : cls_name(f->cls))) continue;
		if (strcasecmp(cls, "none") && !by_model(f)) continue;	/* not labelled by the model: only with cls=none */
		/* nodef=1 (the plain page): not the classes that have the default priorities (Other) */
		if (nodef && f->cls < st.n_class && st.cls[f->cls].prio_up == st.params.default_prio_up &&
		    st.cls[f->cls].prio_down == st.params.default_prio_down) continue;
		if (pat[0]) {
			char s[64], d[64];

			flowml_ep(s, sizeof(s), f->l3, f->o_src, f->o_sport); flowml_ep(d, sizeof(d), f->l3, f->o_dst, f->o_dport);
			if (!strstr(s, pat) && !strstr(d, pat)) continue;
		}
		sel[n++] = f;
	}
	qsort(sel, n, sizeof(*sel), cmp_flow);
	bpf(b, "{\"total\":%zu,\"matched\":%zu,\"offset\":%zu,\"age_ms\":%llu,\"flows\":[", n_flows, n, offset,
	    t_flows ? now_ms() - t_flows : 0);
	for (i = offset; i < n && i < offset + limit; i++) {
		if (i > offset) bpf(b, ",");
		json_flow(b, sel[i], 0);
	}
	bpf(b, "]}");
	free(sel);
}

static void api_flow(struct buf *b, const char *q)
{
	char v[24];
	unsigned id;
	size_t i;

	qparam(q, "id", v, sizeof(v)); id = strtoul(v, NULL, 10);
	for (i = 0; i < n_flows; i++)
		if (flows[i].fid == id || flows[i].ct_id == id) { json_flow(b, &flows[i], 1); return; }
	bpf(b, "{\"error\":\"not found\"}");
}

static void api_events(struct buf *b, const char *q)
{
	unsigned long long since = 0, s, first;
	char v[24];

	if (qparam(q, "since", v, sizeof(v))) since = strtoull(v, NULL, 10);
	first = ev_seq > MAX_EVENTS ? ev_seq - MAX_EVENTS : 0;
	if (since < first) since = first;
	bpf(b, "{\"last\":%llu,\"lost\":%llu,\"events\":[", ev_seq, ev_lost);
	for (s = since; s < ev_seq; s++) {
		const struct event *e = &events[s % MAX_EVENTS];

		bpf(b, "%s{\"seq\":%llu,\"t_ms\":%llu,\"event\":\"%s\",\"flow\":", s > since ? "," : "", e->seq, e->t_ms, ev_name(e->cmd));
		json_flow(b, &e->f, 0);
		bpf(b, "}");
	}
	bpf(b, "]}");
}

static void write_all(int fd, const char *p, size_t len)
{
	while (len) {
		ssize_t w = send(fd, p, len, MSG_NOSIGNAL);

		if (w <= 0) return;
		p += w; len -= w;
	}
}

static struct nlg *nl_req;

/* /api/set?accept_thresh_pct=N (0..100, 0 = off): the one parameter the page may change, and only from the
 * first --bind interface (the LAN) */
static void api_set(struct buf *b, const char *q, int writable, const char **status)
{
	char v[16];
	unsigned int pct;

	if (!writable) { *status = "403 Forbidden"; bpf(b, "{\"error\":\"settings change only from the LAN side\"}"); return; }
	if (!have_st || !qparam(q, "accept_thresh_pct", v, sizeof(v)) || (pct = strtoul(v, NULL, 10)) > 100) {
		*status = "400 Bad Request"; bpf(b, "{\"error\":\"accept_thresh_pct=0..100\"}"); return;
	}
	dump(nl_req, 0);			/* current parameters, then change one field */
	st.params.accept_thresh = (pct * 255 + 99) / 100;
	nlg_begin(nl_req, nl_req->family, FLOWML_CMD_SET_PARAM, 0);
	nlg_put(nl_req, FLOWML_A_PARAMS, &st.params, sizeof(st.params));
	if (nlg_call(nl_req, NULL, NULL)) { *status = "500 Internal Server Error"; bpf(b, "{\"error\":\"kernel refused\"}"); return; }
	dump(nl_req, 0);
	/* flows labelled earlier with less confidence keep their label until their next periodic decision, where the
	 * kernel applies the threshold; the page only stops showing them (by_model) */
	bpf(b, "{\"ok\":true,\"accept_thresh_pct\":%u}", st.params.accept_thresh * 100 / 255);
}

static void http_serve(int fd, int writable)
{
	struct timeval tv = { 2, 0 };
	char req[2048], *path, *q, hdr[256];
	const char *ctype = "application/json", *status = "200 OK";
	struct buf b = { 0 };
	int n = 0, r;

	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	tv.tv_sec = 5; setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	while (n < (int)sizeof(req) - 1 && (r = recv(fd, req + n, sizeof(req) - 1 - n, 0)) > 0) {
		n += r; req[n] = 0;
		if (strstr(req, "\r\n\r\n")) break;
	}
	req[n > 0 ? n : 0] = 0;
	if (strncmp(req, "GET ", 4)) { status = "405 Method Not Allowed"; bpf(&b, "{\"error\":\"read only\"}"); goto send; }
	path = req + 4; path[strcspn(path, " \r\n")] = 0;
	q = strchr(path, '?');
	if (q) *q++ = 0;
	t_last_view = now_ms();
	if (!strcmp(path, "/") || !strcmp(path, "/index.html")) { ctype = "text/html; charset=utf-8"; bpf(&b, "%s", web_page); }
	else if (!strcmp(path, "/debug")) { ctype = "text/html; charset=utf-8"; bpf(&b, "%s", web_debug); }
	else if (!strcmp(path, "/api/stats")) json_stats(&b);
	else if (!strcmp(path, "/api/flows")) api_flows(&b, q);
	else if (!strcmp(path, "/api/flow")) api_flow(&b, q);
	else if (!strcmp(path, "/api/events")) api_events(&b, q);
	else if (!strcmp(path, "/api/set")) api_set(&b, q ? q : "", writable, &status);
	else { status = "404 Not Found"; bpf(&b, "{\"error\":\"not found\"}"); }
send:
	r = snprintf(hdr, sizeof(hdr), "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
		     status, ctype, b.len);
	write_all(fd, hdr, r); write_all(fd, b.p, b.len);
	free(b.p);
}

static int listen_on(__u32 addr_be, int port)
{
	struct sockaddr_in sa = { .sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = addr_be };
	int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0), one = 1;

	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (fd < 0 || bind(fd, (void *)&sa, sizeof(sa)) < 0 || listen(fd, 8) < 0) { if (fd >= 0) close(fd); return -1; }
	return fd;
}

static void on_sig(int s) { (void)s; stop = 1; }

static void watch_line(void)
{
	int i;

	if (!have_st) { printf("flowml not loaded\n"); return; }
	printf("flows %u |", st.flows);
	for (i = 0; i < FLOWML_ST_MAX; i++) if (st.by_state[i]) printf(" %s=%u", flowml_state_names[i], st.by_state[i]);
	printf(" |");
	for (i = 0; i < st.n_class; i++) printf(" %s=%u", st.cls[i].name, st.by_class[i]);
	printf(" none=%u | infer p50/p99 %.0f/%.0f us | fallback ok/timeout %llu/%llu rtt p50 %.0f us | recapture %llu\n",
	       st.by_class[FLOWML_MAX_CLASSES], flowml_hist_q(st.h_infer, 0.5), flowml_hist_q(st.h_infer, 0.99),
	       (unsigned long long)st.cnt[FLOWML_CNT_FALLBACK_OK], (unsigned long long)st.cnt[FLOWML_CNT_FALLBACK_TIMEOUT],
	       flowml_hist_q(st.h_user, 0.5), (unsigned long long)st.cnt[FLOWML_CNT_RECAPTURE]);
	fflush(stdout);
}

int main(int argc, char **argv)
{
	struct nlg req, evn;
	const char *bindspec = "br-lan,ath14";
	int port = 0, interval = 2000, watch = 0, i, nl = 0, lfd[MAX_LISTEN], ev_ok = 0;
	unsigned long long next;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--http") && i + 1 < argc) port = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--bind") && i + 1 < argc) bindspec = argv[++i];
		else if (!strcmp(argv[i], "--interval") && i + 1 < argc) interval = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--watch")) watch = 1;
		else if (!strcmp(argv[i], "--log") && i + 1 < argc) logf = fopen(argv[++i], "a");
		else {
			fprintf(stderr, "flowml-mon [--http PORT] [--bind IFACE,IFACE|any] [--interval MS] [--watch] [--log FILE]\n"
					"  --http PORT   serve the web page and /api/* (read only); default interfaces: br-lan,ath14\n");
			return 2;
		}
	}
	if (interval < 200) interval = 200;
	signal(SIGINT, on_sig); signal(SIGTERM, on_sig); signal(SIGPIPE, SIG_IGN);
	t_start = now_ms();

	if (port) {
		if (!strcmp(bindspec, "any")) {
			if ((lfd[nl] = listen_on(INADDR_ANY, port)) >= 0) nl++;
		} else {
			char spec[128], *t; int s = socket(AF_INET, SOCK_DGRAM, 0);

			snprintf(spec, sizeof(spec), "%s", bindspec);
			for (t = strtok(spec, ","); t && nl < MAX_LISTEN; t = strtok(NULL, ",")) {
				struct ifreq ifr = { 0 };

				snprintf(ifr.ifr_name, IFNAMSIZ, "%s", t);
				if (ioctl(s, SIOCGIFADDR, &ifr) < 0) { fprintf(stderr, "flowml-mon: %s has no IPv4 address, skipped\n", t); continue; }
				if ((lfd[nl] = listen_on(((struct sockaddr_in *)&ifr.ifr_addr)->sin_addr.s_addr, port)) >= 0) {
					fprintf(stderr, "flowml-mon: http://%s:%d/ (%s)\n", inet_ntoa(((struct sockaddr_in *)&ifr.ifr_addr)->sin_addr), port, t);
					nl++;
				} else perror("listen");
			}
			close(s);
		}
		if (!nl) { fprintf(stderr, "flowml-mon: no address to listen on\n"); return 1; }
	}

	if (nlg_open(&req)) { fprintf(stderr, "flowml netlink family not found: is flowml_core.ko loaded?\n"); return 1; }
	{
		int r1 = nlg_open(&evn), r2 = r1 ? 0 : nlg_join(&evn, evn.grp_monitor), r3 = 0;

		if (!r1 && !r2) {
			nlg_begin(&req, req.family, FLOWML_CMD_MON_ON, 0);
			r3 = nlg_call(&req, NULL, NULL);
		}
		ev_ok = !r1 && !r2 && !r3;
		if (!ev_ok) fprintf(stderr, "flowml-mon: no monitor events (open %d, join group %u %d, MON_ON %d)\n", r1, evn.grp_monitor, r2, r3);
	}

	nl_req = &req;
	next = now_ms();
	while (!stop) {
		struct pollfd pfd[MAX_LISTEN + 1];
		unsigned long long now = now_ms();
		int np = 0, r;

		if (now >= next) {
			dump(&req, watch || (t_last_view && now - t_last_view < FLOWS_IDLE_MS));
			if (watch) watch_line();
			next = now + interval;
		}
		if (ev_ok) { pfd[np].fd = evn.fd; pfd[np++].events = POLLIN; }
		for (i = 0; i < nl; i++) { pfd[np].fd = lfd[i]; pfd[np++].events = POLLIN; }
		r = poll(pfd, np, (int)(next - now_ms() > 0 ? next - now_ms() : 0));
		if (r <= 0) continue;
		for (i = 0; i < np; i++) {
			if (!(pfd[i].revents & POLLIN)) continue;
			if (ev_ok && pfd[i].fd == evn.fd) {
				if (nlg_recv(&evn, 0, cb_event, NULL) == -ENOBUFS) ev_lost++;	/* snapshot dumps catch up */
			} else {
				int c = accept(pfd[i].fd, NULL, NULL);

				if (c >= 0) {
					/* first viewer after a pause: refresh the flow snapshot right away */
					if (!t_last_view || now_ms() - t_last_view >= FLOWS_IDLE_MS) dump(&req, 1);
					http_serve(c, nl && pfd[i].fd == lfd[0]); close(c);
				}
			}
		}
	}
	if (ev_ok && !watch) { nlg_begin(&req, req.family, FLOWML_CMD_MON_OFF, 0); nlg_call(&req, NULL, NULL); }
	return 0;
}

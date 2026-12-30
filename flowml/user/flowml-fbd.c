/*
 * flowml-fbd: userspace fallback of flowml_core (B9).
 *
 *   flowml-fbd --model BIG.blob [--keep-kernel] [--delay-ms N] [-v]
 *
 * The kernel sends FALLBACK_REQ (capture ring + its own result) for flows its model is not sure
 * about, and holds them in WAIT_USER for user_timeout_ms. This daemon runs the same integer
 * policy code (flowml_eval.h) on a larger model and answers with SET_CLASS. Classes are matched
 * to the kernel's class table by name. A late or stale answer is refused by the kernel.
 *   --keep-kernel  answer with the kernel's class when this model is even less confident
 *   --delay-ms N   sleep before answering (to test the kernel's timeout path)
 */
#include <signal.h>
#include <time.h>
#include <poll.h>
#include "nl.h"
#include "../include/flowml_eval.h"

static struct nlg req, evn;
static struct flowml_stats st;
static struct flowml_model m;
static struct flowml_scratch sc;
static int map[FLOWML_MAX_CLASSES], keep_kernel, delay_ms, verbose;
static unsigned long long n_req, n_ok, n_stale, n_err, n_changed, n_nomap, us_sum;
static volatile int stop;

static unsigned long long now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000ULL + ts.tv_nsec / 1000;
}

static int cb_stats(int cmd, struct nlattr **tb, void *arg)
{
	if (tb[FLOWML_A_STATS] && nla_len_(tb[FLOWML_A_STATS]) >= (int)sizeof(st))
		memcpy(&st, nla_data_(tb[FLOWML_A_STATS]), sizeof(st));
	return 0;
}

/* class index of this model -> class index of the kernel's table (-1: the kernel has no such class) */
static int remap(void)
{
	int i, j, n = 0;

	nlg_begin(&req, req.family, FLOWML_CMD_GET_STATS, 0);
	if (nlg_call(&req, cb_stats, NULL)) return -1;
	for (i = 0; i < m.h->n_class; i++) {
		map[i] = -1;
		for (j = 0; j < st.n_class; j++)
			if (!strncmp(m.cls[i].name, st.cls[j].name, sizeof(st.cls[j].name))) { map[i] = j; n++; }
	}
	fprintf(stderr, "flowml-fbd: kernel model v%u (%u classes), %d of %u classes of this model matched\n",
		st.model_ver, st.n_class, n, m.h->n_class);
	return n;
}

static int cb_req(int cmd, struct nlattr **tb, void *arg)
{
	static s64 feats[FLOWML_MAX_FEATURES];
	const struct flowml_flow_info *fi;
	unsigned long long t0 = now_us();
	char s[64], d[64];
	u8 cls, conf;
	int n, r, out;

	if (cmd != FLOWML_EV_FALLBACK_REQ || !tb[FLOWML_A_FLOW] || !tb[FLOWML_A_KEY] || !tb[FLOWML_A_FID] ||
	    !tb[FLOWML_A_SEQ] || !tb[FLOWML_A_RING] || nla_len_(tb[FLOWML_A_FLOW]) < (int)sizeof(*fi))
		return 0;
	fi = nla_data_(tb[FLOWML_A_FLOW]);
	n = nla_len_(tb[FLOWML_A_RING]) / 4;
	if (n > FLOWML_MAX_PKTS) n = FLOWML_MAX_PKTS;
	n_req++;
	{
		static int last_ver = -1;	/* the kernel model (class table) changed */

		if (last_ver >= 0 && fi->model_ver != last_ver) remap();
		last_ver = fi->model_ver;
	}

	flowml_features(&m, &sc, nla_data_(tb[FLOWML_A_RING]), n, feats);
	flowml_predict(&m, feats, &cls, &conf);
	out = cls < m.h->n_class ? map[cls] : -1;
	if (out < 0) n_nomap++;
	if ((out < 0 || (keep_kernel && conf < fi->k_conf)) && fi->k_cls < st.n_class) { out = fi->k_cls; conf = fi->k_conf; }
	if (out < 0) return 0;				/* nothing to say: the kernel times out to its own result */
	if (delay_ms) usleep(delay_ms * 1000);

	nlg_begin(&req, req.family, FLOWML_CMD_SET_CLASS, 0);
	nlg_put(&req, FLOWML_A_KEY, nla_data_(tb[FLOWML_A_KEY]), nla_len_(tb[FLOWML_A_KEY]));
	nlg_put_u32(&req, FLOWML_A_FID, *(__u32 *)nla_data_(tb[FLOWML_A_FID]));
	nlg_put_u16(&req, FLOWML_A_SEQ, *(__u16 *)nla_data_(tb[FLOWML_A_SEQ]));
	nlg_put_u8(&req, FLOWML_A_CLS, out);
	nlg_put_u8(&req, FLOWML_A_CONF, conf);
	r = nlg_call(&req, NULL, NULL);
	if (!r) { n_ok++; if (out != fi->k_cls) n_changed++; }
	else if (r == -ESTALE || r == -ENOENT) n_stale++;
	else n_err++;
	us_sum += now_us() - t0;
	if (verbose)
		printf("fid %u %s %s > %s n=%d kernel %s %u%% -> user %s %u%% (%lluus)%s\n", fi->fid,
		       fi->proto == 6 ? "tcp" : "udp", flowml_ep(s, sizeof(s), fi->l3, fi->o_src, fi->o_sport),
		       flowml_ep(d, sizeof(d), fi->l3, fi->o_dst, fi->o_dport), n, flowml_cls_name(&st, fi->k_cls),
		       fi->k_conf * 100 / 255, flowml_cls_name(&st, out), conf * 100 / 255, now_us() - t0,
		       r ? (r == -ESTALE || r == -ENOENT ? " LATE" : " ERROR") : "");
	return 0;
}

static void on_sig(int s) { (void)s; stop = 1; }

int main(int argc, char **argv)
{
	const char *path = NULL;
	struct sigaction sa = { .sa_handler = on_sig };	/* no SA_RESTART: recv() returns on a signal */
	FILE *f;
	long len;
	void *blob;
	int i, r;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--model") && i + 1 < argc) path = argv[++i];
		else if (!strcmp(argv[i], "--keep-kernel")) keep_kernel = 1;
		else if (!strcmp(argv[i], "--delay-ms") && i + 1 < argc) delay_ms = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-v")) verbose = 1;
		else path = NULL, i = argc;
	}
	if (!path) { fprintf(stderr, "flowml-fbd --model BIG.blob [--keep-kernel] [--delay-ms N] [-v]\n"); return 2; }
	f = fopen(path, "rb");
	if (!f) { perror(path); return 1; }
	fseek(f, 0, SEEK_END); len = ftell(f); rewind(f); blob = malloc(len);
	if (fread(blob, 1, len, f) != (size_t)len) return 1;
	fclose(f);
	r = flowml_blob_validate(blob, len);
	if (r) { fprintf(stderr, "%s: not a valid model (%d)\n", path, r); return 1; }
	flowml_model_map(blob, len, &m);

	if (nlg_open(&req) || nlg_open(&evn)) { fprintf(stderr, "flowml netlink family not found: is flowml_core.ko loaded?\n"); return 1; }
	if (!evn.grp_fallback || nlg_join(&evn, evn.grp_fallback)) { fprintf(stderr, "cannot join the fallback group (need root)\n"); return 1; }
	if (remap() <= 0) { fprintf(stderr, "no class of %s exists in the kernel's class table (kernel model not loaded?)\n", path); return 1; }
	fprintf(stderr, "flowml-fbd: %s: %u trees, %u nodes, n_pkts %u; user_timeout_ms %u\n", path, m.h->n_trees,
		m.h->n_nodes, m.h->n_pkts, st.params.user_timeout_ms);
	sigaction(SIGINT, &sa, NULL); sigaction(SIGTERM, &sa, NULL);
	setvbuf(stdout, NULL, _IOLBF, 0);

	while (!stop) {
		struct pollfd pfd = { .fd = evn.fd, .events = POLLIN };

		if (poll(&pfd, 1, 500) <= 0) continue;
		r = nlg_recv(&evn, 0, cb_req, NULL);
		if (r == -ENOBUFS) n_err++;		/* requests lost: those flows time out in the kernel */
		else if (r < 0 && r != -EINTR) break;
	}
	fprintf(stderr, "flowml-fbd: requests %llu answered %llu (class changed %llu) late %llu errors %llu unmapped %llu, mean %llu us/request\n",
		n_req, n_ok, n_changed, n_stale, n_err, n_nomap, n_req ? us_sum / n_req : 0);
	return 0;
}

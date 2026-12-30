/* flowmlctl: control tool of flowml_core (model, parameters, quick views). */
#include <stddef.h>
#include "nl.h"

static struct flowml_stats st;
static int have_st;

static int cb_stats(int cmd, struct nlattr **tb, void *arg)
{
	if (tb[FLOWML_A_STATS] && nla_len_(tb[FLOWML_A_STATS]) >= (int)sizeof(st)) {
		memcpy(&st, nla_data_(tb[FLOWML_A_STATS]), sizeof(st)); have_st = 1;
	}
	return 0;
}

static int get_stats(struct nlg *n)
{
	nlg_begin(n, n->family, FLOWML_CMD_GET_STATS, 0);
	return nlg_call(n, cb_stats, NULL);
}

static void print_flow(const struct flowml_flow_info *i)
{
	char a[64], b[64];

	printf("%-6u %-10u %-3s %-22s %-22s %-9s %-10s %3u%% %-10s %#7x %#7x seq=%u n=%u recap=%u cap=%uus q=%uus inf=%uus usr=%uus tot=%uus up=%llu dn=%llu drift=%.1fx\n",
	       i->fid, i->ct_id, i->proto == 6 ? "tcp" : "udp",
	       flowml_ep(a, sizeof(a), i->l3, i->o_src, i->o_sport), flowml_ep(b, sizeof(b), i->l3, i->o_dst, i->o_dport),
	       flowml_state_names[i->state], flowml_cls_name(have_st ? &st : NULL, i->cls), i->conf * 100 / 255,
	       flowml_src_names[i->src], i->prio_up, i->prio_down, i->seq, i->n_cap, i->n_recap,
	       i->cap_us, i->queue_us, i->infer_us, i->user_us, i->total_us,
	       (unsigned long long)i->bytes[0], (unsigned long long)i->bytes[1], i->drift_score_x16 / 16.0);
}

static int cb_flow(int cmd, struct nlattr **tb, void *arg)
{
	int *cnt = arg;

	if (tb[FLOWML_A_FLOW] && nla_len_(tb[FLOWML_A_FLOW]) >= (int)sizeof(struct flowml_flow_info)) {
		const struct flowml_flow_info *i = nla_data_(tb[FLOWML_A_FLOW]);

		if (cnt[1] < 0 || i->state == cnt[1]) { print_flow(i); cnt[0]++; }
		if (cnt[2]) {
			int k;

			for (k = 0; k < FLOWML_HIST_K; k++) {
				const struct flowml_sync *s = &i->hist[(i->hist_head + FLOWML_HIST_K - k) % FLOWML_HIST_K];

				printf("    window -%d: up %u B / %u pkts, down %u B / %u pkts\n", k, s->bytes[0], s->pkts[0], s->bytes[1], s->pkts[1]);
			}
		}
	}
	return 0;
}

static void hist_line(const char *name, const __u32 *h)
{
	unsigned long long tot = 0; int i;

	for (i = 0; i < FLOWML_LOG2_BUCKETS; i++) tot += h[i];
	printf("  %-10s n=%-8llu p50=%.0fus p99=%.0fus\n", name, tot, flowml_hist_q(h, 0.5), flowml_hist_q(h, 0.99));
}

#define P(f) { #f, offsetof(struct flowml_params, f) }
static const struct { const char *name; size_t off; } pfields[] = {
	P(n_pkts), P(min_pkts), P(capture_timeout_ms), P(conf_thresh), P(user_timeout_ms), P(max_pending_user),
	P(setprio_timeout_ms), P(sync_period_ms), P(drift_ratio_x16), P(drift_len), P(min_rate_bps),
	P(min_recap_gap_ms), P(max_recap_concurrent), P(default_prio_up), P(default_prio_down),
	P(infer_on_destroy), P(enable), P(mon_events), P(accept_thresh),
};

static __u32 parse_val(const char *name, const char *v)
{
	if (strchr(v, ':')) {			/* tc classid major:minor */
		unsigned mj, mn;

		sscanf(v, "%x:%x", &mj, &mn); return (mj << 16) | mn;
	}
	if (!strcmp(name, "conf_thresh") && strchr(v, '%')) return atoi(v) * 255 / 100;
	if (!strcmp(name, "drift_ratio")) return (__u32)(atof(v) * 16);
	return strtoul(v, NULL, 0);
}

static void print_stats(void)
{
	int i;

	printf("flows %u  policy %s  model %s", st.flows, st.policy_loaded ? "loaded" : "-", st.model_loaded ? "loaded" : "-");
	if (st.model_loaded) printf(" (v%u, %u B, n_pkts %u, %u classes, %u features)", st.model_ver, st.model_len, st.model_n_pkts, st.n_class, st.n_feat);
	printf("\nstate:");
	for (i = 0; i < FLOWML_ST_MAX; i++) printf(" %s=%u", flowml_state_names[i], st.by_state[i]);
	printf("\nclass:");
	for (i = 0; i < st.n_class; i++) printf(" %s=%u", st.cls[i].name, st.by_class[i]);
	printf(" none=%u\nsource:", st.by_class[FLOWML_MAX_CLASSES]);
	for (i = 0; i < FLOWML_SRC_MAX; i++) printf(" %s=%u", flowml_src_names[i], st.by_src[i]);
	printf("\npending_user %u  recap_now %u\ncounters:\n", st.pending_user, st.recap_now);
	for (i = 0; i < FLOWML_CNT_MAX; i++) printf("  %-20s %llu\n", flowml_cnt_names[i], (unsigned long long)st.cnt[i]);
	printf("latency:\n");
	hist_line("capture", st.h_capture); hist_line("queue", st.h_queue); hist_line("infer", st.h_infer);
	hist_line("fallback", st.h_user); hist_line("total", st.h_total);
	printf("class table:\n");
	for (i = 0; i < st.n_class; i++)
		printf("  %-12s prio_up %x:%x prio_down %x:%x\n", st.cls[i].name, st.cls[i].prio_up >> 16, st.cls[i].prio_up & 0xffff, st.cls[i].prio_down >> 16, st.cls[i].prio_down & 0xffff);
	printf("params:\n");
	for (i = 0; i < (int)(sizeof(pfields) / sizeof(pfields[0])); i++)
		printf("  %-22s %u\n", pfields[i].name, *(__u32 *)((char *)&st.params + pfields[i].off));
	printf("  %-22s", "bypass_ports");
	for (i = 0; i < 8; i++) if (st.params.bypass_ports[i]) printf(" %u", st.params.bypass_ports[i]);
	printf("\n");
}

static int load_model(struct nlg *n, const char *path)
{
	FILE *f = fopen(path, "rb"); long len, off = 0; char *buf; int r = 0;
	const long chunk = 16384;

	if (!f) { perror(path); return -1; }
	fseek(f, 0, SEEK_END); len = ftell(f); rewind(f); buf = malloc(len);
	if (fread(buf, 1, len, f) != (size_t)len) { perror("read"); return -1; }
	fclose(f);
	while (off < len && !r) {
		long l = len - off < chunk ? len - off : chunk;

		nlg_begin(n, n->family, FLOWML_CMD_LOAD_MODEL, 0);
		nlg_put_u32(n, FLOWML_A_MODEL_TOTAL, len); nlg_put_u32(n, FLOWML_A_MODEL_OFF, off);
		nlg_put(n, FLOWML_A_MODEL_CHUNK, buf + off, l);
		r = nlg_call(n, NULL, NULL); off += l;
	}
	if (r) fprintf(stderr, "load failed at offset %ld: %s\n", off, strerror(-r));
	else printf("model loaded: %ld bytes\n", len);
	return r;
}

/* the model's classids must exist as tc classes on the egress devices */
static int check(struct nlg *n, int argc, char **argv)
{
	int i, d, bad = 0;

	if (get_stats(n) || !have_st) return 1;
	if (!st.model_loaded) { printf("no model loaded\n"); return 1; }
	for (d = 0; d < argc; d++) {
		char cmd[128], line[512], all[8192] = ""; FILE *p;
		int up = !strncmp(argv[d], "up=", 3); const char *dev = strchr(argv[d], '=') ? strchr(argv[d], '=') + 1 : argv[d];

		snprintf(cmd, sizeof(cmd), "tc class show dev %s 2>&1", dev);
		p = popen(cmd, "r");
		while (p && fgets(line, sizeof(line), p)) strncat(all, line, sizeof(all) - strlen(all) - 1);
		if (p) pclose(p);
		for (i = 0; i < st.n_class; i++) {
			__u32 prio = up ? st.cls[i].prio_up : st.cls[i].prio_down; char id[32];

			snprintf(id, sizeof(id), " %x:%x ", prio >> 16, prio & 0xffff);
			if (strstr(all, id)) printf("ok      %-12s %s class%s on %s\n", st.cls[i].name, up ? "up" : "down", id, dev);
			else { printf("MISSING %-12s %s class%s on %s\n", st.cls[i].name, up ? "up" : "down", id, dev); bad++; }
		}
	}
	return bad != 0;
}

static void usage(void)
{
	fprintf(stderr,
		"flowmlctl stats\n"
		"flowmlctl flows [STATE]             dump every flow (optionally one state, e.g. OFFLOADED)\n"
		"flowmlctl flow FID                  one flow with its sync history\n"
		"flowmlctl load MODEL.blob | unload\n"
		"flowmlctl set NAME=VALUE ...        parameters as shown by 'stats'; bypass_ports=53,123\n"
		"flowmlctl mon on|off                monitor events\n"
		"flowmlctl reclassify [FID]          send one flow (or all) back to capture\n"
		"flowmlctl check up=WANDEV down=LANDEV   class table vs. 'tc class show'\n");
	exit(2);
}

int main(int argc, char **argv)
{
	struct nlg n; int r, cnt[3] = { 0, -1, 0 };

	if (argc < 2) usage();
	r = nlg_open(&n);
	if (r) { fprintf(stderr, "flowml netlink family not found (%s): is flowml_core.ko loaded?\n", strerror(-r)); return 1; }

	if (!strcmp(argv[1], "stats")) {
		r = get_stats(&n);
		if (!r && have_st) print_stats();
	} else if (!strcmp(argv[1], "flows")) {
		get_stats(&n);
		if (argc > 2) {
			int i;

			for (i = 0; i < FLOWML_ST_MAX; i++) if (!strcasecmp(argv[2], flowml_state_names[i])) cnt[1] = i;
			if (cnt[1] < 0) usage();
		}
		nlg_begin(&n, n.family, FLOWML_CMD_GET_FLOWS, NLM_F_DUMP);
		r = nlg_send(&n);
		if (!r) r = nlg_recv(&n, n.seq, cb_flow, cnt);
		fprintf(stderr, "%d flows\n", cnt[0]);
	} else if (!strcmp(argv[1], "flow") && argc > 2) {
		get_stats(&n); cnt[2] = 1;
		nlg_begin(&n, n.family, FLOWML_CMD_GET_FLOWS, 0); nlg_put_u32(&n, FLOWML_A_FID, strtoul(argv[2], NULL, 0));
		r = nlg_call(&n, cb_flow, cnt);
	} else if (!strcmp(argv[1], "load") && argc > 2) {
		r = load_model(&n, argv[2]);
	} else if (!strcmp(argv[1], "unload")) {
		nlg_begin(&n, n.family, FLOWML_CMD_UNLOAD_MODEL, 0); r = nlg_call(&n, NULL, NULL);
	} else if (!strcmp(argv[1], "set") && argc > 2) {
		int a, i;

		r = get_stats(&n);
		if (r || !have_st) goto out;
		for (a = 2; a < argc; a++) {
			char *eq = strchr(argv[a], '='), *name = argv[a]; int ok = 0;

			if (!eq) usage();
			*eq++ = 0;
			if (!strcmp(name, "bypass_ports")) {
				char *t; memset(st.params.bypass_ports, 0, sizeof(st.params.bypass_ports));
				for (i = 0, t = strtok(eq, ","); t && i < 8; t = strtok(NULL, ","), i++) st.params.bypass_ports[i] = atoi(t);
				continue;
			}
			if (!strcmp(name, "drift_ratio")) { st.params.drift_ratio_x16 = parse_val(name, eq); continue; }
			for (i = 0; i < (int)(sizeof(pfields) / sizeof(pfields[0])); i++)
				if (!strcmp(name, pfields[i].name)) { *(__u32 *)((char *)&st.params + pfields[i].off) = parse_val(name, eq); ok = 1; }
			if (!ok) { fprintf(stderr, "unknown parameter %s\n", name); return 2; }
		}
		nlg_begin(&n, n.family, FLOWML_CMD_SET_PARAM, 0); nlg_put(&n, FLOWML_A_PARAMS, &st.params, sizeof(st.params));
		r = nlg_call(&n, NULL, NULL);
	} else if (!strcmp(argv[1], "mon") && argc > 2) {
		nlg_begin(&n, n.family, !strcmp(argv[2], "on") ? FLOWML_CMD_MON_ON : FLOWML_CMD_MON_OFF, 0); r = nlg_call(&n, NULL, NULL);
	} else if (!strcmp(argv[1], "reclassify")) {
		nlg_begin(&n, n.family, FLOWML_CMD_RECLASSIFY, 0);
		if (argc > 2 && strcmp(argv[2], "all")) nlg_put_u32(&n, FLOWML_A_FID, strtoul(argv[2], NULL, 0));
		r = nlg_call(&n, NULL, NULL);
	} else if (!strcmp(argv[1], "check")) {
		return check(&n, argc - 2, argv + 2);
	} else usage();
out:
	if (r) fprintf(stderr, "flowmlctl %s: %s\n", argv[1], strerror(-r));
	return r ? 1 : 0;
}

/* Minimal generic netlink client for the "flowml" family (no libnl on the board). */
#ifndef FLOWML_NL_H
#define FLOWML_NL_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <linux/netlink.h>
#include <linux/genetlink.h>
#include "../include/flowml_uapi.h"

#define NLG_BUF (1 << 18)

struct nlg {
	int fd;
	__u16 family;
	__u32 seq, grp_fallback, grp_monitor;
	char *tx; size_t txlen;		/* message being built */
	char *rx;
};

typedef int (*nlg_cb)(int cmd, struct nlattr **tb, void *arg);	/* tb[FLOWML_A_MAX + 1] */

static inline void nlg_begin(struct nlg *n, __u16 type, __u8 cmd, __u16 flags)
{
	struct nlmsghdr *h = (void *)n->tx;
	struct genlmsghdr *g = (void *)(n->tx + NLMSG_HDRLEN);

	memset(n->tx, 0, NLMSG_HDRLEN + GENL_HDRLEN);
	h->nlmsg_type = type; h->nlmsg_flags = NLM_F_REQUEST | flags; h->nlmsg_seq = ++n->seq;
	g->cmd = cmd; g->version = 1;
	n->txlen = NLMSG_HDRLEN + GENL_HDRLEN;
}

static inline void nlg_put(struct nlg *n, __u16 type, const void *data, size_t len)
{
	struct nlattr *a = (void *)(n->tx + n->txlen);

	a->nla_type = type; a->nla_len = NLA_HDRLEN + len;
	memcpy((char *)a + NLA_HDRLEN, data, len);
	memset((char *)a + NLA_HDRLEN + len, 0, NLA_ALIGN(len) - len);
	n->txlen += NLA_ALIGN(a->nla_len);
}
static inline void nlg_put_u32(struct nlg *n, __u16 t, __u32 v) { nlg_put(n, t, &v, 4); }
static inline void nlg_put_u16(struct nlg *n, __u16 t, __u16 v) { nlg_put(n, t, &v, 2); }
static inline void nlg_put_u8(struct nlg *n, __u16 t, __u8 v) { nlg_put(n, t, &v, 1); }

static inline void nlg_parse(struct nlattr *a, int len, struct nlattr **tb, int max)
{
	memset(tb, 0, sizeof(*tb) * (max + 1));
	while (len >= NLA_HDRLEN && a->nla_len >= NLA_HDRLEN && a->nla_len <= len) {
		int t = a->nla_type & NLA_TYPE_MASK;

		if (t <= max) tb[t] = a;
		len -= NLA_ALIGN(a->nla_len); a = (void *)((char *)a + NLA_ALIGN(a->nla_len));
	}
}
#define nla_data_(a)	((void *)((char *)(a) + NLA_HDRLEN))
#define nla_len_(a)	((int)(a)->nla_len - NLA_HDRLEN)

static inline int nlg_send(struct nlg *n)
{
	struct nlmsghdr *h = (void *)n->tx;
	struct sockaddr_nl sa = { .nl_family = AF_NETLINK };

	h->nlmsg_len = n->txlen;
	return sendto(n->fd, n->tx, n->txlen, 0, (void *)&sa, sizeof(sa)) < 0 ? -errno : 0;
}

/*
 * Read messages. want_seq != 0: stop at the ACK / error / DONE of that request and return its
 * (negative errno) status. want_seq == 0: handle one datagram of events and return.
 */
static inline int nlg_recv(struct nlg *n, __u32 want_seq, nlg_cb cb, void *arg)
{
	struct nlattr *tb[FLOWML_A_MAX + 1];

	for (;;) {
		int len = recv(n->fd, n->rx, NLG_BUF, 0);
		struct nlmsghdr *h;

		if (len < 0) {
			if (errno == EINTR) continue;
			return -errno;		/* ENOBUFS: events were lost */
		}
		for (h = (void *)n->rx; NLMSG_OK(h, (unsigned)len); h = NLMSG_NEXT(h, len)) {
			if (h->nlmsg_type == NLMSG_ERROR) {
				struct nlmsgerr *e = NLMSG_DATA(h);

				if (want_seq && h->nlmsg_seq == want_seq) return e->error;
				continue;
			}
			if (h->nlmsg_type == NLMSG_DONE) {
				if (want_seq && h->nlmsg_seq == want_seq) return 0;
				continue;
			}
			if (h->nlmsg_type != n->family || !cb) continue;
			if (want_seq && h->nlmsg_seq != want_seq && h->nlmsg_seq != 0) continue;
			{
				struct genlmsghdr *g = NLMSG_DATA(h);
				int r;

				nlg_parse((void *)((char *)g + GENL_HDRLEN), h->nlmsg_len - NLMSG_HDRLEN - GENL_HDRLEN, tb, FLOWML_A_MAX);
				r = cb(g->cmd, tb, arg);
				if (r) return r;
			}
		}
		if (!want_seq) return 0;
	}
}

/* send the built request with NLM_F_ACK and wait for its result */
static inline int nlg_call(struct nlg *n, nlg_cb cb, void *arg)
{
	struct nlmsghdr *h = (void *)n->tx;
	int r;

	h->nlmsg_flags |= NLM_F_ACK;
	r = nlg_send(n);
	return r ? r : nlg_recv(n, h->nlmsg_seq, cb, arg);
}

static inline int nlg_open(struct nlg *n)
{
	struct sockaddr_nl sa = { .nl_family = AF_NETLINK };
	int rcv = 4 << 20, len, found = 0;
	struct nlmsghdr *h;

	memset(n, 0, sizeof(*n));
	n->tx = malloc(NLG_BUF); n->rx = malloc(NLG_BUF);
	n->fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_GENERIC);
	if (n->fd < 0 || bind(n->fd, (void *)&sa, sizeof(sa)) < 0) return -errno;
	setsockopt(n->fd, SOL_SOCKET, SO_RCVBUFFORCE, &rcv, sizeof(rcv));
	n->seq = getpid() << 8;

	nlg_begin(n, GENL_ID_CTRL, CTRL_CMD_GETFAMILY, 0);
	nlg_put(n, CTRL_ATTR_FAMILY_NAME, FLOWML_GENL_NAME, sizeof(FLOWML_GENL_NAME));
	if (nlg_send(n)) return -errno;
	len = recv(n->fd, n->rx, NLG_BUF, 0);
	for (h = (void *)n->rx; len > 0 && NLMSG_OK(h, (unsigned)len); h = NLMSG_NEXT(h, len)) {
		struct nlattr *tb[CTRL_ATTR_MAX + 1], *g;
		int rem;

		if (h->nlmsg_type == NLMSG_ERROR) return ((struct nlmsgerr *)NLMSG_DATA(h))->error ? : -ENOENT;
		if (h->nlmsg_type != GENL_ID_CTRL) continue;
		nlg_parse((void *)((char *)NLMSG_DATA(h) + GENL_HDRLEN), h->nlmsg_len - NLMSG_HDRLEN - GENL_HDRLEN, tb, CTRL_ATTR_MAX);
		if (!tb[CTRL_ATTR_FAMILY_ID]) continue;
		n->family = *(__u16 *)nla_data_(tb[CTRL_ATTR_FAMILY_ID]); found = 1;
		if (!tb[CTRL_ATTR_MCAST_GROUPS]) continue;
		g = nla_data_(tb[CTRL_ATTR_MCAST_GROUPS]); rem = nla_len_(tb[CTRL_ATTR_MCAST_GROUPS]);
		while (rem >= NLA_HDRLEN && g->nla_len >= NLA_HDRLEN && g->nla_len <= rem) {
			struct nlattr *gt[CTRL_ATTR_MCAST_GRP_MAX + 1];

			nlg_parse(nla_data_(g), nla_len_(g), gt, CTRL_ATTR_MCAST_GRP_MAX);
			if (gt[CTRL_ATTR_MCAST_GRP_NAME] && gt[CTRL_ATTR_MCAST_GRP_ID]) {
				const char *nm = nla_data_(gt[CTRL_ATTR_MCAST_GRP_NAME]);
				__u32 id = *(__u32 *)nla_data_(gt[CTRL_ATTR_MCAST_GRP_ID]);

				if (!strcmp(nm, FLOWML_GRP_FALLBACK)) n->grp_fallback = id;
				if (!strcmp(nm, FLOWML_GRP_MONITOR)) n->grp_monitor = id;
			}
			rem -= NLA_ALIGN(g->nla_len); g = (void *)((char *)g + NLA_ALIGN(g->nla_len));
		}
	}
	return found ? 0 : -ENOENT;
}

static inline int nlg_join(struct nlg *n, __u32 grp)
{
	return setsockopt(n->fd, SOL_NETLINK, NETLINK_ADD_MEMBERSHIP, &grp, sizeof(grp)) < 0 ? -errno : 0;
}

/* ---- shared formatting ---------------------------------------------------- */
static const char *const flowml_state_names[] = FLOWML_STATE_NAMES;
static const char *const flowml_src_names[] = FLOWML_SRC_NAMES;
static const char *const flowml_cnt_names[] = FLOWML_CNT_NAMES;

#include <arpa/inet.h>
static inline const char *flowml_ep(char *buf, size_t sz, int l3, const __u8 *addr, __be16 port)
{
	char a[INET6_ADDRSTRLEN];

	inet_ntop(l3 == 4 ? AF_INET : AF_INET6, addr, a, sizeof(a));
	snprintf(buf, sz, l3 == 4 ? "%s:%u" : "[%s]:%u", a, ntohs(port));
	return buf;
}

static inline const char *flowml_cls_name(const struct flowml_stats *s, __u8 cls)
{
	return s && cls < s->n_class ? s->cls[cls].name : (cls == FLOWML_CLS_NONE ? "-" : "?");
}

/* value at quantile q (0..1) of a log2 histogram, geometric middle of the bucket */
static inline double flowml_hist_q(const __u32 *h, double q)
{
	unsigned long long tot = 0, acc = 0; int i;

	for (i = 0; i < FLOWML_LOG2_BUCKETS; i++) tot += h[i];
	if (!tot) return 0;
	for (i = 0; i < FLOWML_LOG2_BUCKETS; i++) {
		acc += h[i];
		if (acc >= q * tot) return i ? 1.4142 * (double)(1ULL << i) : 1;
	}
	return 0;
}
#endif

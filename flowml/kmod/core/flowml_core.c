// SPDX-License-Identifier: GPL-2.0
/*
 * flowml_core: per-flow capture -> inference -> QoS -> offload, on top of
 * conntrack and the ECM PCC classifier. See ../../PLAN.md.
 *
 *  B1 flow table      rhashtable keyed by nf_conn pointer (+ one keyed by the
 *                     pre-NAT tuple for the PCC callback and SET_CLASS)
 *  B2 packet hook     POST_ROUTING, just before ECM's hook
 *  B3 capture ring    4 B per packet
 *  B4 PCC             deny while capturing, permit once classified
 *  B6 QoS             skb->priority per direction
 *  B7 timers          timeouts (fast work) and drift (sync work)
 *  B8 generic netlink
 *  B11 life cycle
 *
 * The model and every decision function live in a policy module that
 * registers a struct flowml_policy_ops here.
 */
#define pr_fmt(fmt) "flowml: " fmt

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/rhashtable.h>
#include <linux/llist.h>
#include <linux/workqueue.h>
#include <linux/rwsem.h>
#include <linux/debugfs.h>
#include <linux/seq_file.h>
#include <linux/delay.h>
#include <linux/ip.h>
#include <linux/ipv6.h>
#include <linux/tcp.h>
#include <linux/udp.h>
#include <linux/netfilter.h>
#include <linux/netfilter_ipv4.h>
#include <linux/netfilter_ipv6.h>
#include <net/genetlink.h>
#include <net/netfilter/nf_conntrack.h>
#include <net/netfilter/nf_conntrack_core.h>
#include <net/netfilter/nf_conntrack_acct.h>
#include <net/netfilter/nf_conntrack_ecache.h>

#include "ecm_classifier_pcc_public.h"
#include "flowml_kapi.h"

#define FAST_TICK	msecs_to_jiffies(20)
#define GC_IDLE		(30 * HZ)
#define REPERMIT	2

struct flowml_tkey {			/* pre-NAT tuple, endpoints sorted; == FLOWML_KEY_LEN bytes */
	u8 a[16], b[16];
	__be16 pa, pb;
	u8 proto, l3;
	u16 pad;
};

struct flowml_ring {
	u16 n, cap;
	u32 rec[];
};

struct flowml_flow {
	struct rhash_head ct_node, tk_node;
	unsigned long ct_key;		/* (unsigned long)ct */
	struct flowml_tkey tk;
	struct nf_conn *ct;		/* no reference held: valid until IPCT_DESTROY (dead = 1) */
	u32 chk;			/* guards against the nf_conn address being reused */
	u32 fid, ct_id;
	spinlock_t lock;
	refcount_t ref;

	u8 state, seen_dir, cls, conf, src, k_cls, k_conf;
	u8 up_dir;			/* conntrack direction that is "up" */
	u8 l3, proto;
	u8 dead, confirmed, in_recap, repermit, on_trans, queued;
	u8 hist_head, hist_filled, drift_run;
	u8 relabel;			/* class changed by userspace while offloaded (nl_set_class) */
	u16 seq, model_ver, n_recap, n_cap;
	u32 prio_up, prio_down;
	u32 drift_score;
	struct flowml_ring *ring;	/* written by the hook only while state is (RE)CAPTURE */
	u64 last_ns;			/* previous captured packet */
	unsigned long deadline, last_seen;

	u64 acct_last[2][2];		/* [up/down][bytes,pkts] at the last sync */
	struct flowml_sync hist[FLOWML_HIST_K];

	u64 t_new, t_cap_start, t_cap_end, t_infer_start, t_infer_end, t_user_req, t_user_rsp, t_permit,
	    t_last_recap;		/* ktime ns */

	/* tuples for userspace */
	u8 o_src[16], o_dst[16], r_src[16], r_dst[16];
	__be16 o_sport, o_dport, r_sport, r_dport;

	struct llist_node infer_node;
	struct list_head trans_node;
	struct rcu_head rcu;
};

static const struct rhashtable_params ct_params = {
	.key_len = sizeof(unsigned long),
	.key_offset = offsetof(struct flowml_flow, ct_key),
	.head_offset = offsetof(struct flowml_flow, ct_node),
	.automatic_shrinking = true,
};

static const struct rhashtable_params tk_params = {
	.key_len = sizeof(struct flowml_tkey),
	.key_offset = offsetof(struct flowml_flow, tk),
	.head_offset = offsetof(struct flowml_flow, tk_node),
	.automatic_shrinking = true,
};

static struct {
	struct rhashtable by_ct, by_tk;
	struct kmem_cache *cache;
	struct workqueue_struct *wq;
	struct work_struct infer_work;
	struct delayed_work fast_work, sync_work;
	struct llist_head infer_q;
	struct list_head trans;
	spinlock_t trans_lock;

	struct rw_semaphore model_sem;	/* ops, model, desc */
	const struct flowml_policy_ops *ops;
	void *model;
	size_t model_len;
	struct flowml_model_desc desc;

	struct flowml_params p;		/* written under genl mutex, read locklessly */
	u32 n_cap;			/* packets to capture for new flows; 0 = bypass */
	u32 mode;			/* effective p.enable: 0 when there is nothing to run */

	void *upload;			/* LOAD_MODEL in progress (genl mutex) */
	u32 upload_total, upload_got;

	u64 __percpu *cnt;
	atomic_t by_state[FLOWML_ST_MAX], by_class[FLOWML_MAX_CLASSES + 1], by_src[FLOWML_SRC_MAX];
	atomic_t flows, pending_user, recap_now, next_fid;
	atomic_t h_infer[FLOWML_LOG2_BUCKETS], h_queue[FLOWML_LOG2_BUCKETS], h_user[FLOWML_LOG2_BUCKETS],
		 h_capture[FLOWML_LOG2_BUCKETS], h_total[FLOWML_LOG2_BUCKETS];

	struct dentry *dbg;
	bool pcc_registered, exiting;
} fm;

static bool decel_on_setprio = true;
module_param(decel_on_setprio, bool, 0644);
MODULE_PARM_DESC(decel_on_setprio, "defunct the ECM connection when the class changes so emesh re-reads skb->priority");

static struct genl_family flowml_family;
enum { GRP_FALLBACK, GRP_MONITOR };

#define CNT(x)		this_cpu_inc(fm.cnt[FLOWML_CNT_##x])
#define CNT_ADD(x, n)	this_cpu_add(fm.cnt[FLOWML_CNT_##x], n)

static inline void hist_add(atomic_t *h, u64 us)
{
	int b = us ? ilog2(us) : 0;

	atomic_inc(&h[min(b, FLOWML_LOG2_BUCKETS - 1)]);
}

static inline u32 ns_to_us32(u64 a, u64 b)
{
	u64 d = b > a ? div_u64(b - a, 1000) : 0;

	return d > U32_MAX ? U32_MAX : (u32)d;
}

/* ---- state bookkeeping ------------------------------------------------------ */

static void set_state(struct flowml_flow *f, u8 st)
{
	atomic_dec(&fm.by_state[f->state]);
	atomic_inc(&fm.by_state[st]);
	WRITE_ONCE(f->state, st);
}

static inline int cls_idx(u8 cls)
{
	return cls < FLOWML_MAX_CLASSES ? cls : FLOWML_MAX_CLASSES;
}

static void set_class(struct flowml_flow *f, u8 cls, u8 conf, u8 src)
{
	atomic_dec(&fm.by_class[cls_idx(f->cls)]);
	atomic_dec(&fm.by_src[f->src]);
	f->cls = cls;
	f->conf = conf;
	f->src = src;
	atomic_inc(&fm.by_class[cls_idx(cls)]);
	atomic_inc(&fm.by_src[src]);
}

static void flow_free_rcu(struct rcu_head *rcu)
{
	struct flowml_flow *f = container_of(rcu, struct flowml_flow, rcu);

	kfree(f->ring);
	kmem_cache_free(fm.cache, f);
}

static void flow_put(struct flowml_flow *f)
{
	if (refcount_dec_and_test(&f->ref))
		call_rcu(&f->rcu, flow_free_rcu);
}

static void trans_add(struct flowml_flow *f)
{
	spin_lock_bh(&fm.trans_lock);
	if (!f->on_trans && !f->dead) {
		f->on_trans = 1;
		list_add_tail(&f->trans_node, &fm.trans);
	}
	spin_unlock_bh(&fm.trans_lock);
	if (!fm.exiting)
		queue_delayed_work(fm.wq, &fm.fast_work, FAST_TICK);
}

static void queue_infer(struct flowml_flow *f)
{
	/* caller holds f->lock */
	if (f->queued)
		return;
	f->queued = 1;
	refcount_inc(&f->ref);
	llist_add(&f->infer_node, &fm.infer_q);
	queue_work(fm.wq, &fm.infer_work);
}

/* ---- keys ---------------------------------------------------------------------- */

static void addr_copy(u8 *dst, const union nf_inet_addr *a, u8 l3)
{
	memset(dst, 0, 16);
	memcpy(dst, a, l3 == NFPROTO_IPV4 ? 4 : 16);
}

static void tkey_make(struct flowml_tkey *k, u8 l3, u8 proto, const u8 *a, __be16 pa, const u8 *b, __be16 pb)
{
	int c = memcmp(a, b, 16);

	memset(k, 0, sizeof(*k));
	if (c < 0 || (c == 0 && ntohs(pa) <= ntohs(pb))) {
		memcpy(k->a, a, 16); k->pa = pa;
		memcpy(k->b, b, 16); k->pb = pb;
	} else {
		memcpy(k->a, b, 16); k->pa = pb;
		memcpy(k->b, a, 16); k->pb = pa;
	}
	k->proto = proto;
	k->l3 = l3;
}

static inline u32 ct_chk(const struct nf_conn *ct)
{
	const struct nf_conntrack_tuple *t = &ct->tuplehash[IP_CT_DIR_ORIGINAL].tuple;

	return t->src.u3.all[0] ^ t->src.u3.all[3] ^ rol32(t->dst.u3.all[0] ^ t->dst.u3.all[3], 13) ^
	       rol32(((u32)t->src.u.all << 16) | t->dst.u.all, 7) ^ t->dst.protonum;
}

/* ---- ECM PCC ------------------------------------------------------------------- */

enum { PCC_PERMIT, PCC_DENY, PCC_DECEL };

/*
 * ECM finds its connection by the non-NAT tuple (either order); the MACs are
 * not used by these calls. Ports are passed in network order.
 */
static void pcc_call(const struct flowml_flow *f, int what)
{
	static u8 nomac[ETH_ALEN];
	const struct flowml_tkey *k = &f->tk;

	if (!fm.pcc_registered)
		return;
	if (k->l3 == NFPROTO_IPV4) {
		__be32 a, b;

		memcpy(&a, k->a, 4);
		memcpy(&b, k->b, 4);
		if (what == PCC_PERMIT)
			ecm_classifier_pcc_permit_accel_v4(nomac, a, k->pa, nomac, b, k->pb, k->proto);
		else if (what == PCC_DENY)
			ecm_classifier_pcc_deny_accel_v4(nomac, a, k->pa, nomac, b, k->pb, k->proto);
		else
			ecm_classifier_pcc_decel_v4(nomac, a, k->pa, nomac, b, k->pb, k->proto);
	} else {
		struct in6_addr a, b;

		memcpy(&a, k->a, 16);
		memcpy(&b, k->b, 16);
		if (what == PCC_PERMIT)
			ecm_classifier_pcc_permit_accel_v6(nomac, &a, k->pa, nomac, &b, k->pb, k->proto);
		else if (what == PCC_DENY)
			ecm_classifier_pcc_deny_accel_v6(nomac, &a, k->pa, nomac, &b, k->pb, k->proto);
		else
			ecm_classifier_pcc_decel_v6(nomac, &a, k->pa, nomac, &b, k->pb, k->proto);
	}
}

static ecm_classifier_pcc_result_t pcc_decide(const struct flowml_tkey *k)
{
	struct flowml_flow *f;
	ecm_classifier_pcc_result_t r = ECM_CLASSIFIER_PCC_RESULT_PERMITTED;

	CNT(PCC_CB);
	rcu_read_lock();
	f = rhashtable_lookup(&fm.by_tk, k, tk_params);
	if (f && READ_ONCE(f->state) != FLOWML_ST_OFFLOADED) {
		r = ECM_CLASSIFIER_PCC_RESULT_DENIED;
		CNT(PCC_CB_DENY);
	}
	rcu_read_unlock();
	return r;
}

static ecm_classifier_pcc_result_t
pcc_okay_v4(struct ecm_classifier_pcc_registrant *r, uint8_t *smac, __be32 sip, int sport,
	    uint8_t *dmac, __be32 dip, int dport, int proto)
{
	struct flowml_tkey k;
	u8 a[16] = { 0 }, b[16] = { 0 };

	memcpy(a, &sip, 4);
	memcpy(b, &dip, 4);
	tkey_make(&k, NFPROTO_IPV4, proto, a, (__force __be16)sport, b, (__force __be16)dport);
	return pcc_decide(&k);
}

static ecm_classifier_pcc_result_t
pcc_okay_v6(struct ecm_classifier_pcc_registrant *r, uint8_t *smac, struct in6_addr *sip, int sport,
	    uint8_t *dmac, struct in6_addr *dip, int dport, int proto)
{
	struct flowml_tkey k;

	tkey_make(&k, NFPROTO_IPV6, proto, (u8 *)sip, (__force __be16)sport, (u8 *)dip, (__force __be16)dport);
	return pcc_decide(&k);
}

static void pcc_ref(struct ecm_classifier_pcc_registrant *r)
{
	atomic_inc(&r->ref_count);
}

static void pcc_deref(struct ecm_classifier_pcc_registrant *r)
{
	atomic_dec(&r->ref_count);
}

/*
 * this_module stays NULL on purpose: ECM would otherwise pin the module for as
 * long as it is registered and rmmod could never run the exit path that
 * unregisters. The exit path waits for ref_count to drop instead.
 */
static struct ecm_classifier_pcc_registrant pcc_reg = {
	.version = 1,
	.ref_count = ATOMIC_INIT(1),
	.ref = pcc_ref,
	.deref = pcc_deref,
	.okay_to_accel_v4 = pcc_okay_v4,
	.okay_to_accel_v6 = pcc_okay_v6,
};

/* ---- netlink helpers ----------------------------------------------------------- */

static void fill_info(const struct flowml_flow *f, struct flowml_flow_info *i)
{
	u64 now = ktime_get_ns();
	const struct nf_conn_acct *acct;
	int d;

	memset(i, 0, sizeof(*i));
	i->ct_id = f->ct_id;
	i->fid = f->fid;
	i->l3 = f->l3 == NFPROTO_IPV4 ? 4 : 6;
	i->proto = f->proto;
	i->state = f->state;
	i->cls = f->cls;
	i->conf = f->conf;
	i->src = f->src;
	i->k_cls = f->k_cls;
	i->k_conf = f->k_conf;
	i->up_is_orig = f->up_dir == IP_CT_DIR_ORIGINAL;
	i->drift_run = f->drift_run;
	i->seq = f->seq;
	i->model_ver = f->model_ver;
	i->n_recap = f->n_recap;
	i->n_cap = f->n_cap;
	i->prio_up = f->prio_up;
	i->prio_down = f->prio_down;
	memcpy(i->o_src, f->o_src, 16); memcpy(i->o_dst, f->o_dst, 16);
	memcpy(i->r_src, f->r_src, 16); memcpy(i->r_dst, f->r_dst, 16);
	i->o_sport = f->o_sport; i->o_dport = f->o_dport;
	i->r_sport = f->r_sport; i->r_dport = f->r_dport;
	i->age_ms = ns_to_us32(f->t_new, now) / 1000;
	i->cap_us = ns_to_us32(f->t_cap_start, f->t_cap_end);
	i->queue_us = ns_to_us32(f->t_cap_end, f->t_infer_start);
	i->infer_us = ns_to_us32(f->t_infer_start, f->t_infer_end);
	i->user_us = ns_to_us32(f->t_user_req, f->t_user_rsp);
	i->total_us = ns_to_us32(f->t_cap_start, f->t_permit);
	i->since_recap_ms = f->t_last_recap ? ns_to_us32(f->t_last_recap, now) / 1000 : 0;
	i->drift_score_x16 = f->drift_score;
	memcpy(i->hist, f->hist, sizeof(i->hist));
	i->hist_head = f->hist_head;
	/* f->ct may only be touched while the entry is alive; caller holds f->lock */
	if (!f->dead && f->confirmed) {
		acct = nf_conn_acct_find(f->ct);
		if (acct) {
			for (d = 0; d < 2; d++) {
				int cd = d == 0 ? f->up_dir : !f->up_dir;

				i->bytes[d] = atomic64_read(&acct->counter[cd].bytes);
				i->pkts[d] = atomic64_read(&acct->counter[cd].packets);
			}
		}
	}
}

static void send_event(struct flowml_flow *f, u8 cmd, gfp_t gfp)
{
	struct flowml_flow_info *i;
	struct sk_buff *skb;
	void *hdr;

	if (!READ_ONCE(fm.p.mon_events) ||
	    !genl_has_listeners(&flowml_family, &init_net, GRP_MONITOR))
		return;
	skb = genlmsg_new(nla_total_size(sizeof(*i)), gfp);
	if (!skb)
		goto drop;
	hdr = genlmsg_put(skb, 0, 0, &flowml_family, 0, cmd);
	if (!hdr)
		goto free;
	i = nla_data(nla_reserve(skb, FLOWML_A_FLOW, sizeof(*i)));
	spin_lock_bh(&f->lock);
	fill_info(f, i);
	spin_unlock_bh(&f->lock);
	genlmsg_end(skb, hdr);
	if (genlmsg_multicast(&flowml_family, skb, 0, GRP_MONITOR, gfp) == -ENOBUFS)
		CNT(EVENT_DROP);
	return;
free:
	nlmsg_free(skb);
drop:
	CNT(EVENT_DROP);
}

/* ---- transitions (process context unless noted) --------------------------------- */

static void acct_baseline(struct flowml_flow *f)
{
	const struct nf_conn_acct *acct = f->confirmed ? nf_conn_acct_find(f->ct) : NULL;
	int d;

	f->hist_filled = 0;
	f->drift_run = 0;
	for (d = 0; d < 2; d++) {
		int cd = d == 0 ? f->up_dir : !f->up_dir;

		f->acct_last[d][0] = acct ? atomic64_read(&acct->counter[cd].bytes) : 0;
		f->acct_last[d][1] = acct ? atomic64_read(&acct->counter[cd].packets) : 0;
	}
}

/* caller holds f->lock, flow alive */
static void go_offloaded_locked(struct flowml_flow *f)
{
	set_state(f, FLOWML_ST_OFFLOADED);
	f->repermit = REPERMIT;
	if (f->in_recap) {
		f->in_recap = 0;
		atomic_dec(&fm.recap_now);
	}
	if (f->relabel) {
		f->relabel = 0;
	} else {
		f->t_permit = ktime_get_ns();
		acct_baseline(f);
		hist_add(fm.h_total, ns_to_us32(f->t_cap_start, f->t_permit));
	}
	CNT(PERMIT);
}

/*
 * Give the flow its class and start the way back to the PPE.
 * prio comes from the model's class table (model_sem held by the caller) or,
 * for FLOWML_CLS_NONE, from the default priorities.
 */
static void apply_class(struct flowml_flow *f, u8 cls, u8 conf, u8 src)
{
	u32 up, down;
	bool changed, permit = false;
	struct flowml_ring *ring;

	/* not confident enough (kernel, fallback, timeout alike): best effort */
	if (cls < fm.desc.n_class && conf < fm.p.accept_thresh) {
		int i;
		CNT(BELOW_ACCEPT);
		for (i = 0; i < fm.desc.n_class; i++)
			if (!strncmp(fm.desc.cls[i].name, "Background", sizeof(fm.desc.cls[i].name)))
				break;
		cls = i;		/* == n_class (no Background): default prio */
	}
	if (cls < fm.desc.n_class) {
		up = fm.desc.cls[cls].prio_up;
		down = fm.desc.cls[cls].prio_down;
	} else {
		cls = FLOWML_CLS_NONE;
		up = fm.p.default_prio_up;
		down = fm.p.default_prio_down;
	}

	spin_lock_bh(&f->lock);
	if (f->dead) {
		spin_unlock_bh(&f->lock);
		return;
	}
	set_class(f, cls, conf, src);
	f->model_ver = fm.desc.model_ver;
	changed = f->prio_up != up || f->prio_down != down;
	WRITE_ONCE(f->prio_up, up);
	WRITE_ONCE(f->prio_down, down);
	ring = f->ring;
	f->ring = NULL;
	if (changed && fm.p.setprio_timeout_ms) {
		f->seen_dir = 0;
		f->deadline = jiffies + msecs_to_jiffies(fm.p.setprio_timeout_ms);
		set_state(f, FLOWML_ST_SET_PRIO);
	} else {
		go_offloaded_locked(f);
		permit = true;
	}
	spin_unlock_bh(&f->lock);
	kfree(ring);

	/*
	 * emesh latches skb->priority of the first packets of a connection, so a
	 * new priority only reaches the PPE rule through a fresh ECM connection.
	 */
	if (changed && decel_on_setprio)
		pcc_call(f, PCC_DECEL);
	if (permit)
		pcc_call(f, PCC_PERMIT);
	send_event(f, FLOWML_EV_CLASSIFIED, GFP_KERNEL);
}

static bool start_recapture(struct flowml_flow *f, bool forced)
{
	struct flowml_ring *ring;
	u32 n = READ_ONCE(fm.n_cap);
	u64 now = ktime_get_ns();

	if (!n || READ_ONCE(fm.mode) != 1)
		return false;
	if (atomic_read(&fm.recap_now) >= (int)fm.p.max_recap_concurrent) {
		CNT(RECAP_LIMITED);
		return false;
	}
	ring = kmalloc(struct_size(ring, rec, n), GFP_KERNEL);
	if (!ring) {
		CNT(ALLOC_FAIL);
		return false;
	}
	ring->n = 0;
	ring->cap = n;

	spin_lock_bh(&f->lock);
	if (f->dead || f->state != FLOWML_ST_OFFLOADED ||
	    (!forced && f->t_last_recap &&
	     now - f->t_last_recap < (u64)fm.p.min_recap_gap_ms * NSEC_PER_MSEC)) {
		spin_unlock_bh(&f->lock);
		kfree(ring);
		if (!forced)
			CNT(RECAP_LIMITED);
		return false;
	}
	f->ring = ring;
	f->seq++;
	f->n_recap++;
	f->in_recap = 1;
	f->t_cap_start = f->t_last_recap = now;
	f->t_user_req = f->t_user_rsp = 0;
	f->last_ns = 0;
	f->deadline = jiffies + msecs_to_jiffies(fm.p.capture_timeout_ms);
	atomic_inc(&fm.recap_now);
	set_state(f, FLOWML_ST_RECAPTURE);
	spin_unlock_bh(&f->lock);

	CNT(RECAPTURE);
	trans_add(f);
	pcc_call(f, PCC_DENY);		/* PPE rule removed, packets come back to the CPU */
	return true;
}

/* ---- destroy ---------------------------------------------------------------------- */

/* Any context. removes the entry; returns with the table's reference dropped. */
static void flow_destroy(struct flowml_flow *f, bool event)
{
	if (rhashtable_remove_fast(&fm.by_ct, &f->ct_node, ct_params))
		return;				/* somebody else got there first */
	rhashtable_remove_fast(&fm.by_tk, &f->tk_node, tk_params);

	if (event)
		send_event(f, FLOWML_EV_DESTROY, GFP_ATOMIC);

	spin_lock_bh(&fm.trans_lock);
	spin_lock(&f->lock);
	f->dead = 1;
	if (f->on_trans) {
		list_del(&f->trans_node);
		f->on_trans = 0;
	}
	if (f->state == FLOWML_ST_WAIT_USER)
		atomic_dec(&fm.pending_user);
	if (f->in_recap) {
		f->in_recap = 0;
		atomic_dec(&fm.recap_now);
	}
	atomic_dec(&fm.by_state[f->state]);
	atomic_dec(&fm.by_class[cls_idx(f->cls)]);
	atomic_dec(&fm.by_src[f->src]);
	spin_unlock(&f->lock);
	spin_unlock_bh(&fm.trans_lock);

	atomic_dec(&fm.flows);
	CNT(FLOWS_DESTROYED);
	flow_put(f);
}

static int flowml_ct_event(struct notifier_block *nb, unsigned long events, void *ptr)
{
	const struct nf_ct_event *item = ptr;
	unsigned long key = (unsigned long)item->ct;
	struct flowml_flow *f;

	if (!(events & (1 << IPCT_DESTROY)))
		return NOTIFY_DONE;
	rcu_read_lock();
	f = rhashtable_lookup(&fm.by_ct, &key, ct_params);
	if (f)
		flow_destroy(f, true);
	rcu_read_unlock();
	return NOTIFY_DONE;
}

static struct notifier_block flowml_ct_nb = { .notifier_call = flowml_ct_event };

/* ---- packet hook ------------------------------------------------------------------- */

static bool port_bypassed(u16 port)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(fm.p.bypass_ports); i++)
		if (fm.p.bypass_ports[i] && fm.p.bypass_ports[i] == port)
			return true;
	return false;
}

static struct flowml_flow *flow_create(struct nf_conn *ct, u32 mode)
{
	const struct nf_conntrack_tuple *o = &ct->tuplehash[IP_CT_DIR_ORIGINAL].tuple;
	const struct nf_conntrack_tuple *r = &ct->tuplehash[IP_CT_DIR_REPLY].tuple;
	u8 l3 = nf_ct_l3num(ct), proto = nf_ct_protonum(ct);
	struct flowml_flow *f, *old;
	u32 n = READ_ONCE(fm.n_cap);
	u64 now;
	int tries = 2;

	if ((proto != IPPROTO_TCP && proto != IPPROTO_UDP) || (l3 != NFPROTO_IPV4 && l3 != NFPROTO_IPV6))
		return NULL;
	if (port_bypassed(ntohs(o->dst.u.all)) || port_bypassed(ntohs(r->src.u.all))) {
		CNT(BYPASS);
		return NULL;
	}
	if (mode == 1 && !n)
		return NULL;

	f = kmem_cache_zalloc(fm.cache, GFP_ATOMIC);
	if (!f)
		goto fail;
	if (mode == 1) {
		f->ring = kmalloc(struct_size(f->ring, rec, n), GFP_ATOMIC);
		if (!f->ring) {
			kmem_cache_free(fm.cache, f);
			goto fail;
		}
		f->ring->n = 0;
		f->ring->cap = n;
	}
	now = ktime_get_ns();
	spin_lock_init(&f->lock);
	refcount_set(&f->ref, 1);
	f->ct = ct;
	f->ct_key = (unsigned long)ct;
	f->chk = ct_chk(ct);
	f->ct_id = nf_ct_get_id(ct);
	f->fid = atomic_inc_return(&fm.next_fid);
	f->l3 = l3;
	f->proto = proto;
	addr_copy(f->o_src, &o->src.u3, l3); addr_copy(f->o_dst, &o->dst.u3, l3);
	addr_copy(f->r_src, &r->src.u3, l3); addr_copy(f->r_dst, &r->dst.u3, l3);
	f->o_sport = o->src.u.all; f->o_dport = o->dst.u.all;
	f->r_sport = r->src.u.all; f->r_dport = r->dst.u.all;
	/* ECM's non-NAT view of the connection: initiator and the real responder */
	tkey_make(&f->tk, l3, proto, f->o_src, f->o_sport, f->r_src, f->r_sport);
	/* port forward from the WAN: the initiator is the remote side */
	f->up_dir = (ct->status & IPS_DST_NAT) && !(ct->status & IPS_SRC_NAT) ? IP_CT_DIR_REPLY : IP_CT_DIR_ORIGINAL;
	f->cls = f->k_cls = FLOWML_CLS_NONE;
	f->src = FLOWML_SRC_NONE;
	f->prio_up = fm.p.default_prio_up;
	f->prio_down = fm.p.default_prio_down;
	f->t_new = f->t_cap_start = now;
	f->last_seen = jiffies;
	f->state = mode == 1 ? FLOWML_ST_CAPTURE : FLOWML_ST_OFFLOADED;
	f->deadline = jiffies + msecs_to_jiffies(fm.p.capture_timeout_ms);

	if (rhashtable_lookup_insert_fast(&fm.by_ct, &f->ct_node, ct_params)) {
		/* lost a race with the other direction of the same connection */
		kfree(f->ring);
		kmem_cache_free(fm.cache, f);
		return rhashtable_lookup(&fm.by_ct, &ct, ct_params);
	}
	while (tries--) {
		old = rhashtable_lookup_get_insert_fast(&fm.by_tk, &f->tk_node, tk_params);
		if (!old)
			break;
		if (IS_ERR(old) || !tries) {
			rhashtable_remove_fast(&fm.by_ct, &f->ct_node, ct_params);
			kfree(f->ring);
			kfree_rcu(f, rcu);	/* a lookup may already have seen it; ring was never shared */
			goto fail;
		}
		/* same tuple under another nf_conn: the old connection died without an event */
		CNT(STALE_ENTRY);
		flow_destroy(old, false);
	}
	atomic_inc(&fm.flows);
	atomic_inc(&fm.by_state[f->state]);
	atomic_inc(&fm.by_class[FLOWML_MAX_CLASSES]);
	atomic_inc(&fm.by_src[FLOWML_SRC_NONE]);
	CNT(FLOWS_CREATED);
	if (mode == 1)
		trans_add(f);
	return f;
fail:
	CNT(ALLOC_FAIL);
	return NULL;
}

/* caller holds f->lock */
static void ring_close(struct flowml_flow *f)
{
	f->t_cap_end = ktime_get_ns();
	f->n_cap = f->ring ? f->ring->n : 0;
	set_state(f, FLOWML_ST_INFER);
	hist_add(fm.h_capture, ns_to_us32(f->t_cap_start, f->t_cap_end));
	queue_infer(f);
}

static void capture(struct flowml_flow *f, const struct sk_buff *skb, bool up)
{
	u32 len = skb->len, segs = 1, seg_len = len, iat;
	u64 now = ktime_get_ns();
	struct flowml_ring *r;

	if (skb_is_gso(skb)) {
		/* GRO merged several wire packets: record them one by one */
		u32 hdr = skb_transport_offset(skb) - skb_network_offset(skb) +
			  (f->proto == IPPROTO_TCP ? tcp_hdrlen(skb) : sizeof(struct udphdr));
		u32 gso = skb_shinfo(skb)->gso_size;

		if (gso && len > hdr) {
			segs = DIV_ROUND_UP(len - hdr, gso);
			seg_len = hdr + gso;
			len = hdr + (len - hdr) - (segs - 1) * gso;	/* last segment */
		}
	}

	spin_lock(&f->lock);
	r = f->ring;
	if (!r || (f->state != FLOWML_ST_CAPTURE && f->state != FLOWML_ST_RECAPTURE)) {
		spin_unlock(&f->lock);
		return;
	}
	iat = f->last_ns ? min_t(u64, div_u64(now - f->last_ns, 1000), FLOWML_REC_IAT_MAX) : 0;
	f->last_ns = now;
	while (segs && r->n < r->cap) {
		u32 l = segs == 1 ? len : seg_len;

		r->rec[r->n++] = FLOWML_REC(up, min_t(u32, l, FLOWML_REC_SIZE_MAX), iat);
		iat = 0;
		segs--;
		CNT(PKTS_CAPTURED);
	}
	if (r->n >= r->cap) {
		CNT(CAPTURE_DONE);
		ring_close(f);
	}
	spin_unlock(&f->lock);
}

static unsigned int flowml_hook(void *priv, struct sk_buff *skb, const struct nf_hook_state *st)
{
	enum ip_conntrack_info ctinfo;
	struct nf_conn *ct = nf_ct_get(skb, &ctinfo);
	struct flowml_flow *f;
	unsigned long key;
	u32 mode, prio;
	bool up;
	u8 state;

	/* forwarded traffic only: locally generated packets have no input interface */
	if (!ct || ctinfo == IP_CT_UNTRACKED || !skb->skb_iif)
		return NF_ACCEPT;

	key = (unsigned long)ct;
	f = rhashtable_lookup(&fm.by_ct, &key, ct_params);
	if (f && unlikely(f->chk != ct_chk(ct))) {
		CNT(STALE_ENTRY);
		flow_destroy(f, false);
		f = NULL;
	}
	if (!f) {
		mode = READ_ONCE(fm.mode);
		if (!mode)
			return NF_ACCEPT;
		f = flow_create(ct, mode);
		if (!f)
			return NF_ACCEPT;
	}
	CNT(PKTS_SEEN);
	f->last_seen = jiffies;
	if (unlikely(!f->confirmed) && nf_ct_is_confirmed(ct))
		f->confirmed = 1;

	up = CTINFO2DIR(ctinfo) == f->up_dir;
	state = READ_ONCE(f->state);
	if (state == FLOWML_ST_CAPTURE || state == FLOWML_ST_RECAPTURE) {
		capture(f, skb, up);
	} else if (state == FLOWML_ST_SET_PRIO) {
		u8 seen = f->seen_dir | (up ? 1 : 2);

		if (seen != f->seen_dir) {
			f->seen_dir = seen;
			if (seen == 3)		/* both directions carry the new priority: permit now */
				mod_delayed_work(fm.wq, &fm.fast_work, 0);
		}
	}

	prio = up ? READ_ONCE(f->prio_up) : READ_ONCE(f->prio_down);
	if (prio)
		skb->priority = prio;
	return NF_ACCEPT;
}

static const struct nf_hook_ops flowml_hooks[] = {
	/*
	 * A hook registered later goes in front of the ones that already have the
	 * same priority: NAT_SRC + 1 puts us after source NAT and just before ECM.
	 */
	{ .hook = flowml_hook, .pf = NFPROTO_IPV4, .hooknum = NF_INET_POST_ROUTING, .priority = NF_IP_PRI_NAT_SRC + 1 },
	{ .hook = flowml_hook, .pf = NFPROTO_IPV6, .hooknum = NF_INET_POST_ROUTING, .priority = NF_IP6_PRI_NAT_SRC + 1 },
};

/* ---- inference worker ---------------------------------------------------------------- */

static int send_fallback(struct flowml_flow *f, const s64 *feats, int n_feat, u8 cmd)
{
	struct flowml_flow_info *i;
	struct sk_buff *skb;
	void *hdr;
	int n = f->ring->n;

	if (!genl_has_listeners(&flowml_family, &init_net, GRP_FALLBACK))
		return -ESRCH;
	skb = genlmsg_new(nla_total_size(sizeof(*i)) + nla_total_size(FLOWML_KEY_LEN) +
			  nla_total_size(n * 4) + nla_total_size(n_feat * 8) + 4 * nla_total_size(4), GFP_KERNEL);
	if (!skb)
		return -ENOMEM;
	hdr = genlmsg_put(skb, 0, 0, &flowml_family, 0, cmd);
	i = nla_data(nla_reserve(skb, FLOWML_A_FLOW, sizeof(*i)));
	spin_lock_bh(&f->lock);
	fill_info(f, i);
	spin_unlock_bh(&f->lock);
	nla_put(skb, FLOWML_A_KEY, FLOWML_KEY_LEN, &f->tk);
	nla_put_u32(skb, FLOWML_A_FID, f->fid);
	nla_put_u16(skb, FLOWML_A_SEQ, f->seq);
	nla_put_u32(skb, FLOWML_A_DEADLINE_MS, fm.p.user_timeout_ms);
	nla_put(skb, FLOWML_A_RING, n * 4, f->ring->rec);
	if (n_feat)
		nla_put(skb, FLOWML_A_FEATS, n_feat * 8, feats);
	genlmsg_end(skb, hdr);
	return genlmsg_multicast(&flowml_family, skb, 0, GRP_FALLBACK, GFP_KERNEL);
}

static void infer_one(struct flowml_flow *f)
{
	static s64 feats[FLOWML_MAX_FEATURES];	/* one worker at a time (ordered workqueue) */
	static struct flowml_flow_info inf;
	u8 cls = FLOWML_CLS_NONE, conf = 0;
	int n, ret = -ENODEV;
	bool mid;

	/* the ring is ours: the hook stopped writing when the state left (RE)CAPTURE */
	spin_lock_bh(&f->lock);
	f->queued = 0;
	if (f->dead || f->state != FLOWML_ST_INFER) {
		spin_unlock_bh(&f->lock);
		return;
	}
	f->t_infer_start = ktime_get_ns();
	fill_info(f, &inf);
	spin_unlock_bh(&f->lock);
	hist_add(fm.h_queue, ns_to_us32(f->t_cap_end, f->t_infer_start));

	n = f->ring ? f->ring->n : 0;
	if (n >= (int)max_t(u32, fm.p.min_pkts, 2) && fm.ops && fm.model) {
		CNT(INFER);
		ret = fm.ops->infer(fm.model, fm.model_len, f->ring->rec, n, &cls, &conf, feats);
		if (ret)
			CNT(INFER_ERR);
	}
	f->t_infer_end = ktime_get_ns();
	if (ret) {
		/* too short, no model, or the model failed: default class */
		CNT(DEFAULT_CLASS);
		apply_class(f, FLOWML_CLS_NONE, 0, FLOWML_SRC_DEFAULT);
		return;
	}
	hist_add(fm.h_infer, ns_to_us32(f->t_infer_start, f->t_infer_end));
	f->k_cls = cls;
	f->k_conf = conf;

	/*
	 * The kernel model reads the first packets of a connection. A capture that
	 * started later (flow older than flowml, or a recapture) is not that: ask userspace.
	 */
	mid = f->n_recap || inf.pkts[0] + inf.pkts[1] > (u64)n + 8;
	if (mid)
		CNT(MIDFLOW);
	if (!mid && conf >= fm.p.conf_thresh) {
		/* userspace keeps looking at the counters later: it needs the packets once */
		if (send_fallback(f, NULL, 0, FLOWML_EV_RING) == -ENOBUFS)
			CNT(EVENT_DROP);
		apply_class(f, cls, conf, FLOWML_SRC_KERNEL);
		return;
	}
	if (atomic_read(&fm.pending_user) >= (int)fm.p.max_pending_user) {
		CNT(FALLBACK_OVERFLOW);
		apply_class(f, cls, conf, FLOWML_SRC_KERNEL_LOW);
		return;
	}
	/* enter WAIT_USER before sending so a fast answer finds the right state */
	spin_lock_bh(&f->lock);
	if (f->dead) {
		spin_unlock_bh(&f->lock);
		return;
	}
	f->t_user_req = ktime_get_ns();
	f->deadline = jiffies + msecs_to_jiffies(fm.p.user_timeout_ms);
	atomic_inc(&fm.pending_user);
	set_state(f, FLOWML_ST_WAIT_USER);
	spin_unlock_bh(&f->lock);

	ret = send_fallback(f, feats, fm.desc.n_feat, FLOWML_EV_FALLBACK_REQ);
	if (!ret) {
		CNT(FALLBACK_REQ);
		return;
	}
	spin_lock_bh(&f->lock);
	if (f->dead || f->state != FLOWML_ST_WAIT_USER) {
		spin_unlock_bh(&f->lock);
		return;
	}
	atomic_dec(&fm.pending_user);
	set_state(f, FLOWML_ST_INFER);
	f->t_user_req = 0;
	spin_unlock_bh(&f->lock);
	CNT(FALLBACK_NOLISTENER);
	apply_class(f, cls, conf, FLOWML_SRC_KERNEL_LOW);
}

static void infer_work_fn(struct work_struct *w)
{
	struct llist_node *n = llist_reverse_order(llist_del_all(&fm.infer_q));
	struct flowml_flow *f, *tmp;

	llist_for_each_entry_safe(f, tmp, n, infer_node) {
		down_read(&fm.model_sem);
		infer_one(f);
		up_read(&fm.model_sem);
		flow_put(f);
		cond_resched();
	}
}

/* ---- fast work: timeouts of the transient states ---------------------------------------- */

enum { ACT_NONE, ACT_PERMIT, ACT_USER_TIMEOUT };

static void fast_work_fn(struct work_struct *w)
{
	struct { struct flowml_flow *f; int act; } batch[64];
	struct flowml_flow *f, *tmp;
	unsigned long now;
	int nb, i;
	bool more;

again:
	nb = 0;
	more = false;
	now = jiffies;
	spin_lock_bh(&fm.trans_lock);
	list_for_each_entry_safe(f, tmp, &fm.trans, trans_node) {
		int act = ACT_NONE;

		if (nb == ARRAY_SIZE(batch)) {
			more = true;
			break;
		}
		spin_lock(&f->lock);
		switch (f->state) {
		case FLOWML_ST_CAPTURE:
		case FLOWML_ST_RECAPTURE:
			/* capture_timeout_ms 0: no time limit, wait for the full n packets */
			if (fm.p.capture_timeout_ms && time_after_eq(now, f->deadline)) {
				CNT(CAPTURE_TIMEOUT);
				ring_close(f);
			}
			break;
		case FLOWML_ST_WAIT_USER:
			if (time_after_eq(now, f->deadline)) {
				atomic_dec(&fm.pending_user);
				set_state(f, FLOWML_ST_INFER);	/* claimed: a late SET_CLASS is stale now */
				act = ACT_USER_TIMEOUT;
			}
			break;
		case FLOWML_ST_SET_PRIO:
			if (f->seen_dir == 3 || time_after_eq(now, f->deadline)) {
				if (f->seen_dir != 3)
					CNT(SETPRIO_TIMEOUT);
				go_offloaded_locked(f);
				act = ACT_PERMIT;
			}
			break;
		case FLOWML_ST_OFFLOADED:
			/*
			 * A PCC callback that read the old state may have left ECM's
			 * instance denied after our permit: say it again, then leave.
			 */
			if (f->repermit) {
				f->repermit--;
				act = ACT_PERMIT;
			} else {
				list_del(&f->trans_node);
				f->on_trans = 0;
			}
			break;
		}
		if (act != ACT_NONE) {
			refcount_inc(&f->ref);
			batch[nb].f = f;
			batch[nb++].act = act;
		}
		spin_unlock(&f->lock);
	}
	more |= !list_empty(&fm.trans);
	spin_unlock_bh(&fm.trans_lock);

	for (i = 0; i < nb; i++) {
		f = batch[i].f;
		if (batch[i].act == ACT_PERMIT) {
			pcc_call(f, PCC_PERMIT);
		} else {
			CNT(FALLBACK_TIMEOUT);
			down_read(&fm.model_sem);
			apply_class(f, f->k_cls, f->k_conf, FLOWML_SRC_TIMEOUT);
			up_read(&fm.model_sem);
		}
		flow_put(f);
	}
	if (nb == ARRAY_SIZE(batch)) {
		cond_resched();
		goto again;
	}
	if (more && !fm.exiting)
		queue_delayed_work(fm.wq, &fm.fast_work, FAST_TICK);
}

/* ---- sync work: conntrack acct history, drift, garbage collection ---------------------- */

static void sync_work_fn(struct work_struct *w)
{
	struct flowml_flow *batch[64], *f;
	struct rhashtable_iter it;
	unsigned long now = jiffies;
	int nb = 0, ngc = 0, i;

	down_read(&fm.model_sem);
	rhashtable_walk_enter(&fm.by_ct, &it);
	rhashtable_walk_start(&it);
	while ((f = rhashtable_walk_next(&it)) != NULL) {
		const struct nf_conn_acct *acct;
		struct flowml_sync *s;
		bool drift = false;
		int d;

		if (IS_ERR(f))
			continue;		/* -EAGAIN: table resized, keep walking */
		if (!f->confirmed) {
			/* only its first packet was seen: no destroy event is guaranteed */
			if (time_after(now, f->last_seen + GC_IDLE) && nb < ARRAY_SIZE(batch) &&
			    refcount_inc_not_zero(&f->ref)) {
				batch[nb++] = f;
				ngc++;
			}
			continue;
		}
		if (READ_ONCE(f->state) != FLOWML_ST_OFFLOADED)
			continue;
		spin_lock_bh(&f->lock);
		if (f->dead || f->state != FLOWML_ST_OFFLOADED || !(acct = nf_conn_acct_find(f->ct))) {
			spin_unlock_bh(&f->lock);
			continue;
		}
		f->hist_head = (f->hist_head + 1) % FLOWML_HIST_K;
		s = &f->hist[f->hist_head];
		for (d = 0; d < 2; d++) {
			int cd = d == 0 ? f->up_dir : !f->up_dir;
			u64 b = atomic64_read(&acct->counter[cd].bytes);
			u64 p = atomic64_read(&acct->counter[cd].packets);

			s->bytes[d] = min_t(u64, b - f->acct_last[d][0], U32_MAX);
			s->pkts[d] = min_t(u64, p - f->acct_last[d][1], U32_MAX);
			f->acct_last[d][0] = b;
			f->acct_last[d][1] = p;
		}
		if (f->hist_filled < FLOWML_HIST_K)
			f->hist_filled++;
		if (fm.ops && fm.mode == 1)
			drift = fm.ops->drift(&fm.p, f->hist, f->hist_head, f->hist_filled,
					      &f->drift_run, &f->drift_score);
		if (drift) {
			f->drift_run = 0;
			if (nb < ARRAY_SIZE(batch) && refcount_inc_not_zero(&f->ref))
				batch[nb++] = f;
			else
				drift = false;
		}
		spin_unlock_bh(&f->lock);
		if (drift)
			CNT(DRIFT);
	}
	rhashtable_walk_stop(&it);
	rhashtable_walk_exit(&it);
	up_read(&fm.model_sem);

	for (i = 0; i < nb; i++) {
		f = batch[i];
		if (!f->confirmed) {
			CNT(GC);
			flow_destroy(f, false);
		} else {
			send_event(f, FLOWML_EV_DRIFT, GFP_KERNEL);
			start_recapture(f, false);
		}
		flow_put(f);
	}
	if (!fm.exiting)
		queue_delayed_work(fm.wq, &fm.sync_work, msecs_to_jiffies(max(fm.p.sync_period_ms, 100u)));
}

/* ---- policy registration ----------------------------------------------------------------- */

static void update_mode(void)
{
	u32 n = 0, mode = fm.p.enable;

	if (mode == 1) {
		if (fm.ops && fm.model) {
			n = fm.p.n_pkts ? fm.p.n_pkts : fm.desc.n_pkts;
			n = clamp_t(u32, n, 2, FLOWML_MAX_PKTS);
		} else {
			mode = 0;	/* nothing to run: every new flow bypasses */
		}
	}
	WRITE_ONCE(fm.n_cap, n);
	WRITE_ONCE(fm.mode, mode);
}

int flowml_policy_register(const struct flowml_policy_ops *ops)
{
	int ret = 0;

	down_write(&fm.model_sem);
	if (fm.ops)
		ret = -EBUSY;
	else
		fm.ops = ops;
	update_mode();
	up_write(&fm.model_sem);
	if (!ret)
		pr_info("policy registered\n");
	return ret;
}
EXPORT_SYMBOL_GPL(flowml_policy_register);

void flowml_policy_unregister(const struct flowml_policy_ops *ops)
{
	down_write(&fm.model_sem);
	if (fm.ops == ops) {
		fm.ops = NULL;
		/* the blob was validated by the policy that is leaving */
		vfree(fm.model);
		fm.model = NULL;
		fm.model_len = 0;
		memset(&fm.desc, 0, sizeof(fm.desc));
	}
	update_mode();
	up_write(&fm.model_sem);
	pr_info("policy unregistered: new flows bypass\n");
}
EXPORT_SYMBOL_GPL(flowml_policy_unregister);

/* ---- generic netlink ------------------------------------------------------------------------ */

static const struct nla_policy flowml_nl_policy[FLOWML_A_MAX + 1] = {
	[FLOWML_A_PARAMS]	= NLA_POLICY_EXACT_LEN(sizeof(struct flowml_params)),
	[FLOWML_A_CT_ID]	= { .type = NLA_U32 },
	[FLOWML_A_FID]		= { .type = NLA_U32 },
	[FLOWML_A_SEQ]		= { .type = NLA_U16 },
	[FLOWML_A_CLS]		= { .type = NLA_U8 },
	[FLOWML_A_CONF]		= { .type = NLA_U8 },
	[FLOWML_A_MODEL_TOTAL]	= { .type = NLA_U32 },
	[FLOWML_A_MODEL_OFF]	= { .type = NLA_U32 },
	[FLOWML_A_MODEL_CHUNK]	= { .type = NLA_BINARY },
	[FLOWML_A_STATE]	= { .type = NLA_U8 },
	[FLOWML_A_KEY]		= NLA_POLICY_EXACT_LEN(FLOWML_KEY_LEN),
};

static void fill_stats(struct flowml_stats *s)
{
	int i, cpu;

	memset(s, 0, sizeof(*s));
	for_each_possible_cpu(cpu)
		for (i = 0; i < FLOWML_CNT_MAX; i++)
			s->cnt[i] += per_cpu_ptr(fm.cnt, cpu)[i];
	s->flows = atomic_read(&fm.flows);
	for (i = 0; i < FLOWML_ST_MAX; i++)
		s->by_state[i] = atomic_read(&fm.by_state[i]);
	for (i = 0; i <= FLOWML_MAX_CLASSES; i++)
		s->by_class[i] = atomic_read(&fm.by_class[i]);
	for (i = 0; i < FLOWML_SRC_MAX; i++)
		s->by_src[i] = atomic_read(&fm.by_src[i]);
	s->pending_user = atomic_read(&fm.pending_user);
	s->recap_now = atomic_read(&fm.recap_now);
	for (i = 0; i < FLOWML_LOG2_BUCKETS; i++) {
		s->h_infer[i] = atomic_read(&fm.h_infer[i]);
		s->h_queue[i] = atomic_read(&fm.h_queue[i]);
		s->h_user[i] = atomic_read(&fm.h_user[i]);
		s->h_capture[i] = atomic_read(&fm.h_capture[i]);
		s->h_total[i] = atomic_read(&fm.h_total[i]);
	}
	down_read(&fm.model_sem);
	s->policy_loaded = !!fm.ops;
	s->model_loaded = !!fm.model;
	s->model_ver = fm.desc.model_ver;
	s->model_type = fm.desc.type;
	s->n_class = fm.desc.n_class;
	s->n_feat = fm.desc.n_feat;
	s->model_n_pkts = fm.desc.n_pkts;
	s->model_len = fm.model_len;
	memcpy(s->cls, fm.desc.cls, sizeof(s->cls));
	up_read(&fm.model_sem);
	s->params = fm.p;
}

static int nl_get_stats(struct sk_buff *skb, struct genl_info *info)
{
	struct sk_buff *msg = genlmsg_new(nla_total_size(sizeof(struct flowml_stats)), GFP_KERNEL);
	struct nlattr *a;
	void *hdr;

	if (!msg)
		return -ENOMEM;
	hdr = genlmsg_put_reply(msg, info, &flowml_family, 0, FLOWML_CMD_GET_STATS);
	a = nla_reserve(msg, FLOWML_A_STATS, sizeof(struct flowml_stats));
	if (!hdr || !a) {
		nlmsg_free(msg);
		return -EMSGSIZE;
	}
	fill_stats(nla_data(a));
	genlmsg_end(msg, hdr);
	return genlmsg_reply(msg, info);
}

/* slow path: find one flow by flowml id or conntrack id; returns it referenced */
static struct flowml_flow *find_by_id(u32 fid, u32 ct_id)
{
	struct rhashtable_iter it;
	struct flowml_flow *f, *ret = NULL;

	rhashtable_walk_enter(&fm.by_ct, &it);
	rhashtable_walk_start(&it);
	while ((f = rhashtable_walk_next(&it)) != NULL) {
		if (IS_ERR(f))
			continue;
		if ((fid && f->fid == fid) || (ct_id && f->ct_id == ct_id)) {
			if (refcount_inc_not_zero(&f->ref))
				ret = f;
			break;
		}
	}
	rhashtable_walk_stop(&it);
	rhashtable_walk_exit(&it);
	return ret;
}

static int nl_get_flow(struct sk_buff *skb, struct genl_info *info)
{
	u32 fid = info->attrs[FLOWML_A_FID] ? nla_get_u32(info->attrs[FLOWML_A_FID]) : 0;
	u32 ct_id = info->attrs[FLOWML_A_CT_ID] ? nla_get_u32(info->attrs[FLOWML_A_CT_ID]) : 0;
	struct flowml_flow *f;
	struct sk_buff *msg;
	struct nlattr *a;
	void *hdr;

	if (!fid && !ct_id)
		return -EINVAL;
	f = find_by_id(fid, ct_id);
	if (!f)
		return -ENOENT;
	msg = genlmsg_new(nla_total_size(sizeof(struct flowml_flow_info)), GFP_KERNEL);
	if (!msg) {
		flow_put(f);
		return -ENOMEM;
	}
	hdr = genlmsg_put_reply(msg, info, &flowml_family, 0, FLOWML_CMD_GET_FLOWS);
	a = nla_reserve(msg, FLOWML_A_FLOW, sizeof(struct flowml_flow_info));
	spin_lock_bh(&f->lock);
	fill_info(f, nla_data(a));
	spin_unlock_bh(&f->lock);
	flow_put(f);
	genlmsg_end(msg, hdr);
	return genlmsg_reply(msg, info);
}

static int nl_dump_start(struct netlink_callback *cb)
{
	struct rhashtable_iter *it = kmalloc(sizeof(*it), GFP_KERNEL);

	if (!it)
		return -ENOMEM;
	rhashtable_walk_enter(&fm.by_ct, it);
	cb->args[0] = (long)it;
	return 0;
}

static int nl_dump_done(struct netlink_callback *cb)
{
	struct rhashtable_iter *it = (void *)cb->args[0];

	if (it) {
		rhashtable_walk_exit(it);
		kfree(it);
	}
	return 0;
}

static int nl_dump_flows(struct sk_buff *skb, struct netlink_callback *cb)
{
	const int need = NLMSG_HDRLEN + GENL_HDRLEN + nla_total_size(sizeof(struct flowml_flow_info));
	struct rhashtable_iter *it = (void *)cb->args[0];
	struct flowml_flow *f;
	struct nlattr *a;
	void *hdr;

	rhashtable_walk_start(it);
	/* check the room first: an entry taken from the walker cannot be put back */
	while (skb_tailroom(skb) >= need && (f = rhashtable_walk_next(it)) != NULL) {
		if (IS_ERR(f))
			continue;
		hdr = genlmsg_put(skb, NETLINK_CB(cb->skb).portid, cb->nlh->nlmsg_seq,
				  &flowml_family, NLM_F_MULTI, FLOWML_CMD_GET_FLOWS);
		a = nla_reserve(skb, FLOWML_A_FLOW, sizeof(struct flowml_flow_info));
		spin_lock_bh(&f->lock);
		fill_info(f, nla_data(a));
		spin_unlock_bh(&f->lock);
		genlmsg_end(skb, hdr);
	}
	rhashtable_walk_stop(it);
	return skb->len;
}

static int nl_set_class(struct sk_buff *skb, struct genl_info *info)
{
	struct flowml_flow *f;
	struct flowml_tkey k;
	u32 fid;
	u16 seq;
	u8 cls, conf;
	bool ok = false, relabel = false, same = false;

	if (!info->attrs[FLOWML_A_KEY] || !info->attrs[FLOWML_A_FID] || !info->attrs[FLOWML_A_SEQ] ||
	    !info->attrs[FLOWML_A_CLS])
		return -EINVAL;
	memcpy(&k, nla_data(info->attrs[FLOWML_A_KEY]), sizeof(k));
	fid = nla_get_u32(info->attrs[FLOWML_A_FID]);
	seq = nla_get_u16(info->attrs[FLOWML_A_SEQ]);
	cls = nla_get_u8(info->attrs[FLOWML_A_CLS]);
	conf = info->attrs[FLOWML_A_CONF] ? nla_get_u8(info->attrs[FLOWML_A_CONF]) : 255;

	rcu_read_lock();
	f = rhashtable_lookup(&fm.by_tk, &k, tk_params);
	if (f && !refcount_inc_not_zero(&f->ref))
		f = NULL;
	rcu_read_unlock();
	if (!f) {
		CNT(STALE_REPLY);
		return -ENOENT;
	}
	down_read(&fm.model_sem);
	spin_lock_bh(&f->lock);
	if (!f->dead && f->fid == fid && f->seq == seq && f->state == FLOWML_ST_WAIT_USER &&
	    cls < fm.desc.n_class) {
		ok = true;
		f->t_user_rsp = ktime_get_ns();
		atomic_dec(&fm.pending_user);
		set_state(f, FLOWML_ST_INFER);		/* claimed */
	} else if (!f->dead && f->fid == fid && f->seq == seq && f->state == FLOWML_ST_OFFLOADED &&
		   cls < fm.desc.n_class) {
		/* later answer, from the counters: no packets are brought back, only the priority may change */
		if (f->cls == cls) {
			set_class(f, cls, conf, FLOWML_SRC_USER);
			same = true;
		} else {
			relabel = true;
			f->relabel = 1;
			set_state(f, FLOWML_ST_INFER);	/* claimed */
		}
	}
	spin_unlock_bh(&f->lock);
	if (relabel) {
		CNT(RELABEL);
		apply_class(f, cls, conf, FLOWML_SRC_USER);
		trans_add(f);		/* SET_PRIO needs fast_work to end it */
		ok = true;
	} else if (same) {
		ok = true;
	} else if (ok) {
		CNT(FALLBACK_OK);
		hist_add(fm.h_user, ns_to_us32(f->t_user_req, f->t_user_rsp));
		apply_class(f, cls, conf, FLOWML_SRC_USER);
	} else {
		CNT(STALE_REPLY);
	}
	up_read(&fm.model_sem);
	flow_put(f);
	return ok ? 0 : -ESTALE;
}

static void drop_model_locked(void)
{
	vfree(fm.model);
	fm.model = NULL;
	fm.model_len = 0;
	memset(&fm.desc, 0, sizeof(fm.desc));
	update_mode();
}

static int nl_load_model(struct sk_buff *skb, struct genl_info *info)
{
	struct flowml_model_desc desc;
	u32 total, off, len;
	int ret;

	if (!info->attrs[FLOWML_A_MODEL_TOTAL] || !info->attrs[FLOWML_A_MODEL_OFF] ||
	    !info->attrs[FLOWML_A_MODEL_CHUNK])
		return -EINVAL;
	total = nla_get_u32(info->attrs[FLOWML_A_MODEL_TOTAL]);
	off = nla_get_u32(info->attrs[FLOWML_A_MODEL_OFF]);
	len = nla_len(info->attrs[FLOWML_A_MODEL_CHUNK]);
	if (!total || total > FLOWML_BLOB_MAX || !len)
		return -EINVAL;

	if (off == 0) {
		vfree(fm.upload);
		fm.upload = vmalloc(total);
		if (!fm.upload)
			return -ENOMEM;
		fm.upload_total = total;
		fm.upload_got = 0;
	}
	if (!fm.upload || total != fm.upload_total || off != fm.upload_got || off + len > total) {
		vfree(fm.upload);
		fm.upload = NULL;
		return -EINVAL;		/* chunks must arrive in order */
	}
	memcpy(fm.upload + off, nla_data(info->attrs[FLOWML_A_MODEL_CHUNK]), len);
	fm.upload_got += len;
	if (fm.upload_got < total)
		return 0;

	down_write(&fm.model_sem);
	if (!fm.ops) {
		ret = -ENODEV;			/* nobody to validate it */
	} else {
		ret = fm.ops->validate(fm.upload, total, &desc);
		if (!ret) {
			vfree(fm.model);	/* the inference worker holds model_sem for reading */
			fm.model = fm.upload;
			fm.model_len = total;
			fm.desc = desc;
			fm.upload = NULL;
			update_mode();
			CNT(MODEL_LOAD);
		}
	}
	up_write(&fm.model_sem);
	if (ret) {
		vfree(fm.upload);
		fm.upload = NULL;
	} else {
		pr_info("model v%u loaded: %u bytes, n_pkts %u, %u classes, %u features\n",
			desc.model_ver, total, desc.n_pkts, desc.n_class, desc.n_feat);
	}
	return ret;
}

static int nl_unload_model(struct sk_buff *skb, struct genl_info *info)
{
	down_write(&fm.model_sem);
	drop_model_locked();
	up_write(&fm.model_sem);
	return 0;
}

static int nl_set_param(struct sk_buff *skb, struct genl_info *info)
{
	struct flowml_params p;

	if (!info->attrs[FLOWML_A_PARAMS])
		return -EINVAL;
	memcpy(&p, nla_data(info->attrs[FLOWML_A_PARAMS]), sizeof(p));
	if (p.n_pkts > FLOWML_MAX_PKTS || p.conf_thresh > 256 || p.enable > 2 ||
	    !p.sync_period_ms)
		return -EINVAL;
	down_write(&fm.model_sem);
	fm.p = p;
	update_mode();
	up_write(&fm.model_sem);
	return 0;
}

static int nl_mon(struct sk_buff *skb, struct genl_info *info)
{
	WRITE_ONCE(fm.p.mon_events, info->genlhdr->cmd == FLOWML_CMD_MON_ON);
	return 0;
}

static int nl_reclassify(struct sk_buff *skb, struct genl_info *info)
{
	u32 fid = info->attrs[FLOWML_A_FID] ? nla_get_u32(info->attrs[FLOWML_A_FID]) : 0;
	u32 ct_id = info->attrs[FLOWML_A_CT_ID] ? nla_get_u32(info->attrs[FLOWML_A_CT_ID]) : 0;
	struct flowml_flow *batch[64], *f;
	struct rhashtable_iter it;
	int nb, i, done = 0;
	bool more;

	if (fid || ct_id) {
		f = find_by_id(fid, ct_id);
		if (!f)
			return -ENOENT;
		done = start_recapture(f, true);
		flow_put(f);
		return done ? 0 : -EBUSY;
	}
	/* all offloaded flows, as far as max_recap_concurrent allows */
	rhashtable_walk_enter(&fm.by_ct, &it);
	do {
		nb = 0;
		more = false;
		rhashtable_walk_start(&it);
		while ((f = rhashtable_walk_next(&it)) != NULL) {
			if (IS_ERR(f))
				continue;
			if (READ_ONCE(f->state) != FLOWML_ST_OFFLOADED || !refcount_inc_not_zero(&f->ref))
				continue;
			batch[nb++] = f;
			if (nb == ARRAY_SIZE(batch)) {
				more = true;
				break;
			}
		}
		rhashtable_walk_stop(&it);
		for (i = 0; i < nb; i++) {
			done += start_recapture(batch[i], true);
			flow_put(batch[i]);
		}
	} while (more && atomic_read(&fm.recap_now) < (int)fm.p.max_recap_concurrent);
	rhashtable_walk_exit(&it);
	pr_info("reclassify: %d flows sent back to capture\n", done);
	return 0;
}

static const struct genl_ops flowml_ops[] = {
	{ .cmd = FLOWML_CMD_GET_FLOWS, .doit = nl_get_flow, .start = nl_dump_start, .dumpit = nl_dump_flows,
	  .done = nl_dump_done },
	{ .cmd = FLOWML_CMD_GET_STATS, .doit = nl_get_stats },
	{ .cmd = FLOWML_CMD_SET_CLASS, .doit = nl_set_class, .flags = GENL_ADMIN_PERM },
	{ .cmd = FLOWML_CMD_LOAD_MODEL, .doit = nl_load_model, .flags = GENL_ADMIN_PERM },
	{ .cmd = FLOWML_CMD_UNLOAD_MODEL, .doit = nl_unload_model, .flags = GENL_ADMIN_PERM },
	{ .cmd = FLOWML_CMD_SET_PARAM, .doit = nl_set_param, .flags = GENL_ADMIN_PERM },
	{ .cmd = FLOWML_CMD_MON_ON, .doit = nl_mon, .flags = GENL_ADMIN_PERM },
	{ .cmd = FLOWML_CMD_MON_OFF, .doit = nl_mon, .flags = GENL_ADMIN_PERM },
	{ .cmd = FLOWML_CMD_RECLASSIFY, .doit = nl_reclassify, .flags = GENL_ADMIN_PERM },
};

/*
 * The board's kernel has an 18-byte struct genl_multicast_group (name, flags and one more
 * byte, cap_sys_admin); the build tree's is 17 bytes. With the tree's type the second group
 * was registered as "onitor". Lay the array out the way the running kernel reads it.
 */
struct flowml_mcgrp {
	char name[GENL_NAMSIZ];
	u8 flags;
	u8 cap_sys_admin;
};

static const struct flowml_mcgrp flowml_groups[] = {
	[GRP_FALLBACK] = { .name = FLOWML_GRP_FALLBACK, .flags = GENL_UNS_ADMIN_PERM },
	[GRP_MONITOR] = { .name = FLOWML_GRP_MONITOR },
};

static struct genl_family flowml_family __ro_after_init = {
	.name = FLOWML_GENL_NAME,
	.version = FLOWML_GENL_VERSION,
	.maxattr = FLOWML_A_MAX,
	.policy = flowml_nl_policy,
	.module = THIS_MODULE,
	.ops = flowml_ops,
	.n_ops = ARRAY_SIZE(flowml_ops),
	.resv_start_op = __FLOWML_CMD_MAX,
	.mcgrps = (const struct genl_multicast_group *)flowml_groups,
	.n_mcgrps = ARRAY_SIZE(flowml_groups),
};

/* ---- debugfs ----------------------------------------------------------------------------------- */

static const char * const state_names[] = FLOWML_STATE_NAMES;
static const char * const src_names[] = FLOWML_SRC_NAMES;
static const char * const cnt_names[] = FLOWML_CNT_NAMES;

static int dbg_flows_show(struct seq_file *m, void *v)
{
	struct rhashtable_iter it;
	struct flowml_flow_info i;
	struct flowml_flow *f;

	seq_puts(m, "fid ct_id proto orig_src orig_dst state cls conf src prio_up prio_down seq n_cap n_recap cap_us queue_us infer_us user_us total_us bytes_up bytes_down\n");
	rhashtable_walk_enter(&fm.by_ct, &it);
	rhashtable_walk_start(&it);
	while ((f = rhashtable_walk_next(&it)) != NULL) {
		if (IS_ERR(f))
			continue;
		spin_lock_bh(&f->lock);
		fill_info(f, &i);
		spin_unlock_bh(&f->lock);
		if (i.l3 == 4)
			seq_printf(m, "%u %u %u %pI4:%u %pI4:%u", i.fid, i.ct_id, i.proto, i.o_src,
				   ntohs(i.o_sport), i.o_dst, ntohs(i.o_dport));
		else
			seq_printf(m, "%u %u %u [%pI6c]:%u [%pI6c]:%u", i.fid, i.ct_id, i.proto, i.o_src,
				   ntohs(i.o_sport), i.o_dst, ntohs(i.o_dport));
		seq_printf(m, " %s %d %u %s %#x %#x %u %u %u %u %u %u %u %u %llu %llu\n",
			   state_names[i.state], i.cls == FLOWML_CLS_NONE ? -1 : i.cls, i.conf, src_names[i.src],
			   i.prio_up, i.prio_down, i.seq, i.n_cap, i.n_recap, i.cap_us, i.queue_us, i.infer_us,
			   i.user_us, i.total_us, i.bytes[0], i.bytes[1]);
	}
	rhashtable_walk_stop(&it);
	rhashtable_walk_exit(&it);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(dbg_flows);

static void dbg_hist(struct seq_file *m, const char *name, const u32 *h)
{
	int i;

	seq_printf(m, "hist_%s_us:", name);
	for (i = 0; i < FLOWML_LOG2_BUCKETS; i++)
		if (h[i])
			seq_printf(m, " 2^%d=%u", i, h[i]);
	seq_putc(m, '\n');
}

static int dbg_stats_show(struct seq_file *m, void *v)
{
	struct flowml_stats *s = kvmalloc(sizeof(*s), GFP_KERNEL);
	int i;

	if (!s)
		return -ENOMEM;
	fill_stats(s);
	seq_printf(m, "flows %u\nmode %u n_cap %u pcc_registered %d\n", s->flows, fm.mode, fm.n_cap, fm.pcc_registered);
	seq_printf(m, "policy %u model %u ver %u n_pkts %u classes %u features %u bytes %u\n", s->policy_loaded,
		   s->model_loaded, s->model_ver, s->model_n_pkts, s->n_class, s->n_feat, s->model_len);
	for (i = 0; i < FLOWML_ST_MAX; i++)
		seq_printf(m, "state_%s %u\n", state_names[i], s->by_state[i]);
	for (i = 0; i < s->n_class; i++)
		seq_printf(m, "class_%s %u prio_up %#x prio_down %#x\n", s->cls[i].name, s->by_class[i],
			   s->cls[i].prio_up, s->cls[i].prio_down);
	seq_printf(m, "class_none %u\n", s->by_class[FLOWML_MAX_CLASSES]);
	for (i = 0; i < FLOWML_SRC_MAX; i++)
		seq_printf(m, "src_%s %u\n", src_names[i], s->by_src[i]);
	seq_printf(m, "pending_user %u\nrecap_now %u\n", s->pending_user, s->recap_now);
	for (i = 0; i < FLOWML_CNT_MAX; i++)
		seq_printf(m, "%s %llu\n", cnt_names[i], s->cnt[i]);
	dbg_hist(m, "capture", s->h_capture);
	dbg_hist(m, "queue", s->h_queue);
	dbg_hist(m, "infer", s->h_infer);
	dbg_hist(m, "user", s->h_user);
	dbg_hist(m, "total", s->h_total);
	kvfree(s);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(dbg_stats);

/* ---- module life cycle ------------------------------------------------------------------------- */

static void flush_all_flows(void)
{
	struct flowml_flow *batch[64], *f;
	struct rhashtable_iter it;
	int nb, i;

	do {
		nb = 0;
		rhashtable_walk_enter(&fm.by_ct, &it);
		rhashtable_walk_start(&it);
		while (nb < ARRAY_SIZE(batch) && (f = rhashtable_walk_next(&it)) != NULL)
			if (!IS_ERR(f) && refcount_inc_not_zero(&f->ref))
				batch[nb++] = f;
		rhashtable_walk_stop(&it);
		rhashtable_walk_exit(&it);
		for (i = 0; i < nb; i++) {
			flow_destroy(batch[i], false);
			flow_put(batch[i]);
		}
	} while (nb);
}

static const struct flowml_params default_params = {
	.n_pkts = 0,
	.min_pkts = 32,		/* = model n_pkts: classify only full captures */
	.capture_timeout_ms = 0,	/* no limit: a flow stays on the CPU until n packets */
	.conf_thresh = 204,		/* 80 %: below -> ask the fallback */
	.user_timeout_ms = 100,
	.max_pending_user = 256,
	.setprio_timeout_ms = 200,
	.sync_period_ms = 1000,
	.drift_ratio_x16 = 48,
	.drift_len = 3,
	.min_rate_bps = 2000,
	.min_recap_gap_ms = 10000,
	.max_recap_concurrent = 64,
	.bypass_ports = { 53 },
	.enable = 1,
	.mon_events = 0,
	.default_prio_up = 0x10040,	/* unclassified: best effort (1:40) */
	.default_prio_down = 0x10040,
	.accept_thresh = 204,		/* 80 %: neither model that sure -> Background */
};

static int __init flowml_init(void)
{
	int ret;

	fm.p = default_params;
	init_rwsem(&fm.model_sem);
	spin_lock_init(&fm.trans_lock);
	INIT_LIST_HEAD(&fm.trans);
	init_llist_head(&fm.infer_q);
	INIT_WORK(&fm.infer_work, infer_work_fn);
	INIT_DELAYED_WORK(&fm.fast_work, fast_work_fn);
	INIT_DELAYED_WORK(&fm.sync_work, sync_work_fn);
	update_mode();

	/*
	 * Nothing here may read fields of struct net beyond genl_sock: the build
	 * tree is not the exact source of the board's kernel and the layout of
	 * the per-netns sections differs (checked with kmod/probe). Entries are
	 * released by IPCT_DESTROY, so net.netfilter.nf_conntrack_events must be 1.
	 */
	fm.cnt = __alloc_percpu(sizeof(u64) * FLOWML_CNT_MAX, __alignof__(u64));
	if (!fm.cnt)
		return -ENOMEM;
	fm.cache = kmem_cache_create("flowml_flow", sizeof(struct flowml_flow), 0, 0, NULL);
	ret = -ENOMEM;
	if (!fm.cache)
		goto err_cnt;
	fm.wq = alloc_ordered_workqueue("flowml", 0);
	if (!fm.wq)
		goto err_cache;
	ret = rhashtable_init(&fm.by_ct, &ct_params);
	if (ret)
		goto err_wq;
	ret = rhashtable_init(&fm.by_tk, &tk_params);
	if (ret)
		goto err_ht1;
	ret = genl_register_family(&flowml_family);
	if (ret)
		goto err_ht2;
	ret = nf_conntrack_register_notifier(&init_net, &flowml_ct_nb);
	if (ret)
		goto err_genl;
	ret = nf_register_net_hooks(&init_net, flowml_hooks, ARRAY_SIZE(flowml_hooks));
	if (ret)
		goto err_nb;

	fm.dbg = debugfs_create_dir("flowml", NULL);
	debugfs_create_file("flows", 0400, fm.dbg, NULL, &dbg_flows_fops);
	debugfs_create_file("stats", 0400, fm.dbg, NULL, &dbg_stats_fops);

	/*
	 * PCC last: from here ECM asks us about every connection. Registration
	 * fails when another registrant (ecm_pcc_test) holds the single slot.
	 */
	ret = ecm_classifier_pcc_register(&pcc_reg);
	if (ret) {
		pr_err("ECM PCC slot is taken (%d): unload the other registrant first\n", ret);
		goto err_hooks;
	}
	fm.pcc_registered = true;
	queue_delayed_work(fm.wq, &fm.sync_work, msecs_to_jiffies(fm.p.sync_period_ms));
	pr_info("loaded: flow entry %zu bytes\n", sizeof(struct flowml_flow));
	return 0;

err_hooks:
	debugfs_remove_recursive(fm.dbg);
	nf_unregister_net_hooks(&init_net, flowml_hooks, ARRAY_SIZE(flowml_hooks));
err_nb:
	nf_conntrack_unregister_notifier(&init_net, &flowml_ct_nb);
	synchronize_rcu();
	flush_all_flows();
err_genl:
	genl_unregister_family(&flowml_family);
err_ht2:
	rhashtable_destroy(&fm.by_tk);
err_ht1:
	rhashtable_destroy(&fm.by_ct);
err_wq:
	destroy_workqueue(fm.wq);
err_cache:
	rcu_barrier();
	kmem_cache_destroy(fm.cache);
err_cnt:
	free_percpu(fm.cnt);
	return ret;
}

static void __exit flowml_exit(void)
{
	int i;

	/*
	 * 1. PCC first: ECM stops asking, defuncts every connection and lets them
	 *    all accelerate again without us (denied flows included).
	 */
	fm.exiting = true;
	if (fm.pcc_registered) {
		fm.pcc_registered = false;
		ecm_classifier_pcc_unregister_begin(&pcc_reg);
		atomic_dec(&pcc_reg.ref_count);			/* our own initial reference */
		for (i = 0; i < 500 && atomic_read(&pcc_reg.ref_count) > 0; i++)
			msleep(10);				/* callbacks still running */
		if (atomic_read(&pcc_reg.ref_count) > 0)
			pr_err("PCC registrant still referenced (%d)\n", atomic_read(&pcc_reg.ref_count));
	}
	/* 2. no new packets, no new destroy events */
	nf_unregister_net_hooks(&init_net, flowml_hooks, ARRAY_SIZE(flowml_hooks));
	nf_conntrack_unregister_notifier(&init_net, &flowml_ct_nb);
	synchronize_rcu();
	/* 3. no more deferred work */
	genl_unregister_family(&flowml_family);
	cancel_delayed_work_sync(&fm.fast_work);
	cancel_delayed_work_sync(&fm.sync_work);
	cancel_work_sync(&fm.infer_work);
	debugfs_remove_recursive(fm.dbg);
	{
		struct llist_node *n = llist_del_all(&fm.infer_q);
		struct flowml_flow *f, *tmp;

		llist_for_each_entry_safe(f, tmp, n, infer_node)
			flow_put(f);
	}
	destroy_workqueue(fm.wq);
	/* 4. entries */
	flush_all_flows();
	rcu_barrier();
	rhashtable_destroy(&fm.by_tk);
	rhashtable_destroy(&fm.by_ct);
	kmem_cache_destroy(fm.cache);
	vfree(fm.model);
	vfree(fm.upload);
	free_percpu(fm.cnt);
	pr_info("unloaded\n");
}

module_init(flowml_init);
module_exit(flowml_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("flowml core: per-flow capture, in-kernel inference, QoS class and offload control");

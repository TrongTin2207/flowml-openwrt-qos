// SPDX-License-Identifier: GPL-2.0
/*
 * flowml_probe: check that the structure layouts this build tree assumes
 * (sk_buff, nf_conn, conntrack acct extension) match the running kernel.
 * The build tree is not the exact source of the board's kernel, so every
 * pointer that comes out of a layout-dependent field is read with
 * copy_from_kernel_nofault() and compared with the packet itself.
 * Prints one line per packet for the first `count` forwarded packets.
 */
#define pr_fmt(fmt) "flowml_probe: " fmt
#include <linux/module.h>
#include <linux/ip.h>
#include <linux/netdevice.h>
#include <linux/netfilter.h>
#include <linux/netfilter_ipv4.h>
#include <linux/uaccess.h>
#include <net/netfilter/nf_conntrack.h>
#include <net/netfilter/nf_conntrack_acct.h>

static int count = 40;
module_param(count, int, 0644);
static atomic_t left, ok_all, bad;

#define RD(dst, src) copy_from_kernel_nofault(&(dst), (src), sizeof(dst))

static unsigned int probe_hook(void *priv, struct sk_buff *skb, const struct nf_hook_state *st)
{
	struct iphdr iph;
	struct nf_conntrack_tuple o, r;
	struct nf_conn *ct;
	enum ip_conntrack_info ctinfo;
	unsigned long status = 0;
	struct nf_ct_ext *ext = NULL;
	u8 off = 0;
	u64 pk[2] = { 0, 0 }, by[2] = { 0, 0 };
	char name[IFNAMSIZ] = "?";
	struct net_device *dev;
	int good = 1, dir;

	if (atomic_dec_if_positive(&left) < 0)
		return NF_ACCEPT;
	/* sk_buff: head + network_header must point at an IPv4 header whose length is skb->len */
	if (RD(iph, skb->head + skb->network_header)) { pr_info("iph unreadable\n"); goto bad; }
	if (iph.version != 4 || ntohs(iph.tot_len) != skb->len) good = 0;
	if (skb->data != skb->head + skb->network_header) good = 0;
	/* skb_iif: must name a real device (the input side) */
	rcu_read_lock();
	dev = skb->skb_iif ? dev_get_by_index_rcu(&init_net, skb->skb_iif) : NULL;
	if (dev && !copy_from_kernel_nofault(name, dev, IFNAMSIZ - 1)) name[IFNAMSIZ - 1] = 0;
	rcu_read_unlock();
	/* _nfct -> nf_conn: the tuple must be this packet's addresses in one direction */
	ct = nf_ct_get(skb, &ctinfo);
	if (!ct) { pr_info("no ct: len %u iif %d(%s) prio %#x tos %#x ok=%d\n", skb->len, skb->skb_iif, name, skb->priority, iph.tos, good); return NF_ACCEPT; }
	dir = CTINFO2DIR(ctinfo);
	if (RD(o, &ct->tuplehash[IP_CT_DIR_ORIGINAL].tuple) || RD(r, &ct->tuplehash[IP_CT_DIR_REPLY].tuple) || RD(status, &ct->status)) {
		pr_info("ct %px unreadable\n", ct); goto bad;
	}
	/* at POST_ROUTING after NAT: saddr/daddr equal the *other* direction's dst/src */
	if (dir == IP_CT_DIR_ORIGINAL) { if (iph.saddr != r.dst.u3.ip || iph.daddr != r.src.u3.ip) good = 0; }
	else { if (iph.saddr != o.dst.u3.ip || iph.daddr != o.src.u3.ip) good = 0; }
	if (o.dst.protonum != iph.protocol) good = 0;
	/* acct extension */
	if (!RD(ext, &ct->ext) && ext && !RD(off, &ext->offset[NF_CT_EXT_ACCT]) && off) {
		struct nf_conn_acct *a = (void *)ext + off;

		RD(pk[0], &a->counter[0].packets); RD(by[0], &a->counter[0].bytes);
		RD(pk[1], &a->counter[1].packets); RD(by[1], &a->counter[1].bytes);
	}
	pr_info("%s len %u iif %d(%s) prio %#x tos %#x mark %#x | ct %s %pI4:%u>%pI4:%u reply %pI4:%u>%pI4:%u proto %u status %#lx confirmed %d | acct off %u orig %llu/%llu reply %llu/%llu\n",
		good ? "OK " : "BAD", skb->len, skb->skb_iif, name, skb->priority, iph.tos, skb->mark,
		dir ? "REPLY" : "ORIG", &o.src.u3.ip, ntohs(o.src.u.all), &o.dst.u3.ip, ntohs(o.dst.u.all),
		&r.src.u3.ip, ntohs(r.src.u.all), &r.dst.u3.ip, ntohs(r.dst.u.all), o.dst.protonum, status,
		!!(status & IPS_CONFIRMED), off, pk[0], by[0], pk[1], by[1]);
	if (good) { atomic_inc(&ok_all); return NF_ACCEPT; }
bad:
	atomic_inc(&bad);
	return NF_ACCEPT;
}

static const struct nf_hook_ops probe_ops = {
	.hook = probe_hook, .pf = NFPROTO_IPV4, .hooknum = NF_INET_POST_ROUTING, .priority = NF_IP_PRI_NAT_SRC,
};

static int __init probe_init(void)
{
	atomic_set(&left, count);
	pr_info("offsets assumed: skb len %zu priority %zu skb_iif %zu _nfct %zu head %zu network_header %zu | nf_conn tuplehash %zu status %zu ext %zu size %zu\n",
		offsetof(struct sk_buff, len), offsetof(struct sk_buff, priority), offsetof(struct sk_buff, skb_iif),
		offsetof(struct sk_buff, _nfct), offsetof(struct sk_buff, head), offsetof(struct sk_buff, network_header),
		offsetof(struct nf_conn, tuplehash), offsetof(struct nf_conn, status), offsetof(struct nf_conn, ext), sizeof(struct nf_conn));
	return nf_register_net_hook(&init_net, &probe_ops);
}

static void __exit probe_exit(void)
{
	nf_unregister_net_hook(&init_net, &probe_ops);
	pr_info("done: %d ok, %d bad\n", atomic_read(&ok_all), atomic_read(&bad));
}
module_init(probe_init);
module_exit(probe_exit);
MODULE_LICENSE("GPL");

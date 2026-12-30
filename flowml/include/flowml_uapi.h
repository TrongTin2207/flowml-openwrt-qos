/* SPDX-License-Identifier: GPL-2.0 */
/*
 * flowml: per-flow ML classification in the kernel.
 * Definitions shared by flowml_core.ko, flowml_policy.ko and userspace.
 */
#ifndef FLOWML_UAPI_H
#define FLOWML_UAPI_H

#include <linux/types.h>

#define FLOWML_GENL_NAME	"flowml"
#define FLOWML_GENL_VERSION	1
#define FLOWML_GRP_FALLBACK	"fallback"
#define FLOWML_GRP_MONITOR	"monitor"

/* ---- capture ring record: dir:1 | size:11 | iat_us:20 ------------------ */
#define FLOWML_MAX_PKTS		100
#define FLOWML_REC_SIZE_MAX	0x7ffu
#define FLOWML_REC_IAT_MAX	0xfffffu
#define FLOWML_REC(dir, size, iat) \
	((((__u32)(dir) & 1u) << 31) | (((__u32)(size) & 0x7ffu) << 20) | ((__u32)(iat) & 0xfffffu))
#define FLOWML_REC_DIR(r)	((r) >> 31)			/* 1 = up (device -> remote) */
#define FLOWML_REC_SIZE(r)	(((r) >> 20) & 0x7ffu)		/* L3 length, bytes */
#define FLOWML_REC_IAT(r)	((r) & 0xfffffu)		/* us since previous packet of the flow */

/* ---- flow state ---------------------------------------------------------- */
enum flowml_state {
	FLOWML_ST_NEW,
	FLOWML_ST_CAPTURE,
	FLOWML_ST_INFER,	/* ring closed, waiting for / running kernel inference */
	FLOWML_ST_WAIT_USER,
	FLOWML_ST_SET_PRIO,
	FLOWML_ST_OFFLOADED,
	FLOWML_ST_RECAPTURE,
	FLOWML_ST_MAX
};
#define FLOWML_STATE_NAMES \
	{ "NEW", "CAPTURE", "INFER", "WAIT_USER", "SET_PRIO", "OFFLOADED", "RECAPTURE" }

/* who decided the class */
enum flowml_src {
	FLOWML_SRC_NONE,	/* not classified yet */
	FLOWML_SRC_KERNEL,	/* kernel model, confident */
	FLOWML_SRC_USER,	/* userspace fallback answered */
	FLOWML_SRC_TIMEOUT,	/* fallback asked, no answer in time: kernel result used */
	FLOWML_SRC_DEFAULT,	/* too few packets: default class */
	FLOWML_SRC_KERNEL_LOW,	/* low confidence, fallback not available: kernel result used */
	FLOWML_SRC_MAX
};
#define FLOWML_SRC_NAMES { "none", "kernel", "user", "timeout", "default", "kernel_low" }

#define FLOWML_CLS_NONE		0xff
#define FLOWML_MAX_CLASSES	16
#define FLOWML_MAX_FEATURES	64
#define FLOWML_KEY_LEN		40
#define FLOWML_HIST_K		8	/* sync windows kept per flow */
#define FLOWML_LOG2_BUCKETS	32

/* ---- tunables (SET_PARAM / GET_STATS) ------------------------------------ */
struct flowml_params {
	__u32 n_pkts;			/* packets to capture; 0 = take it from the model */
	__u32 min_pkts;			/* below this no inference: default class */
	__u32 capture_timeout_ms;	/* 0 = no limit */
	__u32 conf_thresh;		/* 0..255; below -> fallback; 256 = always ask userspace */
	__u32 user_timeout_ms;
	__u32 max_pending_user;
	__u32 setprio_timeout_ms;
	__u32 sync_period_ms;
	__u32 drift_ratio_x16;		/* ratio * 16 (48 = 3x) */
	__u32 drift_len;		/* consecutive windows over the ratio */
	__u32 min_rate_bps;		/* windows slower than this (bytes/s) are not judged */
	__u32 min_recap_gap_ms;
	__u32 max_recap_concurrent;
	__u32 default_prio_up;		/* skb->priority before a result exists; 0 = leave untouched */
	__u32 default_prio_down;
	__u32 infer_on_destroy;		/* classify short flows at destroy time (monitor only) */
	__u32 bypass_ports[8];		/* dst ports never managed (host order); 0 = unused slot */
	__u32 enable;			/* 0 = bypass every new flow, 1 = manage, 2 = track only (no capture, no deny) */
	__u32 mon_events;		/* monitor multicast events on/off */
	__u32 accept_thresh;		/* 0..255; a final answer below this -> Background (0 = off) */
	__u32 rsv[3];
};

/* ---- per-flow record (GET / GET_FLOWS / events) -------------------------- */
struct flowml_sync {
	__u32 bytes[2];			/* [0] = up, [1] = down, delta in the window */
	__u32 pkts[2];
};

struct flowml_flow_info {
	__u32 ct_id;			/* nf_ct_get_id() */
	__u32 fid;			/* flowml's own id, monotonic */
	__u8  l3;			/* 4 or 6 */
	__u8  proto;
	__u8  state;
	__u8  cls;
	__u8  conf;
	__u8  src;
	__u8  k_cls;			/* kernel model result, kept when userspace overrides */
	__u8  k_conf;
	__u8  up_is_orig;		/* 1: conntrack ORIGINAL direction is "up" */
	__u8  drift_run;
	__u16 seq;			/* capture sequence */
	__u16 model_ver;
	__u16 n_recap;
	__u16 n_cap;			/* packets in the last capture */
	__u16 rsv0;
	__u32 prio_up, prio_down;
	/* conntrack tuples, network byte order; v4 in the first 4 bytes */
	__u8  o_src[16], o_dst[16], r_src[16], r_dst[16];
	__be16 o_sport, o_dport, r_sport, r_dport;
	/* durations in us */
	__u32 age_ms;			/* since the entry was created */
	__u32 cap_us;			/* capture start -> ring closed */
	__u32 queue_us;			/* ring closed -> inference start */
	__u32 infer_us;			/* inference run time */
	__u32 user_us;			/* fallback request -> answer (0 if none) */
	__u32 total_us;			/* capture start -> permit */
	__u32 since_recap_ms;
	__u32 drift_score_x16;		/* last ratio seen by the drift function */
	__u64 bytes[2], pkts[2];	/* conntrack acct, [0] = up */
	struct flowml_sync hist[FLOWML_HIST_K];
	__u8  hist_head;
	__u8  rsv1[7];
};

/* ---- global statistics ---------------------------------------------------- */
enum flowml_cnt {
	FLOWML_CNT_FLOWS_CREATED,
	FLOWML_CNT_FLOWS_DESTROYED,
	FLOWML_CNT_ALLOC_FAIL,
	FLOWML_CNT_BYPASS,
	FLOWML_CNT_PKTS_SEEN,		/* packets of managed flows through the hook */
	FLOWML_CNT_PKTS_CAPTURED,
	FLOWML_CNT_CAPTURE_DONE,
	FLOWML_CNT_CAPTURE_TIMEOUT,
	FLOWML_CNT_INFER,
	FLOWML_CNT_INFER_ERR,
	FLOWML_CNT_DEFAULT_CLASS,
	FLOWML_CNT_FALLBACK_REQ,
	FLOWML_CNT_FALLBACK_OK,
	FLOWML_CNT_FALLBACK_TIMEOUT,
	FLOWML_CNT_FALLBACK_NOLISTENER,
	FLOWML_CNT_FALLBACK_OVERFLOW,
	FLOWML_CNT_STALE_REPLY,
	FLOWML_CNT_PERMIT,
	FLOWML_CNT_SETPRIO_TIMEOUT,
	FLOWML_CNT_DRIFT,
	FLOWML_CNT_RECAPTURE,
	FLOWML_CNT_RECAP_LIMITED,
	FLOWML_CNT_PCC_CB,
	FLOWML_CNT_PCC_CB_DENY,
	FLOWML_CNT_STALE_ENTRY,
	FLOWML_CNT_GC,
	FLOWML_CNT_MODEL_LOAD,
	FLOWML_CNT_EVENT_DROP,
	FLOWML_CNT_BELOW_ACCEPT,	/* final answer under accept_thresh -> Background */
	FLOWML_CNT_RELABEL,		/* class changed while offloaded (SET_CLASS from the counters) */
	FLOWML_CNT_MIDFLOW,		/* capture did not start at the first packet: kernel model not trusted */
	FLOWML_CNT_MAX
};
#define FLOWML_CNT_NAMES { \
	"flows_created", "flows_destroyed", "alloc_fail", "bypass", "pkts_seen", "pkts_captured", \
	"capture_done", "capture_timeout", "infer", "infer_err", "default_class", "fallback_req", \
	"fallback_ok", "fallback_timeout", "fallback_nolistener", "fallback_overflow", "stale_reply", \
	"permit", "setprio_timeout", "drift", "recapture", "recap_limited", "pcc_cb", "pcc_cb_deny", \
	"stale_entry", "gc", "model_load", "event_drop", "below_accept", "relabel", "midflow" }

struct flowml_class_info {
	char  name[12];
	__u32 prio_up;
	__u32 prio_down;
};

struct flowml_stats {
	__u64 cnt[FLOWML_CNT_MAX];
	__u32 flows;				/* entries now */
	__u32 by_state[FLOWML_ST_MAX];
	__u32 by_class[FLOWML_MAX_CLASSES + 1];	/* [FLOWML_MAX_CLASSES] = unclassified */
	__u32 by_src[FLOWML_SRC_MAX];
	__u32 pending_user;
	__u32 recap_now;
	/* log2 histograms of us: bucket b counts values in [2^b, 2^(b+1)) (bucket 0 also holds 0) */
	__u32 h_infer[FLOWML_LOG2_BUCKETS];
	__u32 h_queue[FLOWML_LOG2_BUCKETS];
	__u32 h_user[FLOWML_LOG2_BUCKETS];
	__u32 h_capture[FLOWML_LOG2_BUCKETS];
	__u32 h_total[FLOWML_LOG2_BUCKETS];
	/* model in use */
	__u32 model_loaded;
	__u16 model_ver;
	__u8  model_type;
	__u8  n_class;
	__u16 n_feat;
	__u16 model_n_pkts;
	__u32 model_len;
	__u32 policy_loaded;
	struct flowml_class_info cls[FLOWML_MAX_CLASSES];
	struct flowml_params params;
};

/* ---- model blob (little endian) ------------------------------------------- */
#define FLOWML_BLOB_MAGIC	0x4c4d4c46u	/* "FLML" */
#define FLOWML_BLOB_VERSION	1
#define FLOWML_BLOB_MAX		(16u << 20)

enum flowml_model_type {
	FLOWML_MODEL_TREES = 1,		/* RF / GBT with per-leaf class distribution */
};

/* feature = {op, quantity, direction filter, argument} */
enum flowml_feat_op {
	FLOWML_OP_MIN, FLOWML_OP_MAX, FLOWML_OP_MEAN, FLOWML_OP_STD,
	FLOWML_OP_PCTL,		/* arg = percentile 0..100, numpy linear interpolation */
	FLOWML_OP_SKEW,		/* scipy skew, bias=True; 0 for near-constant input */
	FLOWML_OP_KURT,		/* scipy excess kurtosis, bias=True */
	FLOWML_OP_COUNT,	/* number of values */
	FLOWML_OP_SUM,
	FLOWML_OP_RAW,		/* arg = index, 0 if absent */
	FLOWML_OP_UP_RATIO,	/* packets up / packets (qty, dir ignored) */
	FLOWML_OP_UP_BYTES_RATIO, /* bytes up / bytes; 0.5 when no bytes */
	FLOWML_OP_RATE,		/* packets / duration, packets per second; 0 when duration is 0 */
	FLOWML_OP_OFF32,	/* arg = index 0..32: request/response structure and timing (flowml_off32.h) */
	FLOWML_OP_MAX_
};
enum flowml_feat_qty {
	FLOWML_Q_SIZE,		/* record size + hdr.size_off, bytes */
	FLOWML_Q_IAT,		/* us; the first packet of the window has no IAT and is skipped */
};
enum flowml_feat_dir { FLOWML_D_BOTH, FLOWML_D_UP, FLOWML_D_DOWN };

struct flowml_feat {
	__u8 op, qty, dir, arg;
};

/*
 * All feature values are signed 64-bit fixed point with FLOWML_FP fractional
 * bits, in bytes / microseconds / packets-per-second / pure ratio. The
 * exporter scales the thresholds accordingly (e.g. seconds -> us).
 */
#define FLOWML_FP	32

struct flowml_node {
	__s64 thr;		/* go left (node + 1) when feature <= thr */
	__u32 right;		/* inner: index of the right child; leaf: index of the leaf row */
	__u8  feat;		/* 0xff = leaf */
	__u8  pad[3];
};
#define FLOWML_NODE_LEAF	0xff

struct flowml_blob_hdr {
	__u32 magic;
	__u16 version;
	__u8  type;		/* enum flowml_model_type */
	__u8  n_class;
	__u16 n_feat;
	__u16 n_pkts;		/* window the model was trained on */
	__u16 model_ver;	/* free-form, shown to userspace */
	__s16 size_off;		/* added to the L3 length (14 = Ethernet frame length) */
	__u32 n_trees;
	__u32 n_nodes;
	__u32 n_leaves;
	__u32 total_len;	/* whole blob */
	__u32 rsv[4];
	/*
	 * struct flowml_feat       feat[n_feat];
	 * struct flowml_class_info cls[n_class];
	 * __u32                    root[n_trees];
	 * struct flowml_node       node[n_nodes];
	 * __u8                     leaf[n_leaves][n_class];   votes 0..255
	 * (each section starts 8-byte aligned)
	 */
};

#define FLOWML_ALIGN8(x)	(((x) + 7u) & ~7u)

/* ---- generic netlink -------------------------------------------------------- */
enum flowml_cmd {
	FLOWML_CMD_UNSPEC,
	FLOWML_CMD_GET_FLOWS,	/* dump: all flows; do: A_CT_ID or A_FID */
	FLOWML_CMD_GET_STATS,
	FLOWML_CMD_SET_CLASS,	/* A_KEY, A_FID, A_SEQ, A_CLS, A_CONF */
	FLOWML_CMD_LOAD_MODEL,	/* A_MODEL_TOTAL, A_MODEL_OFF, A_MODEL_CHUNK; applied when off + len == total */
	FLOWML_CMD_SET_PARAM,	/* A_PARAMS (whole struct) */
	FLOWML_CMD_MON_ON,
	FLOWML_CMD_MON_OFF,
	FLOWML_CMD_RECLASSIFY,	/* A_FID / A_CT_ID, or none = all */
	/* events */
	FLOWML_EV_FALLBACK_REQ,	/* A_FLOW, A_KEY, A_SEQ, A_RING, A_FEATS, A_DEADLINE_MS */
	FLOWML_EV_CLASSIFIED,	/* A_FLOW */
	FLOWML_EV_DRIFT,	/* A_FLOW */
	FLOWML_EV_DESTROY,	/* A_FLOW */
	FLOWML_CMD_UNLOAD_MODEL,
	FLOWML_EV_RING,		/* A_FLOW, A_KEY, A_FID, A_SEQ, A_RING: the kernel classified it alone; packets for the later looks */
	__FLOWML_CMD_MAX
};
#define FLOWML_CMD_MAX (__FLOWML_CMD_MAX - 1)

enum flowml_attr {
	FLOWML_A_UNSPEC,
	FLOWML_A_FLOW,		/* struct flowml_flow_info */
	FLOWML_A_STATS,		/* struct flowml_stats */
	FLOWML_A_PARAMS,	/* struct flowml_params */
	FLOWML_A_CT_ID,		/* u32 */
	FLOWML_A_FID,		/* u32 */
	FLOWML_A_SEQ,		/* u16 */
	FLOWML_A_CLS,		/* u8 */
	FLOWML_A_CONF,		/* u8 */
	FLOWML_A_RING,		/* u32[n] capture records */
	FLOWML_A_FEATS,		/* s64[n_feat] fixed point */
	FLOWML_A_DEADLINE_MS,	/* u32 */
	FLOWML_A_MODEL_TOTAL,	/* u32 */
	FLOWML_A_MODEL_OFF,	/* u32 */
	FLOWML_A_MODEL_CHUNK,	/* binary */
	FLOWML_A_STATE,		/* u8, dump filter */
	FLOWML_A_KEY,		/* opaque flow key from FALLBACK_REQ, echoed in SET_CLASS */
	__FLOWML_A_MAX
};
#define FLOWML_A_MAX (__FLOWML_A_MAX - 1)

#endif

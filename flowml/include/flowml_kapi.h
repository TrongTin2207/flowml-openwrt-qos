/* SPDX-License-Identifier: GPL-2.0 */
/* Interface between flowml_core.ko and a policy module (flowml_policy.ko). */
#ifndef FLOWML_KAPI_H
#define FLOWML_KAPI_H

#include <linux/module.h>
#include "flowml_uapi.h"

struct flowml_model_desc {
	u16 n_pkts, model_ver, n_feat;
	u8  n_class, type;
	struct flowml_class_info cls[FLOWML_MAX_CLASSES];
};

struct flowml_policy_ops {
	/* check a model blob before it is swapped in, describe it */
	int (*validate)(const void *blob, size_t len, struct flowml_model_desc *d);
	/* classify one capture; process context; feats (may be NULL) gets n_feat values */
	int (*infer)(const void *blob, size_t len, const u32 *ring, int n, u8 *cls, u8 *conf, s64 *feats);
	/* 1 = recapture this offloaded flow; atomic context */
	int (*drift)(const struct flowml_params *p, const struct flowml_sync *hist,
		     u8 head, u8 filled, u8 *run, u32 *score_x16);
	struct module *owner;
};

int flowml_policy_register(const struct flowml_policy_ops *ops);
void flowml_policy_unregister(const struct flowml_policy_ops *ops);

#endif

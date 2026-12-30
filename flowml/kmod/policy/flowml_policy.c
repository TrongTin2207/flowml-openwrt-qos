// SPDX-License-Identifier: GPL-2.0
/*
 * flowml_policy: feature extraction, model inference and the drift decision.
 * Pure functions only (include/flowml_eval.h); all state lives in flowml_core.
 * Replace this module to change features / model types / drift logic without
 * losing per-flow state.
 */
#include <linux/module.h>
#include <linux/mutex.h>
#include "flowml_kapi.h"
#include "flowml_eval.h"

static DEFINE_MUTEX(scratch_lock);
static struct flowml_scratch scratch;

static int pol_validate(const void *blob, size_t len, struct flowml_model_desc *d)
{
	struct flowml_model m;
	int ret = flowml_blob_validate(blob, len);

	if (ret)
		return ret;
	flowml_model_map(blob, len, &m);
	d->n_pkts = m.h->n_pkts;
	d->model_ver = m.h->model_ver;
	d->n_feat = m.h->n_feat;
	d->n_class = m.h->n_class;
	d->type = m.h->type;
	memset(d->cls, 0, sizeof(d->cls));
	memcpy(d->cls, m.cls, m.h->n_class * sizeof(d->cls[0]));
	return 0;
}

static int pol_infer(const void *blob, size_t len, const u32 *ring, int n, u8 *cls, u8 *conf, s64 *feats)
{
	struct flowml_model m;
	s64 f[FLOWML_MAX_FEATURES];
	int ret = flowml_model_map(blob, len, &m);

	if (ret)
		return ret;
	if (n < 2 || n > FLOWML_MAX_PKTS)
		return -EINVAL;
	mutex_lock(&scratch_lock);
	flowml_features(&m, &scratch, ring, n, f);
	mutex_unlock(&scratch_lock);
	flowml_predict(&m, f, cls, conf);
	if (feats)
		memcpy(feats, f, m.h->n_feat * sizeof(s64));
	return 0;
}

static int pol_drift(const struct flowml_params *p, const struct flowml_sync *hist,
		     u8 head, u8 filled, u8 *run, u32 *score_x16)
{
	return flowml_drift(p, hist, head, filled, run, score_x16);
}

static const struct flowml_policy_ops pol_ops = {
	.validate = pol_validate,
	.infer = pol_infer,
	.drift = pol_drift,
	.owner = THIS_MODULE,
};

static int __init pol_init(void)
{
	return flowml_policy_register(&pol_ops);
}

static void __exit pol_exit(void)
{
	flowml_policy_unregister(&pol_ops);
}

module_init(pol_init);
module_exit(pol_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("flowml policy: features, tree-ensemble inference, drift");

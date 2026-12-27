// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2016, The Linux Foundation. All rights reserved.
 * Adapted for Linux 6.1 qcom_rproc SSR notifiers.
 */

#include <linux/module.h>
#include <linux/slab.h>
#include <linux/remoteproc/qcom_rproc.h>
#include <soc/qcom/subsystem_notif.h>
#include "audio_ssr.h"

struct audio_ssr_entry {
	void *qcom_handle;
	struct notifier_block *client_nb;
	struct notifier_block rproc_nb;
};

static const char *const audio_ssr_domains[] = {
	"lpass",
	"mpss"
};

static int audio_ssr_rproc_cb(struct notifier_block *nb,
			      unsigned long event, void *data)
{
	struct audio_ssr_entry *entry =
		container_of(nb, struct audio_ssr_entry, rproc_nb);
	unsigned long subsys_evt;

	switch (event) {
	case QCOM_SSR_BEFORE_SHUTDOWN:
		subsys_evt = SUBSYS_BEFORE_SHUTDOWN;
		break;
	case QCOM_SSR_AFTER_SHUTDOWN:
		subsys_evt = SUBSYS_AFTER_SHUTDOWN;
		break;
	case QCOM_SSR_BEFORE_POWERUP:
		subsys_evt = SUBSYS_BEFORE_POWERUP;
		break;
	case QCOM_SSR_AFTER_POWERUP:
		subsys_evt = SUBSYS_AFTER_POWERUP;
		break;
	default:
		return NOTIFY_OK;
	}

	if (entry->client_nb && entry->client_nb->notifier_call)
		return entry->client_nb->notifier_call(entry->client_nb,
						       subsys_evt, data);
	return NOTIFY_OK;
}

void *audio_ssr_register(int domain_id, struct notifier_block *nb)
{
	struct audio_ssr_entry *entry;

	if ((domain_id < 0) || (domain_id >= AUDIO_SSR_DOMAIN_MAX) || !nb) {
		pr_err("%s: Invalid service ID %d\n", __func__, domain_id);
		return ERR_PTR(-EINVAL);
	}

	entry = kzalloc(sizeof(*entry), GFP_KERNEL);
	if (!entry)
		return ERR_PTR(-ENOMEM);

	entry->client_nb = nb;
	entry->rproc_nb.notifier_call = audio_ssr_rproc_cb;
	entry->qcom_handle = qcom_register_ssr_notifier(
		audio_ssr_domains[domain_id], &entry->rproc_nb);
	if (IS_ERR_OR_NULL(entry->qcom_handle)) {
		void *err = entry->qcom_handle ? entry->qcom_handle : ERR_PTR(-ENODEV);
		pr_warn("%s: qcom_register_ssr_notifier(%s) returned %ld\n",
			__func__, audio_ssr_domains[domain_id], PTR_ERR(err));
		kfree(entry);
		return err;
	}

	return entry;
}
EXPORT_SYMBOL(audio_ssr_register);

int audio_ssr_deregister(void *handle, struct notifier_block *nb)
{
	struct audio_ssr_entry *entry = handle;
	int ret = 0;

	if (!entry || IS_ERR(entry))
		return -EINVAL;

	if (!IS_ERR_OR_NULL(entry->qcom_handle))
		ret = qcom_unregister_ssr_notifier(entry->qcom_handle,
						   &entry->rproc_nb);
	kfree(entry);
	return ret;
}
EXPORT_SYMBOL(audio_ssr_deregister);

/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _COMPAT_SOC_QCOM_SUBSYSTEM_NOTIF_H_
#define _COMPAT_SOC_QCOM_SUBSYSTEM_NOTIF_H_

#include <linux/notifier.h>

enum subsys_notif_type {
	SUBSYS_BEFORE_SHUTDOWN,
	SUBSYS_AFTER_SHUTDOWN,
	SUBSYS_BEFORE_POWERUP,
	SUBSYS_AFTER_POWERUP,
	SUBSYS_RAMDUMP_NOTIFICATION,
	SUBSYS_POWERUP_FAILURE,
	SUBSYS_PROXY_VOTE,
	SUBSYS_PROXY_UNVOTE,
	SUBSYS_SOC_RESET,
	SUBSYS_NOTIF_TYPE_COUNT
};

void *subsys_notif_register_notifier(const char *subsys_name,
				     struct notifier_block *nb);
int subsys_notif_unregister_notifier(void *subsys_handle,
				     struct notifier_block *nb);

#endif

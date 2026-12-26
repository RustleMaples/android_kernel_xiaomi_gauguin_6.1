// SPDX-License-Identifier: GPL-2.0
/*
 * Kprofiles - In-kernel performance/power profile manager for gauguin (SM7225)
 * Modes: 0=Disabled, 1=Battery, 2=Balanced (default), 3=Performance
 */
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/kprofiles.h>

static bool auto_kprofiles = true;
module_param(auto_kprofiles, bool, 0664);

static unsigned int kp_mode = 2;
module_param(kp_mode, uint, 0664);

unsigned int active_mode(void)
{
	if (kp_mode > 3)
		return 2;
	return kp_mode;
}
EXPORT_SYMBOL(active_mode);

static int __init kprofiles_init(void)
{
	pr_info("kprofiles: initialized (mode=%u, auto=%d)\n", kp_mode, auto_kprofiles);
	return 0;
}
late_initcall(kprofiles_init);
MODULE_LICENSE("GPL");

// SPDX-License-Identifier: GPL-2.0
#include <linux/export.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/utsname.h>
#include "internal.h"

#ifdef CONFIG_DRM_LAGOON
u64 j17_disp[12];
EXPORT_SYMBOL_GPL(j17_disp);
#endif

static int version_proc_show(struct seq_file *m, void *v)
{
	seq_printf(m, linux_proc_banner,
		utsname()->sysname,
		utsname()->release,
		utsname()->version);
#ifdef CONFIG_DRM_LAGOON
	seq_printf(m, "J17 play=%llu vb=%llu ur=%llu bl=%llu dsi_tx=%llu dsi_cmd=%llu dsi_dis=%llu cp_seen=0x%llx cp_en=0x%llx ipc=%llu fmt=0x%llx dim=%llu\n",
		READ_ONCE(j17_disp[0]), READ_ONCE(j17_disp[1]), READ_ONCE(j17_disp[2]),
		READ_ONCE(j17_disp[3]), READ_ONCE(j17_disp[4]), READ_ONCE(j17_disp[5]),
		READ_ONCE(j17_disp[6]), READ_ONCE(j17_disp[7]), READ_ONCE(j17_disp[8]),
		READ_ONCE(j17_disp[9]), READ_ONCE(j17_disp[10]), READ_ONCE(j17_disp[11]));
#endif
	return 0;
}

static int __init proc_version_init(void)
{
	struct proc_dir_entry *pde;

	pde = proc_create_single("version", 0, NULL, version_proc_show);
	pde_make_permanent(pde);
	return 0;
}
fs_initcall(proc_version_init);

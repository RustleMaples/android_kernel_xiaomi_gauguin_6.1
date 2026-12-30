/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _LINUX_MI_MTMR_H
#define _LINUX_MI_MTMR_H

#include <linux/types.h>
#include <linux/gfp.h>

struct mem_cgroup;
struct task_struct;

#ifdef CONFIG_MI_MTMR
bool mi_mtmr_kshrinkslabd_try_async(gfp_t gfp_mask, int nid,
				    struct mem_cgroup *memcg, int priority);
bool mi_mtmr_is_protected_task(struct task_struct *p);
void mi_mtmr_record_direct_reclaim(u64 duration_ns, unsigned long nr_reclaimed);
void mi_mtmr_record_kswapd(u64 duration_ns, unsigned long nr_reclaimed);
unsigned long mi_mtmr_proactive_reclaim(unsigned long nr_pages);
#else
static inline bool mi_mtmr_kshrinkslabd_try_async(gfp_t gfp_mask, int nid,
						  struct mem_cgroup *memcg,
						  int priority)
{
	return false;
}
static inline bool mi_mtmr_is_protected_task(struct task_struct *p)
{
	return false;
}
static inline void mi_mtmr_record_direct_reclaim(u64 duration_ns,
						 unsigned long nr_reclaimed) {}
static inline void mi_mtmr_record_kswapd(u64 duration_ns,
					 unsigned long nr_reclaimed) {}
static inline unsigned long mi_mtmr_proactive_reclaim(unsigned long nr_pages)
{
	return 0;
}
#endif

#endif /* _LINUX_MI_MTMR_H */

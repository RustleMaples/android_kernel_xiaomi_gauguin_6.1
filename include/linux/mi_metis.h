/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _LINUX_MI_METIS_H
#define _LINUX_MI_METIS_H

#include <linux/types.h>
#include <linux/atomic.h>
#include <linux/bitops.h>
#include <linux/jiffies.h>
#include <linux/sched.h>
#include <linux/string.h>

#define METIS_VIP_PERSIST_BIT	0
#define METIS_VIP_STATIC_BIT	1
#define METIS_VIP_BOOST_BIT	2
#define METIS_VIP_BIG_BIT	3
#define METIS_VIP_BINDER_BIT	4
#define METIS_VIP_LIT_BIT	5
#define METIS_VIP_LOCK_BIT	6

#define METIS_VIP_UCLAMP_MIN	307
#define METIS_BIG_UCLAMP_MIN	512

#ifdef CONFIG_MI_METIS
extern void cpu_boost_kick(unsigned int duration_ms);
extern void cpu_boost_kick_high(unsigned int duration_ms);
extern void mi_metis_mark_pid_vip(pid_t pid, int bit, bool enable,
				  unsigned int duration_ms);
extern int mi_metis_uid_cluster_pref(uid_t uid);
#else
static inline void cpu_boost_kick(unsigned int duration_ms) {}
static inline void cpu_boost_kick_high(unsigned int duration_ms) {}
static inline void mi_metis_mark_pid_vip(pid_t pid, int bit, bool enable,
					 unsigned int duration_ms) {}
static inline int mi_metis_uid_cluster_pref(uid_t uid) { return 0; }
#endif

#ifdef CONFIG_MI_METIS
extern atomic_t metis_vip_link_enabled;
extern atomic_t metis_vip_async_binder_enabled;
extern atomic_t metis_protect_cs_enabled;
extern atomic_t metis_force_select_rq_enabled;
extern atomic_t metis_wakeup_preempt_enabled;
extern atomic64_t metis_stat_binder_link;
extern atomic64_t metis_stat_preempt_hit;
extern atomic64_t metis_stat_big_place;
extern atomic64_t metis_stat_lock_inherit;

static inline bool mi_metis_task_is_lit(struct task_struct *p)
{
	if (unlikely(!p))
		return false;
	return (READ_ONCE(p->metis_vip_flags) & BIT(METIS_VIP_LIT_BIT)) != 0;
}

static inline int mi_metis_task_level(struct task_struct *p)
{
	unsigned long flags;
	u64 exp;

	if (unlikely(!p))
		return 0;

	flags = READ_ONCE(p->metis_vip_flags);
	if (likely(!flags)) {
		/* Auto-UX VIP for ColorOS/Android critical render & UI threads */
		if (p->mm) {
			const char *c = p->comm;
			if ((c[0] == 'R' && (!strcmp(c, "RenderThread") || !strcmp(c, "RenderEngine"))) ||
			    (c[0] == 's' && !strcmp(c, "surfaceflinger")) ||
			    (c[0] == 'a' && (!strcmp(c, "android.anim") || !strcmp(c, "android.ui"))))
				return 1;
		}
		return 0;
	}

	if (flags & BIT(METIS_VIP_LIT_BIT))
		return 0;

	if (flags & (BIT(METIS_VIP_BOOST_BIT) | BIT(METIS_VIP_BIG_BIT))) {
		exp = READ_ONCE(p->metis_boost_expire);
		if (exp && time_after64(get_jiffies_64(), exp)) {
			clear_bit(METIS_VIP_BOOST_BIT, &p->metis_vip_flags);
			clear_bit(METIS_VIP_BIG_BIT, &p->metis_vip_flags);
			flags &= ~(BIT(METIS_VIP_BOOST_BIT) | BIT(METIS_VIP_BIG_BIT));
		}
	}

	if (flags & BIT(METIS_VIP_LOCK_BIT)) {
		exp = READ_ONCE(p->metis_lock_expire);
		if (exp && time_after64(get_jiffies_64(), exp)) {
			clear_bit(METIS_VIP_LOCK_BIT, &p->metis_vip_flags);
			flags &= ~BIT(METIS_VIP_LOCK_BIT);
		}
	}

	if (flags & BIT(METIS_VIP_BIG_BIT))
		return 2;

	if (flags & BIT(METIS_VIP_BOOST_BIT))
		return 2;

	if (flags & (BIT(METIS_VIP_PERSIST_BIT) |
		     BIT(METIS_VIP_STATIC_BIT) |
		     BIT(METIS_VIP_BINDER_BIT) |
		     BIT(METIS_VIP_LOCK_BIT)))
		return 1;

	return 0;
}

static inline void mi_metis_set_binder_vip(struct task_struct *p)
{
	if (atomic_read(&metis_vip_link_enabled) &&
	    !test_and_set_bit(METIS_VIP_BINDER_BIT, &p->metis_vip_flags))
		atomic64_inc(&metis_stat_binder_link);
}

static inline void mi_metis_clear_binder_vip(struct task_struct *p)
{
	if (test_bit(METIS_VIP_BINDER_BIT, &p->metis_vip_flags))
		clear_bit(METIS_VIP_BINDER_BIT, &p->metis_vip_flags);
}

static inline void mi_metis_set_lock_vip(struct task_struct *p)
{
	if (!atomic_read(&metis_protect_cs_enabled))
		return;
	WRITE_ONCE(p->metis_lock_expire,
		   get_jiffies_64() + msecs_to_jiffies(100));
	if (!test_and_set_bit(METIS_VIP_LOCK_BIT, &p->metis_vip_flags))
		atomic64_inc(&metis_stat_lock_inherit);
}

static inline void mi_metis_clear_lock_vip(struct task_struct *p)
{
	if (test_bit(METIS_VIP_LOCK_BIT, &p->metis_vip_flags)) {
		clear_bit(METIS_VIP_LOCK_BIT, &p->metis_vip_flags);
		WRITE_ONCE(p->metis_lock_expire, 0);
	}
}

static inline bool mi_metis_vip_link_on(void)
{
	return atomic_read(&metis_vip_link_enabled) != 0;
}

static inline bool mi_metis_async_binder_link_on(void)
{
	return atomic_read(&metis_vip_async_binder_enabled) != 0;
}

static inline bool mi_metis_protect_cs_on(void)
{
	return atomic_read(&metis_protect_cs_enabled) != 0;
}

static inline bool mi_metis_force_select_rq_on(void)
{
	return atomic_read(&metis_force_select_rq_enabled) != 0;
}

static inline bool mi_metis_wakeup_preempt_on(void)
{
	return atomic_read(&metis_wakeup_preempt_enabled) != 0;
}
#else
static inline bool mi_metis_task_is_lit(struct task_struct *p) { return false; }
static inline int mi_metis_task_level(struct task_struct *p) { return 0; }
static inline void mi_metis_set_binder_vip(struct task_struct *p) {}
static inline void mi_metis_clear_binder_vip(struct task_struct *p) {}
static inline void mi_metis_set_lock_vip(struct task_struct *p) {}
static inline void mi_metis_clear_lock_vip(struct task_struct *p) {}
static inline bool mi_metis_vip_link_on(void) { return false; }
static inline bool mi_metis_async_binder_link_on(void) { return false; }
static inline bool mi_metis_protect_cs_on(void) { return false; }
static inline bool mi_metis_force_select_rq_on(void) { return false; }
static inline bool mi_metis_wakeup_preempt_on(void) { return false; }
#endif

#endif /* _LINUX_MI_METIS_H */

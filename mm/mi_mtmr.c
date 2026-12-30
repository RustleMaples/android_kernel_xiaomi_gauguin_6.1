// SPDX-License-Identifier: GPL-2.0-only
/*
 * Xiaomi HyperOS MTMR Memory Engine for Linux 6.1
 *
 * Implements:
 *  - Async kshrink_slabd offload for VIP / launch / protected tasks
 *  - /sys/kernel/mi_mtmr/ (cs, kshrinkslabd, kcompressd, vippagecache,
 *    readahead, nomap, dfx)
 *  - /proc/mi_mem_engine/{sf_pid, scene_tid} wired to Metis VIP & protection
 *  - /sys/kernel/mi_reclaim/{event, info} and /sys/kernel/mm/rtmm/reclaim/global_reclaim
 *    backed by bounded async proactive reclaim (only under low free RAM)
 *  - /sys/kernel/mi_memory_monitor/ real direct-reclaim & kswapd telemetry
 */
#define pr_fmt(fmt) "mi_mtmr: " fmt

#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/kobject.h>
#include <linux/sysfs.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>
#include <linux/kthread.h>
#include <linux/wait.h>
#include <linux/workqueue.h>
#include <linux/mm.h>
#include <linux/mmzone.h>
#include <linux/memcontrol.h>
#include <linux/swap.h>
#include <linux/sched/mm.h>
#include <linux/sched/signal.h>
#include <linux/cred.h>
#include <linux/atomic.h>
#include <linux/ctype.h>
#include <linux/string.h>
#include <linux/ktime.h>
#include <linux/vmstat.h>
#include <linux/mi_metis.h>
#include <linux/mi_mtmr.h>

extern struct kobject *mm_kobj;
extern unsigned long shrink_slab(gfp_t gfp_mask, int nid,
				 struct mem_cgroup *memcg, int priority);

/* Feature toggles */
static atomic_t mtmr_kshrinkslabd_en = ATOMIC_INIT(1);
static atomic_t mtmr_kcompressd_en = ATOMIC_INIT(1);
static atomic_t mtmr_dr_en = ATOMIC_INIT(1);
static atomic_t mtmr_cs_en = ATOMIC_INIT(1);
static atomic_t mtmr_vippagecache_en = ATOMIC_INIT(1);
static atomic_t mtmr_readahead_en = ATOMIC_INIT(1);
static atomic_t mtmr_nomap_en = ATOMIC_INIT(1);
static atomic_t mtmr_noncompress_en = ATOMIC_INIT(1);
static atomic_t mtmr_dfx_en = ATOMIC_INIT(1);

/* Scenario & protected task tracking */
static atomic_t kshrink_app_launch = ATOMIC_INIT(0);
static atomic_t kcompress_app_launch = ATOMIC_INIT(0);
static atomic_t cs_app_start_pid = ATOMIC_INIT(0);
static atomic_t cs_controlcenter_pid = ATOMIC_INIT(0);
static atomic_t cs_notification_pid = ATOMIC_INIT(0);
static atomic_t vip_top_pid = ATOMIC_INIT(0);
static atomic_t vip_top_uid = ATOMIC_INIT(0);
static atomic_t mem_engine_sf_pid = ATOMIC_INIT(0);
static atomic_t mem_engine_scene_tid = ATOMIC_INIT(0);

/* Readahead / nomap counters */
static atomic64_t mtmr_ra_pages = ATOMIC64_INIT(0);
static atomic64_t mtmr_ra_reclaim = ATOMIC64_INIT(0);
static atomic64_t mtmr_nomap_cnt = ATOMIC64_INIT(0);
static atomic64_t mtmr_nomap_reclaim = ATOMIC64_INIT(0);

/* Async kshrink_slabd state */
static struct task_struct *kshrink_slabd_task;
static DECLARE_WAIT_QUEUE_HEAD(kshrink_wq);
static atomic_t kshrink_pending = ATOMIC_INIT(0);
static int kshrink_req_nid;
static int kshrink_req_prio = DEF_PRIORITY;
static gfp_t kshrink_req_gfp = GFP_KERNEL;
static atomic64_t kshrink_async_count = ATOMIC64_INIT(0);
static atomic64_t kshrink_async_freed = ATOMIC64_INIT(0);

/* Proactive reclaim state */
static struct workqueue_struct *mi_reclaim_wq;
static struct work_struct mi_reclaim_work;
static atomic_t mi_reclaim_target_pages = ATOMIC_INIT(0);
static atomic64_t mi_reclaim_runs = ATOMIC64_INIT(0);
static atomic64_t mi_reclaim_skipped = ATOMIC64_INIT(0);
static atomic64_t mi_reclaim_freed = ATOMIC64_INIT(0);

/* Real memory monitor stats */
struct mtmr_reclaim_stats {
	atomic64_t count;
	atomic64_t total_ns;
	atomic64_t max_ns;
	atomic64_t total_pages;
	atomic64_t b_lt10ms;
	atomic64_t b_10_50ms;
	atomic64_t b_50_100ms;
	atomic64_t b_gt100ms;
};

static atomic_t memmon_enable = ATOMIC_INIT(1);
static atomic_t memmon_enable_scene = ATOMIC_INIT(0);
static struct mtmr_reclaim_stats dr_stats;
static struct mtmr_reclaim_stats kswapd_stats;
static struct mtmr_reclaim_stats dr_hist_stats;
static struct mtmr_reclaim_stats kswapd_hist_stats;

static void mtmr_update_max(atomic64_t *target, u64 val)
{
	s64 cur = atomic64_read(target);

	while ((s64)val > cur) {
		s64 old = atomic64_cmpxchg(target, cur, (s64)val);
		if (old == cur)
			break;
		cur = old;
	}
}

static void mtmr_record_stats(struct mtmr_reclaim_stats *s,
			      u64 duration_ns, unsigned long nr_reclaimed)
{
	u64 ms = duration_ns / NSEC_PER_MSEC;

	atomic64_inc(&s->count);
	atomic64_add(duration_ns, &s->total_ns);
	mtmr_update_max(&s->max_ns, duration_ns);
	atomic64_add(nr_reclaimed, &s->total_pages);

	if (ms < 10)
		atomic64_inc(&s->b_lt10ms);
	else if (ms < 50)
		atomic64_inc(&s->b_10_50ms);
	else if (ms < 100)
		atomic64_inc(&s->b_50_100ms);
	else
		atomic64_inc(&s->b_gt100ms);
}

static void mtmr_reset_stats(struct mtmr_reclaim_stats *s)
{
	atomic64_set(&s->count, 0);
	atomic64_set(&s->total_ns, 0);
	atomic64_set(&s->max_ns, 0);
	atomic64_set(&s->total_pages, 0);
	atomic64_set(&s->b_lt10ms, 0);
	atomic64_set(&s->b_10_50ms, 0);
	atomic64_set(&s->b_50_100ms, 0);
	atomic64_set(&s->b_gt100ms, 0);
}

static ssize_t mtmr_format_stats(char *buf, const struct mtmr_reclaim_stats *s)
{
	u64 cnt = (u64)atomic64_read(&s->count);
	u64 tot_ms = (u64)atomic64_read(&s->total_ns) / NSEC_PER_MSEC;
	u64 max_ms = (u64)atomic64_read(&s->max_ns) / NSEC_PER_MSEC;
	u64 pages = (u64)atomic64_read(&s->total_pages);

	return scnprintf(buf, PAGE_SIZE,
		"count=%llu total_ms=%llu max_ms=%llu pages=%llu "
		"lt10ms=%lld b10_50ms=%lld b50_100ms=%lld gt100ms=%lld\n",
		cnt, tot_ms, max_ms, pages,
		(long long)atomic64_read(&s->b_lt10ms),
		(long long)atomic64_read(&s->b_10_50ms),
		(long long)atomic64_read(&s->b_50_100ms),
		(long long)atomic64_read(&s->b_gt100ms));
}

void mi_mtmr_record_direct_reclaim(u64 duration_ns, unsigned long nr_reclaimed)
{
	if (!atomic_read(&memmon_enable))
		return;
	mtmr_record_stats(&dr_stats, duration_ns, nr_reclaimed);
	mtmr_record_stats(&dr_hist_stats, duration_ns, nr_reclaimed);
}

void mi_mtmr_record_kswapd(u64 duration_ns, unsigned long nr_reclaimed)
{
	if (!atomic_read(&memmon_enable))
		return;
	mtmr_record_stats(&kswapd_stats, duration_ns, nr_reclaimed);
	mtmr_record_stats(&kswapd_hist_stats, duration_ns, nr_reclaimed);
}

bool mi_mtmr_is_protected_task(struct task_struct *p)
{
	pid_t pid, tgid;
	uid_t uid;
	int t;

	if (unlikely(!p))
		return false;

	pid = task_pid_nr(p);
	tgid = task_tgid_nr(p);

	t = atomic_read(&mem_engine_sf_pid);
	if (t > 0 && (pid == t || tgid == t))
		return true;

	t = atomic_read(&mem_engine_scene_tid);
	if (t > 0 && (pid == t || tgid == t))
		return true;

	if (atomic_read(&mtmr_cs_en)) {
		t = atomic_read(&cs_app_start_pid);
		if (t > 0 && (pid == t || tgid == t))
			return true;
		t = atomic_read(&cs_controlcenter_pid);
		if (t > 0 && (pid == t || tgid == t))
			return true;
		t = atomic_read(&cs_notification_pid);
		if (t > 0 && (pid == t || tgid == t))
			return true;
	}

	if (atomic_read(&mtmr_vippagecache_en)) {
		t = atomic_read(&vip_top_pid);
		if (t > 0 && (pid == t || tgid == t))
			return true;
		t = atomic_read(&vip_top_uid);
		if (t >= 10000) {
			uid = task_uid(p).val;
			if (uid == (uid_t)t)
				return true;
		}
	}

	return false;
}

bool mi_mtmr_kshrinkslabd_try_async(gfp_t gfp_mask, int nid,
				    struct mem_cgroup *memcg, int priority)
{
	if (!atomic_read(&mtmr_kshrinkslabd_en) || !kshrink_slabd_task)
		return false;

	if (current == kshrink_slabd_task || current_is_kswapd())
		return false;

#ifdef CONFIG_MEMCG
	if (memcg && !mem_cgroup_is_root(memcg))
		return false;
#endif

	/* Never defer reclaim under severe memory pressure */
	if (priority < DEF_PRIORITY - 4)
		return false;

	if (!atomic_read(&kshrink_app_launch) &&
	    !mi_mtmr_is_protected_task(current) &&
	    mi_metis_task_level(current) == 0)
		return false;

	if (atomic_cmpxchg(&kshrink_pending, 0, 1) != 0)
		return false;

	kshrink_req_nid = nid;
	kshrink_req_prio = priority;
	kshrink_req_gfp = gfp_mask;
	atomic_set_release(&kshrink_pending, 2);
	wake_up_interruptible(&kshrink_wq);
	return true;
}

static int kshrink_slabd_fn(void *data)
{
	set_user_nice(current, 5);

	while (!kthread_should_stop()) {
		int nid, prio;
		gfp_t gfp;
		unsigned int pflags;
		unsigned long freed;
		struct mem_cgroup *root_cg = NULL;

		wait_event_interruptible(kshrink_wq,
					 atomic_read_acquire(&kshrink_pending) == 2 ||
					 kthread_should_stop());
		if (kthread_should_stop())
			break;

		nid = kshrink_req_nid;
		prio = kshrink_req_prio;
		gfp = (kshrink_req_gfp & __GFP_FS) ? GFP_KERNEL : GFP_NOFS;
		atomic_set_release(&kshrink_pending, 0);

#ifdef CONFIG_MEMCG
		root_cg = root_mem_cgroup;
#endif
		pflags = memalloc_noreclaim_save();
		freed = shrink_slab(gfp, nid, root_cg, prio);
		memalloc_noreclaim_restore(pflags);

		atomic64_inc(&kshrink_async_count);
		atomic64_add(freed, &kshrink_async_freed);
	}
	return 0;
}

static void mi_reclaim_work_fn(struct work_struct *work)
{
	unsigned long nr_pages = (unsigned long)atomic_xchg(&mi_reclaim_target_pages, 0);
	unsigned long free_pages, threshold, freed;

	if (!nr_pages)
		return;

	free_pages = global_zone_page_state(NR_FREE_PAGES);
	threshold = totalram_pages() / 4;
	if (free_pages >= threshold) {
		atomic64_inc(&mi_reclaim_skipped);
		return;
	}

	freed = mi_mtmr_proactive_reclaim(nr_pages);
	atomic64_inc(&mi_reclaim_runs);
	atomic64_add(freed, &mi_reclaim_freed);
}

static ssize_t mi_reclaim_trigger(const char *buf, size_t count)
{
	char tmp[32];
	unsigned int val = 0;
	unsigned long pages;

	if (count == 0)
		return 0;
	strscpy(tmp, buf, sizeof(tmp));
	if (kstrtouint(strim(tmp), 0, &val) || val == 0)
		return count;

	/* Interpret <= 512 as MB, > 512 as pages; bound to [8MB, 64MB] */
	if (val <= 512)
		pages = (unsigned long)val << (20 - PAGE_SHIFT);
	else
		pages = val;
	pages = clamp(pages, 2048UL, 16384UL);

	atomic_set(&mi_reclaim_target_pages, (int)pages);
	if (mi_reclaim_wq)
		queue_work(mi_reclaim_wq, &mi_reclaim_work);
	return count;
}

/* Generic atomic int sysfs helper */
struct mtmr_int_attr {
	struct kobj_attribute attr;
	atomic_t *val;
	bool is_cs_pid;
	bool is_bool;
};

static ssize_t mtmr_int_show(struct kobject *kobj, struct kobj_attribute *attr,
			     char *buf)
{
	struct mtmr_int_attr *ma = container_of(attr, struct mtmr_int_attr, attr);

	return scnprintf(buf, PAGE_SIZE, "%d\n", atomic_read(ma->val));
}

static ssize_t mtmr_int_store(struct kobject *kobj, struct kobj_attribute *attr,
			      const char *buf, size_t count)
{
	struct mtmr_int_attr *ma = container_of(attr, struct mtmr_int_attr, attr);
	int v;

	if (kstrtoint(buf, 10, &v))
		return -EINVAL;

	if (ma->is_bool) {
		atomic_set(ma->val, v ? 1 : 0);
	} else {
		atomic_set(ma->val, v);
		if (ma->is_cs_pid && v > 0 && atomic_read(&mtmr_cs_en)) {
			mi_metis_mark_pid_vip(v, METIS_VIP_BOOST_BIT, true, 600);
			cpu_boost_kick(120);
		}
	}
	return count;
}

#define MTMR_INT_ATTR(_sym, _name, _var, _bool, _cs_pid) \
	static struct mtmr_int_attr _sym = { \
		.attr = __ATTR(_name, 0664, mtmr_int_show, mtmr_int_store), \
		.val = &(_var), \
		.is_bool = (_bool), \
		.is_cs_pid = (_cs_pid), \
	}

MTMR_INT_ATTR(attr_kshrink_en, kshrinkslabd.enable, mtmr_kshrinkslabd_en, true, false);
MTMR_INT_ATTR(attr_kcompress_en, kcompressd.enable, mtmr_kcompressd_en, true, false);
MTMR_INT_ATTR(attr_dr_en, dr.enable, mtmr_dr_en, true, false);
MTMR_INT_ATTR(attr_cs_en, cs.enable, mtmr_cs_en, true, false);
MTMR_INT_ATTR(attr_vippc_en, vippagecache.enable, mtmr_vippagecache_en, true, false);
MTMR_INT_ATTR(attr_ra_en, readahead.enable, mtmr_readahead_en, true, false);
MTMR_INT_ATTR(attr_nomap_en, nomap.enable, mtmr_nomap_en, true, false);
MTMR_INT_ATTR(attr_noncomp_en, noncompress.enable, mtmr_noncompress_en, true, false);
MTMR_INT_ATTR(attr_dfx_en, dfx.enable, mtmr_dfx_en, true, false);

static struct attribute *mtmr_root_attrs[] = {
	&attr_kshrink_en.attr.attr,
	&attr_kcompress_en.attr.attr,
	&attr_dr_en.attr.attr,
	&attr_cs_en.attr.attr,
	&attr_vippc_en.attr.attr,
	&attr_ra_en.attr.attr,
	&attr_nomap_en.attr.attr,
	&attr_noncomp_en.attr.attr,
	&attr_dfx_en.attr.attr,
	NULL,
};
ATTRIBUTE_GROUPS(mtmr_root);

MTMR_INT_ATTR(attr_kshrink_launch, app_launch_scenario, kshrink_app_launch, true, false);
static struct attribute *kshrink_attrs[] = {
	&attr_kshrink_launch.attr.attr,
	NULL,
};
ATTRIBUTE_GROUPS(kshrink);

MTMR_INT_ATTR(attr_kcompress_launch, app_launch_scenario, kcompress_app_launch, true, false);
static struct attribute *kcompress_attrs[] = {
	&attr_kcompress_launch.attr.attr,
	NULL,
};
ATTRIBUTE_GROUPS(kcompress);

MTMR_INT_ATTR(attr_cs_app_start, app_start_pid, cs_app_start_pid, false, true);
MTMR_INT_ATTR(attr_cs_cc, controlcenter_pid, cs_controlcenter_pid, false, true);
MTMR_INT_ATTR(attr_cs_notif, notification_pid, cs_notification_pid, false, true);
static struct attribute *cs_attrs[] = {
	&attr_cs_app_start.attr.attr,
	&attr_cs_cc.attr.attr,
	&attr_cs_notif.attr.attr,
	NULL,
};
ATTRIBUTE_GROUPS(cs);

static ssize_t top_pid_uid_show(struct kobject *kobj,
				struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%d %d\n",
			 atomic_read(&vip_top_pid),
			 atomic_read(&vip_top_uid));
}

static ssize_t top_pid_uid_store(struct kobject *kobj,
				 struct kobj_attribute *attr,
				 const char *buf, size_t count)
{
	char tmp[64];
	char *p = tmp;
	int pid = 0, uid = 0;
	int n = 0;

	strscpy(tmp, buf, sizeof(tmp));
	while (*p && n < 2) {
		long v = 0;
		bool neg = false;

		while (*p && !isdigit((unsigned char)*p) && *p != '-')
			p++;
		if (!*p)
			break;
		if (*p == '-') {
			neg = true;
			p++;
			if (!isdigit((unsigned char)*p))
				continue;
		}
		while (*p && isdigit((unsigned char)*p)) {
			if (v <= 100000000L)
				v = v * 10 + (*p - '0');
			p++;
		}
		if (n == 0)
			pid = (int)(neg ? -v : v);
		else
			uid = (int)(neg ? -v : v);
		n++;
	}

	if (n >= 1)
		atomic_set(&vip_top_pid, pid > 0 ? pid : 0);
	if (n >= 2)
		atomic_set(&vip_top_uid, uid > 0 ? uid : 0);
	return count;
}

static struct kobj_attribute attr_top_pid_uid =
	__ATTR(top_pid_uid, 0664, top_pid_uid_show, top_pid_uid_store);
static struct attribute *vippc_attrs[] = {
	&attr_top_pid_uid.attr,
	NULL,
};
ATTRIBUTE_GROUPS(vippc);

static ssize_t ra_pages_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%lld\n", (long long)atomic64_read(&mtmr_ra_pages));
}
static ssize_t ra_reclaim_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%lld\n", (long long)atomic64_read(&mtmr_ra_reclaim));
}
static ssize_t ra_reclaim_store(struct kobject *kobj, struct kobj_attribute *attr,
				const char *buf, size_t count)
{
	return mi_reclaim_trigger(buf, count);
}
static struct kobj_attribute attr_ra_pages = __ATTR(pages, 0444, ra_pages_show, NULL);
static struct kobj_attribute attr_ra_reclaim = __ATTR(reclaim, 0664, ra_reclaim_show, ra_reclaim_store);
static struct attribute *ra_attrs[] = {
	&attr_ra_pages.attr,
	&attr_ra_reclaim.attr,
	NULL,
};
ATTRIBUTE_GROUPS(ra);

static ssize_t nomap_cnt_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%lld\n", (long long)atomic64_read(&mtmr_nomap_cnt));
}
static ssize_t nomap_reclaim_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%lld\n", (long long)atomic64_read(&mtmr_nomap_reclaim));
}
static ssize_t nomap_reclaim_store(struct kobject *kobj, struct kobj_attribute *attr,
				   const char *buf, size_t count)
{
	return mi_reclaim_trigger(buf, count);
}
static struct kobj_attribute attr_nomap_cnt = __ATTR(cnt, 0444, nomap_cnt_show, NULL);
static struct kobj_attribute attr_nomap_reclaim = __ATTR(reclaim, 0664, nomap_reclaim_show, nomap_reclaim_store);
static struct attribute *nomap_attrs[] = {
	&attr_nomap_cnt.attr,
	&attr_nomap_reclaim.attr,
	NULL,
};
ATTRIBUTE_GROUPS(nomap);

static ssize_t dfx_exp_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE,
		"kshrink_async_count=%lld kshrink_async_freed=%lld "
		"reclaim_runs=%lld reclaim_skipped=%lld reclaim_freed=%lld "
		"dr_count=%lld kswapd_count=%lld\n",
		(long long)atomic64_read(&kshrink_async_count),
		(long long)atomic64_read(&kshrink_async_freed),
		(long long)atomic64_read(&mi_reclaim_runs),
		(long long)atomic64_read(&mi_reclaim_skipped),
		(long long)atomic64_read(&mi_reclaim_freed),
		(long long)atomic64_read(&dr_stats.count),
		(long long)atomic64_read(&kswapd_stats.count));
}

static ssize_t dfx_reset_store(struct kobject *kobj, struct kobj_attribute *attr,
			       const char *buf, size_t count)
{
	atomic64_set(&kshrink_async_count, 0);
	atomic64_set(&kshrink_async_freed, 0);
	atomic64_set(&mi_reclaim_runs, 0);
	atomic64_set(&mi_reclaim_skipped, 0);
	atomic64_set(&mi_reclaim_freed, 0);
	mtmr_reset_stats(&dr_stats);
	mtmr_reset_stats(&kswapd_stats);
	return count;
}

static ssize_t dfx_fault_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "0\n");
}

static struct kobj_attribute attr_dfx_exp = __ATTR(dfx_exp, 0444, dfx_exp_show, NULL);
static struct kobj_attribute attr_dfx_reset = __ATTR(dfx_exp.reset, 0664, NULL, dfx_reset_store);
static struct kobj_attribute attr_dfx_fault = __ATTR(dfx_fault, 0444, dfx_fault_show, NULL);
static struct attribute *dfx_attrs[] = {
	&attr_dfx_exp.attr,
	&attr_dfx_reset.attr,
	&attr_dfx_fault.attr,
	NULL,
};
ATTRIBUTE_GROUPS(dfx);

/* /sys/kernel/mi_reclaim/{event,info} and /sys/kernel/mm/rtmm/reclaim/global_reclaim */
static ssize_t mi_reclaim_event_show(struct kobject *kobj,
				     struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%lld\n",
			 (long long)atomic64_read(&mi_reclaim_runs));
}

static ssize_t mi_reclaim_event_store(struct kobject *kobj,
				      struct kobj_attribute *attr,
				      const char *buf, size_t count)
{
	return mi_reclaim_trigger(buf, count);
}

static ssize_t mi_reclaim_info_show(struct kobject *kobj,
				    struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE,
		"runs=%lld skipped=%lld freed_pages=%lld\n",
		(long long)atomic64_read(&mi_reclaim_runs),
		(long long)atomic64_read(&mi_reclaim_skipped),
		(long long)atomic64_read(&mi_reclaim_freed));
}

static struct kobj_attribute attr_mi_reclaim_event =
	__ATTR(event, 0664, mi_reclaim_event_show, mi_reclaim_event_store);
static struct kobj_attribute attr_mi_reclaim_info =
	__ATTR(info, 0444, mi_reclaim_info_show, NULL);
static struct attribute *mi_reclaim_attrs[] = {
	&attr_mi_reclaim_event.attr,
	&attr_mi_reclaim_info.attr,
	NULL,
};
ATTRIBUTE_GROUPS(mi_reclaim);

static struct kobj_attribute attr_rtmm_global_reclaim =
	__ATTR(global_reclaim, 0664, mi_reclaim_event_show, mi_reclaim_event_store);
static struct attribute *rtmm_reclaim_attrs[] = {
	&attr_rtmm_global_reclaim.attr,
	NULL,
};
ATTRIBUTE_GROUPS(rtmm_reclaim);

/* /sys/kernel/mi_memory_monitor/ sysfs entries */
MTMR_INT_ATTR(attr_memmon_en, enable, memmon_enable, true, false);
MTMR_INT_ATTR(attr_memmon_scene, enable_scene, memmon_enable_scene, true, false);

static ssize_t memmon_reset_store(struct kobject *kobj,
				  struct kobj_attribute *attr,
				  const char *buf, size_t count)
{
	mtmr_reset_stats(&dr_stats);
	mtmr_reset_stats(&kswapd_stats);
	return count;
}

static ssize_t dr_stat_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	return mtmr_format_stats(buf, &dr_stats);
}
static ssize_t kswapd_stat_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	return mtmr_format_stats(buf, &kswapd_stats);
}
static ssize_t dr_hist_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	return mtmr_format_stats(buf, &dr_hist_stats);
}
static ssize_t kswapd_hist_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	return mtmr_format_stats(buf, &kswapd_hist_stats);
}

static struct kobj_attribute attr_memmon_reset = __ATTR(reset, 0664, NULL, memmon_reset_store);
static struct kobj_attribute attr_dr_stat = __ATTR(direct_reclaim_stat, 0444, dr_stat_show, NULL);
static struct kobj_attribute attr_kswapd_stat = __ATTR(kswapd_stat, 0444, kswapd_stat_show, NULL);
static struct kobj_attribute attr_dr_hist = __ATTR(history_direct_reclaim_stat, 0444, dr_hist_show, NULL);
static struct kobj_attribute attr_kswapd_hist = __ATTR(history_kswapd_stat, 0444, kswapd_hist_show, NULL);
static struct attribute *memmon_attrs[] = {
	&attr_memmon_en.attr.attr,
	&attr_memmon_scene.attr.attr,
	&attr_memmon_reset.attr,
	&attr_dr_stat.attr,
	&attr_kswapd_stat.attr,
	&attr_dr_hist.attr,
	&attr_kswapd_hist.attr,
	NULL,
};
ATTRIBUTE_GROUPS(memmon);

/* /proc/mi_mem_engine/{sf_pid, scene_tid} */
static int mem_engine_show(struct seq_file *m, void *v)
{
	atomic_t *var = m->private;

	seq_printf(m, "%d\n", atomic_read(var));
	return 0;
}

static int mem_engine_open(struct inode *inode, struct file *file)
{
	return single_open(file, mem_engine_show, pde_data(inode));
}

static ssize_t mem_engine_write(struct file *file, const char __user *ubuf,
				size_t count, loff_t *ppos)
{
	atomic_t *var = pde_data(file_inode(file));
	char kbuf[32];
	int pid = 0;

	if (count == 0)
		return 0;
	if (count >= sizeof(kbuf))
		count = sizeof(kbuf) - 1;
	if (copy_from_user(kbuf, ubuf, count))
		return -EFAULT;
	kbuf[count] = '\0';

	if (kstrtoint(strim(kbuf), 10, &pid))
		return -EINVAL;

	atomic_set(var, pid > 0 ? pid : 0);
	if (pid > 0) {
		if (var == &mem_engine_sf_pid)
			mi_metis_mark_pid_vip(pid, METIS_VIP_PERSIST_BIT, true, 0);
		else
			mi_metis_mark_pid_vip(pid, METIS_VIP_BOOST_BIT, true, 800);
	}
	return count;
}

static const struct proc_ops mem_engine_proc_ops = {
	.proc_open = mem_engine_open,
	.proc_read = seq_read,
	.proc_write = mem_engine_write,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

static struct kobject *mtmr_create_sub(struct kobject *parent, const char *name,
				       const struct attribute_group **groups)
{
	struct kobject *kobj;

	kobj = kobject_create_and_add(name, parent);
	if (!kobj)
		return NULL;
	if (sysfs_create_groups(kobj, groups))
		pr_warn("failed to populate %s sysfs group\n", name);
	return kobj;
}

static int __init mi_mtmr_init(void)
{
	struct kobject *mtmr_kobj, *rtmm_kobj;
	struct proc_dir_entry *proc_dir;

	INIT_WORK(&mi_reclaim_work, mi_reclaim_work_fn);
	mi_reclaim_wq = alloc_workqueue("mi_reclaim_wq",
					WQ_UNBOUND | WQ_FREEZABLE | WQ_MEM_RECLAIM, 1);

	mtmr_kobj = mtmr_create_sub(kernel_kobj, "mi_mtmr", mtmr_root_groups);
	if (mtmr_kobj) {
		mtmr_create_sub(mtmr_kobj, "kshrinkslabd", kshrink_groups);
		mtmr_create_sub(mtmr_kobj, "kcompressd", kcompress_groups);
		mtmr_create_sub(mtmr_kobj, "cs", cs_groups);
		mtmr_create_sub(mtmr_kobj, "vippagecache", vippc_groups);
		mtmr_create_sub(mtmr_kobj, "readahead", ra_groups);
		mtmr_create_sub(mtmr_kobj, "nomap", nomap_groups);
		mtmr_create_sub(mtmr_kobj, "dfx", dfx_groups);
	}

	mtmr_create_sub(kernel_kobj, "mi_reclaim", mi_reclaim_groups);
	mtmr_create_sub(kernel_kobj, "mi_memory_monitor", memmon_groups);

	if (mm_kobj) {
		rtmm_kobj = kobject_create_and_add("rtmm", mm_kobj);
		if (rtmm_kobj)
			mtmr_create_sub(rtmm_kobj, "reclaim", rtmm_reclaim_groups);
	}

	proc_dir = proc_mkdir("mi_mem_engine", NULL);
	if (proc_dir) {
		proc_create_data("sf_pid", 0664, proc_dir,
				 &mem_engine_proc_ops, &mem_engine_sf_pid);
		proc_create_data("scene_tid", 0664, proc_dir,
				 &mem_engine_proc_ops, &mem_engine_scene_tid);
	}

	kshrink_slabd_task = kthread_run(kshrink_slabd_fn, NULL, "kshrink_slabd");
	if (IS_ERR(kshrink_slabd_task)) {
		pr_warn("failed to start kshrink_slabd (%ld)\n",
			PTR_ERR(kshrink_slabd_task));
		kshrink_slabd_task = NULL;
	}

	pr_info("HyperOS MTMR memory engine ready\n");
	return 0;
}
late_initcall(mi_mtmr_init);

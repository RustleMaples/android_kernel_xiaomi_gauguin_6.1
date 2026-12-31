// SPDX-License-Identifier: GPL-2.0
#include <linux/init.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/sched.h>
#include <linux/pid.h>
#include <linux/rcupdate.h>
#include <linux/spinlock.h>
#include <linux/jiffies.h>
#include <linux/atomic.h>
#include <linux/string.h>
#include <linux/ctype.h>
#include <linux/ioctl.h>
#include <linux/cpufreq.h>
#include <linux/pm_qos.h>
#include <linux/input.h>
#include <linux/workqueue.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/mi_metis.h>

#define METIS_MAX_VIP_TIDS	32
#define METIS_PARAM_BUF_SZ	64

#define METIS_IOCTL_DYN_VIP		_IOW('U', 2, struct metis_boost_req)
#define METIS_IOCTL_BOOST_ACTION	_IO('U', 6)
#define METIS_IOCTL_BOOST_TASK		_IOW('U', 7, struct metis_boost_req)
#define METIS_IOCTL_CLUSTER_START	_IOW('U', 12, struct metis_boost_req)
#define METIS_IOCTL_CLUSTER_END		_IOW('U', 13, struct metis_boost_req)

struct metis_boost_req {
	s32 pid;
	s32 time_ms;
};

struct metis_str_param {
	char val[METIS_PARAM_BUF_SZ];
};

atomic_t metis_vip_link_enabled = ATOMIC_INIT(1);
EXPORT_SYMBOL_GPL(metis_vip_link_enabled);

atomic_t metis_vip_async_binder_enabled = ATOMIC_INIT(1);
EXPORT_SYMBOL_GPL(metis_vip_async_binder_enabled);

atomic_t metis_protect_cs_enabled = ATOMIC_INIT(1);
EXPORT_SYMBOL_GPL(metis_protect_cs_enabled);

atomic_t metis_force_select_rq_enabled = ATOMIC_INIT(1);
EXPORT_SYMBOL_GPL(metis_force_select_rq_enabled);

atomic_t metis_wakeup_preempt_enabled = ATOMIC_INIT(1);
EXPORT_SYMBOL_GPL(metis_wakeup_preempt_enabled);

atomic64_t metis_stat_binder_link = ATOMIC64_INIT(0);
EXPORT_SYMBOL_GPL(metis_stat_binder_link);

atomic64_t metis_stat_preempt_hit = ATOMIC64_INIT(0);
EXPORT_SYMBOL_GPL(metis_stat_preempt_hit);

atomic64_t metis_stat_big_place = ATOMIC64_INIT(0);
EXPORT_SYMBOL_GPL(metis_stat_big_place);

atomic64_t metis_stat_lock_inherit = ATOMIC64_INIT(0);
EXPORT_SYMBOL_GPL(metis_stat_lock_inherit);

static atomic_t metis_fboost_enabled = ATOMIC_INIT(1);
static atomic_t metis_speed_touch_en = ATOMIC_INIT(1);
static atomic_t sserver_tgid_val = ATOMIC_INIT(0);

static atomic64_t stat_vip_set = ATOMIC64_INIT(0);
static atomic64_t stat_persist_vip = ATOMIC64_INIT(0);
static atomic64_t stat_ioctl_boost = ATOMIC64_INIT(0);
static atomic64_t stat_ioctl_cluster = ATOMIC64_INIT(0);
static atomic64_t stat_ioctl_dynvip = ATOMIC64_INIT(0);
static atomic64_t stat_touch_boost = ATOMIC64_INIT(0);
static atomic64_t stat_cold_start = ATOMIC64_INIT(0);

static atomic_t mi_boost_duration_ms = ATOMIC_INIT(80);
static atomic_t cold_start_tgid = ATOMIC_INIT(0);

static bool input_boost_enable = true;
module_param(input_boost_enable, bool, 0664);

static unsigned int boost_freq_little = 1017600;
module_param(boost_freq_little, uint, 0664);

static unsigned int boost_freq_big = 1248000;
module_param(boost_freq_big, uint, 0664);

static unsigned int wake_boost_little = 1324800;
module_param(wake_boost_little, uint, 0664);

static unsigned int wake_boost_big = 1766400;
module_param(wake_boost_big, uint, 0664);

static DEFINE_MUTEX(boost_qos_lock);
static struct freq_qos_request boost_req_lit;
static struct freq_qos_request boost_req_big;
static bool boost_qos_lit_ready;
static bool boost_qos_big_ready;

static struct workqueue_struct *metis_boost_wq;
static struct work_struct metis_boost_work;
static struct delayed_work metis_unboost_work;

static atomic_t boost_req_level = ATOMIC_INIT(0);
static atomic_t boost_cur_level = ATOMIC_INIT(0);
static atomic64_t boost_expire_jiffies = ATOMIC64_INIT(0);

static void metis_init_boost_qos_locked(void)
{
	struct cpufreq_policy *pol;

	if (!boost_qos_lit_ready) {
		pol = cpufreq_cpu_get(0);
		if (pol) {
			if (freq_qos_add_request(&pol->constraints, &boost_req_lit,
						 FREQ_QOS_MIN,
						 FREQ_QOS_MIN_DEFAULT_VALUE) >= 0)
				boost_qos_lit_ready = true;
			cpufreq_cpu_put(pol);
		}
	}

	if (!boost_qos_big_ready) {
		pol = cpufreq_cpu_get(6);
		if (pol) {
			if (freq_qos_add_request(&pol->constraints, &boost_req_big,
						 FREQ_QOS_MIN,
						 FREQ_QOS_MIN_DEFAULT_VALUE) >= 0)
				boost_qos_big_ready = true;
			cpufreq_cpu_put(pol);
		}
	}
}

static void metis_boost_work_fn(struct work_struct *work)
{
	int level, cur_level;
	u64 expire, now;
	s64 rem;
	unsigned int lit_f, big_f;

	mutex_lock(&boost_qos_lock);
	metis_init_boost_qos_locked();

	level = atomic_read(&boost_req_level);
	expire = (u64)atomic64_read(&boost_expire_jiffies);
	now = get_jiffies_64();
	rem = (s64)(expire - now);

	if (level <= 0 || rem <= 0) {
		mutex_unlock(&boost_qos_lock);
		return;
	}

	cur_level = atomic_read(&boost_cur_level);
	if (level > cur_level) {
		if (level >= 2) {
			lit_f = READ_ONCE(wake_boost_little);
			big_f = READ_ONCE(wake_boost_big);
		} else {
			lit_f = READ_ONCE(boost_freq_little);
			big_f = READ_ONCE(boost_freq_big);
		}

		if (boost_qos_lit_ready)
			freq_qos_update_request(&boost_req_lit, lit_f);
		if (boost_qos_big_ready)
			freq_qos_update_request(&boost_req_big, big_f);
		atomic_set(&boost_cur_level, level);
	}

	mod_delayed_work(metis_boost_wq, &metis_unboost_work, (unsigned long)rem);
	mutex_unlock(&boost_qos_lock);
}

static void metis_unboost_work_fn(struct work_struct *work)
{
	u64 expire, now;
	s64 rem;

	mutex_lock(&boost_qos_lock);
	expire = (u64)atomic64_read(&boost_expire_jiffies);
	now = get_jiffies_64();
	rem = (s64)(expire - now);

	if (rem > 0) {
		mod_delayed_work(metis_boost_wq, &metis_unboost_work,
				 (unsigned long)rem);
		mutex_unlock(&boost_qos_lock);
		return;
	}

	if (boost_qos_lit_ready)
		freq_qos_update_request(&boost_req_lit,
					FREQ_QOS_MIN_DEFAULT_VALUE);
	if (boost_qos_big_ready)
		freq_qos_update_request(&boost_req_big,
					FREQ_QOS_MIN_DEFAULT_VALUE);
	atomic_set(&boost_cur_level, 0);
	atomic_set(&boost_req_level, 0);
	mutex_unlock(&boost_qos_lock);
}

static bool metis_kick_boost(unsigned int duration_ms, int level)
{
	u64 now, new_exp, cur_exp, debounce;
	int cur_req;

	if (unlikely(!metis_boost_wq))
		return false;

	duration_ms = clamp(duration_ms, 20U, 1000U);
	now = get_jiffies_64();
	new_exp = now + msecs_to_jiffies(duration_ms);
	debounce = msecs_to_jiffies(40);
	cur_exp = (u64)atomic64_read(&boost_expire_jiffies);

	if (level <= atomic_read(&boost_cur_level) &&
	    time_before_eq64(new_exp, cur_exp + debounce))
		return false;

	while (time_after64(new_exp, cur_exp)) {
		u64 old = (u64)atomic64_cmpxchg(&boost_expire_jiffies,
						(s64)cur_exp, (s64)new_exp);
		if (old == cur_exp)
			break;
		cur_exp = old;
	}

	cur_req = atomic_read(&boost_req_level);
	while (level > cur_req) {
		int old = atomic_cmpxchg(&boost_req_level, cur_req, level);
		if (old == cur_req)
			break;
		cur_req = old;
	}

	queue_work(metis_boost_wq, &metis_boost_work);
	return true;
}

void cpu_boost_kick(unsigned int duration_ms)
{
	metis_kick_boost(duration_ms, 1);
}
EXPORT_SYMBOL_GPL(cpu_boost_kick);

void cpu_boost_kick_high(unsigned int duration_ms)
{
	metis_kick_boost(duration_ms, 2);
}
EXPORT_SYMBOL_GPL(cpu_boost_kick_high);

static DEFINE_SPINLOCK(vip_table_lock);
static pid_t active_vip_tids[METIS_MAX_VIP_TIDS];
static int active_vip_count;

static DEFINE_SPINLOCK(param_store_lock);

static char metis_version_str[] = "4.5";

static void metis_mark_pid(pid_t pid, int bit, bool enable, unsigned int duration_ms)
{
	struct task_struct *p;
	unsigned long flags;

	if (pid <= 0)
		return;

	rcu_read_lock();
	p = find_task_by_vpid(pid);
	if (p) {
		if (enable) {
			if (duration_ms > 0) {
				duration_ms = min(duration_ms, 5000U);
				WRITE_ONCE(p->metis_boost_expire,
					   get_jiffies_64() + msecs_to_jiffies(duration_ms));
			}
			set_bit(bit, &p->metis_vip_flags);
		} else {
			clear_bit(bit, &p->metis_vip_flags);
			if (bit == METIS_VIP_BOOST_BIT || bit == METIS_VIP_BIG_BIT) {
				flags = READ_ONCE(p->metis_vip_flags);
				if (!(flags & (BIT(METIS_VIP_BOOST_BIT) | BIT(METIS_VIP_BIG_BIT))))
					WRITE_ONCE(p->metis_boost_expire, 0);
			}
		}
	}
	rcu_read_unlock();
}

void mi_metis_mark_pid_vip(pid_t pid, int bit, bool enable, unsigned int duration_ms)
{
	metis_mark_pid(pid, bit, enable, duration_ms);
}
EXPORT_SYMBOL_GPL(mi_metis_mark_pid_vip);

static int metis_parse_tids(const char *buf, int *out, int max_n)
{
	const char *p = buf;
	int count = 0;

	if (!buf || max_n <= 0)
		return 0;

	while (*p && count < max_n) {
		long val = 0;
		bool neg = false;
		bool has_digit = false;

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
			has_digit = true;
			if (val <= 100000000L)
				val = val * 10 + (*p - '0');
			p++;
		}

		if (has_digit) {
			if (neg)
				val = -val;
			out[count++] = (int)val;
		}
	}

	return count;
}

static int set_metis_persist_vip(const char *buf, const struct kernel_param *kp)
{
	int tids[METIS_MAX_VIP_TIDS];
	int n = metis_parse_tids(buf, tids, METIS_MAX_VIP_TIDS);
	int i;

	for (i = 0; i < n; i++) {
		if (tids[i] > 0) {
			metis_mark_pid(tids[i], METIS_VIP_PERSIST_BIT, true, 0);
			atomic64_inc(&stat_persist_vip);
		} else if (tids[i] < 0) {
			metis_mark_pid(-tids[i], METIS_VIP_PERSIST_BIT, false, 0);
		}
	}
	return 0;
}

static int get_metis_persist_vip(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE, "%lld\n",
			 (long long)atomic64_read(&stat_persist_vip));
}

static const struct kernel_param_ops ops_metis_persist_vip = {
	.set = set_metis_persist_vip,
	.get = get_metis_persist_vip,
};

static int set_metis_viptask(const char *buf, const struct kernel_param *kp)
{
	int tids[METIS_MAX_VIP_TIDS];
	pid_t old_tids[METIS_MAX_VIP_TIDS];
	pid_t new_tids[METIS_MAX_VIP_TIDS];
	int n = metis_parse_tids(buf, tids, METIS_MAX_VIP_TIDS);
	int old_cnt = 0, new_cnt = 0, i;
	unsigned long flags;

	for (i = 0; i < n && new_cnt < METIS_MAX_VIP_TIDS; i++) {
		if (tids[i] > 0)
			new_tids[new_cnt++] = tids[i];
	}

	spin_lock_irqsave(&vip_table_lock, flags);
	old_cnt = active_vip_count;
	if (old_cnt > 0)
		memcpy(old_tids, active_vip_tids, old_cnt * sizeof(pid_t));
	active_vip_count = new_cnt;
	if (new_cnt > 0)
		memcpy(active_vip_tids, new_tids, new_cnt * sizeof(pid_t));
	spin_unlock_irqrestore(&vip_table_lock, flags);

	for (i = 0; i < old_cnt; i++)
		metis_mark_pid(old_tids[i], METIS_VIP_STATIC_BIT, false, 0);

	for (i = 0; i < new_cnt; i++) {
		metis_mark_pid(new_tids[i], METIS_VIP_STATIC_BIT, true, 0);
		atomic64_inc(&stat_vip_set);
	}

	return 0;
}

static int get_metis_viptask(char *buf, const struct kernel_param *kp)
{
	pid_t cur[METIS_MAX_VIP_TIDS];
	int cnt, i, len = 0;
	unsigned long flags;

	spin_lock_irqsave(&vip_table_lock, flags);
	cnt = active_vip_count;
	if (cnt > 0)
		memcpy(cur, active_vip_tids, cnt * sizeof(pid_t));
	spin_unlock_irqrestore(&vip_table_lock, flags);

	for (i = 0; i < cnt && len < PAGE_SIZE - 16; i++)
		len += scnprintf(buf + len, PAGE_SIZE - len, "%s%d", i ? ":" : "", cur[i]);
	len += scnprintf(buf + len, PAGE_SIZE - len, "\n");
	return len;
}

static const struct kernel_param_ops ops_metis_viptask = {
	.set = set_metis_viptask,
	.get = get_metis_viptask,
};

static int set_metis_add_prio(const char *buf, const struct kernel_param *kp)
{
	int tids[METIS_MAX_VIP_TIDS];
	int n = metis_parse_tids(buf, tids, METIS_MAX_VIP_TIDS);
	int i;

	for (i = 0; i < n; i++) {
		if (tids[i] > 0) {
			metis_mark_pid(tids[i], METIS_VIP_STATIC_BIT, true, 0);
			atomic64_inc(&stat_vip_set);
		}
	}
	return 0;
}

static int set_metis_del_prio(const char *buf, const struct kernel_param *kp)
{
	int tids[METIS_MAX_VIP_TIDS];
	int n = metis_parse_tids(buf, tids, METIS_MAX_VIP_TIDS);
	int i;

	for (i = 0; i < n; i++) {
		if (tids[i] > 0)
			metis_mark_pid(tids[i], METIS_VIP_STATIC_BIT, false, 0);
	}
	return 0;
}

static int set_metis_add_enq(const char *buf, const struct kernel_param *kp)
{
	int tids[METIS_MAX_VIP_TIDS];
	int n = metis_parse_tids(buf, tids, METIS_MAX_VIP_TIDS);
	int i;

	for (i = 0; i < n; i++) {
		if (tids[i] > 0) {
			metis_mark_pid(tids[i], METIS_VIP_BOOST_BIT, true, 1500);
			atomic64_inc(&stat_vip_set);
		}
	}
	return 0;
}

static int set_metis_del_enq(const char *buf, const struct kernel_param *kp)
{
	int tids[METIS_MAX_VIP_TIDS];
	int n = metis_parse_tids(buf, tids, METIS_MAX_VIP_TIDS);
	int i;

	for (i = 0; i < n; i++) {
		if (tids[i] > 0)
			metis_mark_pid(tids[i], METIS_VIP_BOOST_BIT, false, 0);
	}
	return 0;
}

static int set_metis_add_lit(const char *buf, const struct kernel_param *kp)
{
	int tids[METIS_MAX_VIP_TIDS];
	int n = metis_parse_tids(buf, tids, METIS_MAX_VIP_TIDS);
	int i;

	for (i = 0; i < n; i++) {
		if (tids[i] > 0)
			metis_mark_pid(tids[i], METIS_VIP_LIT_BIT, true, 0);
	}
	return 0;
}

static int set_metis_del_lit(const char *buf, const struct kernel_param *kp)
{
	int tids[METIS_MAX_VIP_TIDS];
	int n = metis_parse_tids(buf, tids, METIS_MAX_VIP_TIDS);
	int i;

	for (i = 0; i < n; i++) {
		if (tids[i] > 0)
			metis_mark_pid(tids[i], METIS_VIP_LIT_BIT, false, 0);
	}
	return 0;
}

static int get_metis_zero(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE, "0\n");
}

static const struct kernel_param_ops ops_metis_add_prio = { .set = set_metis_add_prio, .get = get_metis_zero };
static const struct kernel_param_ops ops_metis_del_prio = { .set = set_metis_del_prio, .get = get_metis_zero };
static const struct kernel_param_ops ops_metis_add_enq = { .set = set_metis_add_enq, .get = get_metis_zero };
static const struct kernel_param_ops ops_metis_del_enq = { .set = set_metis_del_enq, .get = get_metis_zero };
static const struct kernel_param_ops ops_metis_add_lit = { .set = set_metis_add_lit, .get = get_metis_zero };
static const struct kernel_param_ops ops_metis_del_lit = { .set = set_metis_del_lit, .get = get_metis_zero };

static int set_metis_boost_task(const char *buf, const struct kernel_param *kp)
{
	int vals[4];
	int n = metis_parse_tids(buf, vals, 4);

	if (n >= 1) {
		int pid = vals[0];
		int ms = (n >= 2) ? vals[1] : 800;

		if (pid > 0 && ms > 0) {
			metis_mark_pid(pid, METIS_VIP_BOOST_BIT, true, (unsigned int)ms);
			atomic64_inc(&stat_vip_set);
		} else if (pid != 0) {
			metis_mark_pid(pid < 0 ? -pid : pid, METIS_VIP_BOOST_BIT, false, 0);
		}
	}
	return 0;
}

static const struct kernel_param_ops ops_metis_boost_task = {
	.set = set_metis_boost_task,
	.get = get_metis_zero,
};

static int set_metis_cold_start(const char *buf, const struct kernel_param *kp)
{
	int vals[4];
	int n = metis_parse_tids(buf, vals, 4);
	int prev = atomic_read(&cold_start_tgid);

	if (n >= 1 && vals[0] > 0) {
		if (prev > 0 && prev != vals[0])
			metis_mark_pid(prev, METIS_VIP_BIG_BIT, false, 0);
		atomic_set(&cold_start_tgid, vals[0]);
		metis_mark_pid(vals[0], METIS_VIP_BIG_BIT, true, 1500);
		cpu_boost_kick_high(200);
		atomic64_inc(&stat_cold_start);
	} else {
		if (prev > 0)
			metis_mark_pid(prev, METIS_VIP_BIG_BIT, false, 0);
		atomic_set(&cold_start_tgid, 0);
	}
	return 0;
}

static int get_metis_cold_start(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE, "%d\n", atomic_read(&cold_start_tgid));
}

static const struct kernel_param_ops ops_metis_cold_start = {
	.set = set_metis_cold_start,
	.get = get_metis_cold_start,
};

static int set_metis_wakeup_task(const char *buf, const struct kernel_param *kp)
{
	int tids[METIS_MAX_VIP_TIDS];
	int n = metis_parse_tids(buf, tids, METIS_MAX_VIP_TIDS);
	int i;

	for (i = 0; i < n; i++) {
		if (tids[i] > 0) {
			metis_mark_pid(tids[i], METIS_VIP_BIG_BIT, true, 800);
			atomic64_inc(&stat_vip_set);
		}
	}
	return 0;
}

static const struct kernel_param_ops ops_metis_wakeup_task = {
	.set = set_metis_wakeup_task,
	.get = get_metis_zero,
};

static int set_metis_motion_event(const char *buf, const struct kernel_param *kp)
{
	int vals[2];
	int n = metis_parse_tids(buf, vals, 2);

	if (n >= 1 && vals[0] == 0) {
		cpu_boost_kick((unsigned int)atomic_read(&mi_boost_duration_ms));
		atomic64_inc(&stat_touch_boost);
	}
	return 0;
}

static const struct kernel_param_ops ops_metis_motion_event = {
	.set = set_metis_motion_event,
	.get = get_metis_zero,
};

static int set_metis_boost_duration(const char *buf, const struct kernel_param *kp)
{
	int vals[2];

	if (metis_parse_tids(buf, vals, 2) >= 1)
		atomic_set(&mi_boost_duration_ms, clamp(vals[0], 20, 500));
	return 0;
}

static int get_metis_boost_duration(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE, "%d\n", atomic_read(&mi_boost_duration_ms));
}

static const struct kernel_param_ops ops_metis_boost_duration = {
	.set = set_metis_boost_duration,
	.get = get_metis_boost_duration,
};

static int set_metis_vip_link(const char *buf, const struct kernel_param *kp)
{
	int vals[2];

	if (metis_parse_tids(buf, vals, 2) >= 1)
		atomic_set(&metis_vip_link_enabled, vals[0] ? 1 : 0);
	return 0;
}

static int get_metis_vip_link(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE, "%d\n", atomic_read(&metis_vip_link_enabled));
}

static const struct kernel_param_ops ops_metis_vip_link = {
	.set = set_metis_vip_link,
	.get = get_metis_vip_link,
};

static int get_metis_version(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE, "%s\n", (const char *)kp->arg);
}

static const struct kernel_param_ops ops_metis_version = {
	.get = get_metis_version,
};

static int get_metis_stats(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE,
		"version=4.5 vip_set=%lld persist_vip=%lld binder_link=%lld "
		"preempt_hit=%lld big_place=%lld lock_inherit=%lld "
		"ioctl_boost=%lld ioctl_cluster=%lld "
		"ioctl_dynvip=%lld touch_boost=%lld cold_start=%lld\n",
		(long long)atomic64_read(&stat_vip_set),
		(long long)atomic64_read(&stat_persist_vip),
		(long long)atomic64_read(&metis_stat_binder_link),
		(long long)atomic64_read(&metis_stat_preempt_hit),
		(long long)atomic64_read(&metis_stat_big_place),
		(long long)atomic64_read(&metis_stat_lock_inherit),
		(long long)atomic64_read(&stat_ioctl_boost),
		(long long)atomic64_read(&stat_ioctl_cluster),
		(long long)atomic64_read(&stat_ioctl_dynvip),
		(long long)atomic64_read(&stat_touch_boost),
		(long long)atomic64_read(&stat_cold_start));
}

static const struct kernel_param_ops ops_metis_stats = {
	.get = get_metis_stats,
};

static int set_metis_store(const char *buf, const struct kernel_param *kp)
{
	struct metis_str_param *sp = kp->arg;
	unsigned long flags;
	size_t len;

	if (!sp || !buf)
		return 0;

	spin_lock_irqsave(&param_store_lock, flags);
	strscpy(sp->val, buf, METIS_PARAM_BUF_SZ);
	len = strlen(sp->val);
	while (len > 0 && (sp->val[len - 1] == '\n' || sp->val[len - 1] == '\r'))
		sp->val[--len] = '\0';
	spin_unlock_irqrestore(&param_store_lock, flags);
	return 0;
}

static int get_metis_store(char *buf, const struct kernel_param *kp)
{
	struct metis_str_param *sp = kp->arg;
	char tmp[METIS_PARAM_BUF_SZ];
	unsigned long flags;

	if (!sp)
		return 0;

	spin_lock_irqsave(&param_store_lock, flags);
	strscpy(tmp, sp->val, METIS_PARAM_BUF_SZ);
	spin_unlock_irqrestore(&param_store_lock, flags);
	return scnprintf(buf, PAGE_SIZE, "%s\n", tmp);
}

static const struct kernel_param_ops ops_metis_store = {
	.set = set_metis_store,
	.get = get_metis_store,
};

#define METIS_STORE_PARAM(_name, _init) \
	static struct metis_str_param store_##_name = { .val = _init }; \
	module_param_cb(_name, &ops_metis_store, &store_##_name, 0664)

static int set_metis_sserver_tgid(const char *buf, const struct kernel_param *kp)
{
	int vals[2];
	int prev = atomic_read(&sserver_tgid_val);

	if (metis_parse_tids(buf, vals, 2) >= 1) {
		if (prev > 0 && prev != vals[0])
			metis_mark_pid(prev, METIS_VIP_PERSIST_BIT, false, 0);
		if (vals[0] > 0) {
			atomic_set(&sserver_tgid_val, vals[0]);
			metis_mark_pid(vals[0], METIS_VIP_PERSIST_BIT, true, 0);
			atomic64_inc(&stat_persist_vip);
		} else {
			atomic_set(&sserver_tgid_val, 0);
		}
	}
	return 0;
}

static int get_metis_sserver_tgid(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE, "%d\n", atomic_read(&sserver_tgid_val));
}

static int set_metis_atomic_bool(const char *buf, const struct kernel_param *kp)
{
	atomic_t *flag = kp->arg;
	int vals[2];

	if (flag && metis_parse_tids(buf, vals, 2) >= 1)
		atomic_set(flag, vals[0] ? 1 : 0);
	return 0;
}

static int get_metis_atomic_bool(char *buf, const struct kernel_param *kp)
{
	atomic_t *flag = kp->arg;

	return scnprintf(buf, PAGE_SIZE, "%d\n", flag ? atomic_read(flag) : 0);
}

static int set_metis_speed_touch(const char *buf, const struct kernel_param *kp)
{
	int vals[2];

	/* Do not disable kernel input_boost_enable when HyperOS toggles speed_touch */
	if (metis_parse_tids(buf, vals, 2) >= 1)
		atomic_set(&metis_speed_touch_en, vals[0] ? 1 : 0);
	return 0;
}

static int get_metis_speed_touch(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE, "%d\n",
			 atomic_read(&metis_speed_touch_en));
}

static const struct kernel_param_ops ops_metis_sserver_tgid = {
	.set = set_metis_sserver_tgid,
	.get = get_metis_sserver_tgid,
};
static const struct kernel_param_ops ops_metis_atomic_bool = {
	.set = set_metis_atomic_bool,
	.get = get_metis_atomic_bool,
};
static const struct kernel_param_ops ops_metis_speed_touch = {
	.set = set_metis_speed_touch,
	.get = get_metis_speed_touch,
};

/* Functional HyperOS 4 Metis parameters */
module_param_cb(version, &ops_metis_version, metis_version_str, 0444);
module_param_cb(metis_stats, &ops_metis_stats, NULL, 0444);
module_param_cb(common_persist_vip_task, &ops_metis_persist_vip, NULL, 0664);
module_param_cb(mi_viptask, &ops_metis_viptask, NULL, 0664);
module_param_cb(metis_viptask, &ops_metis_viptask, NULL, 0664);
module_param_cb(add_mi_viptask_sched_priority, &ops_metis_add_prio, NULL, 0664);
module_param_cb(del_mi_viptask_sched_priority, &ops_metis_del_prio, NULL, 0664);
module_param_cb(add_mi_viptask_enqueue_boost, &ops_metis_add_enq, NULL, 0664);
module_param_cb(del_mi_viptask_enqueue_boost, &ops_metis_del_enq, NULL, 0664);
module_param_cb(add_mi_viptask_sched_lit_core, &ops_metis_add_lit, NULL, 0664);
module_param_cb(del_mi_viptask_sched_lit_core, &ops_metis_del_lit, NULL, 0664);
module_param_cb(boost_task, &ops_metis_boost_task, NULL, 0664);
module_param_cb(cold_start_app_tgid, &ops_metis_cold_start, NULL, 0664);
module_param_cb(metis_wakeup_task, &ops_metis_wakeup_task, NULL, 0664);
module_param_cb(trace_motion_event, &ops_metis_motion_event, NULL, 0664);
module_param_cb(mi_boost_duration, &ops_metis_boost_duration, NULL, 0664);
module_param_cb(vip_link_enable, &ops_metis_vip_link, NULL, 0664);
module_param_cb(sserver_tgid, &ops_metis_sserver_tgid, NULL, 0664);
module_param_cb(vip_link_async_binder, &ops_metis_atomic_bool, &metis_vip_async_binder_enabled, 0664);
module_param_cb(mi_fboost_enable, &ops_metis_atomic_bool, &metis_fboost_enabled, 0664);
module_param_cb(protect_cs, &ops_metis_atomic_bool, &metis_protect_cs_enabled, 0664);
module_param_cb(metis_wakeup_enable, &ops_metis_atomic_bool, &metis_wakeup_preempt_enabled, 0664);
module_param_cb(speed_touch_enable, &ops_metis_speed_touch, NULL, 0664);
module_param_cb(force_viptask_select_rq, &ops_metis_atomic_bool, &metis_force_select_rq_enabled, 0664);

/* Stored compatibility HyperOS 4 parameters */
METIS_STORE_PARAM(mi_freq_enable, "1");
METIS_STORE_PARAM(mi_link_enable, "1");
METIS_STORE_PARAM(mi_switch_enable, "1");
METIS_STORE_PARAM(mpc_fboost_enable, "0");
METIS_STORE_PARAM(is_break_enable, "0");
METIS_STORE_PARAM(thermal_break_enable, "0");
METIS_STORE_PARAM(mi_viptask_balance, "1");
METIS_STORE_PARAM(metis_schlat_enable, "1");
METIS_STORE_PARAM(metis_schlat_monitor, "0");
METIS_STORE_PARAM(force_cluster_sched_enable, "0");
METIS_STORE_PARAM(force_forbidden_walt_lb, "0");
METIS_STORE_PARAM(limit_bgtask_sched, "0");
METIS_STORE_PARAM(in_perf_mod, "0");
METIS_STORE_PARAM(fperiod, "0");
METIS_STORE_PARAM(rt_binder_client, "0");
METIS_STORE_PARAM(buffer_tx_count, "0");
METIS_STORE_PARAM(mi_lock_blocked_pid, "0");
METIS_STORE_PARAM(min_cluster_freqs, "");
METIS_STORE_PARAM(user_min_freq, "");
METIS_STORE_PARAM(vip_prefer_freq, "");
METIS_STORE_PARAM(ip_prefer_cluster, "");
METIS_STORE_PARAM(render_prefer_cluster, "");
METIS_STORE_PARAM(stask_prefer_cluster, "");
METIS_STORE_PARAM(flt_enable_other, "0");

static int metis_open(struct inode *inode, struct file *file)
{
	return 0;
}

static int metis_release(struct inode *ignored, struct file *file)
{
	return 0;
}

static int metis_mmap(struct file *file, struct vm_area_struct *vma)
{
	return 0;
}

static long metis_ioctl(struct file *fp, unsigned int cmd,
			unsigned long arg)
{
	struct metis_boost_req req;

	switch (cmd) {
	case METIS_IOCTL_BOOST_ACTION:
		cpu_boost_kick((unsigned int)atomic_read(&mi_boost_duration_ms));
		atomic64_inc(&stat_ioctl_boost);
		return 0;

	case METIS_IOCTL_DYN_VIP:
		if (arg == 0) {
			cpu_boost_kick(50);
			atomic64_inc(&stat_touch_boost);
			return 0;
		}
		if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
			return -EFAULT;
		if (req.pid > 0 && req.time_ms > 0)
			metis_mark_pid(req.pid, METIS_VIP_BOOST_BIT, true,
				       min((unsigned int)req.time_ms, 3000U));
		else if (req.pid > 0)
			metis_mark_pid(req.pid, METIS_VIP_BOOST_BIT, false, 0);
		atomic64_inc(&stat_ioctl_dynvip);
		return 0;

	case METIS_IOCTL_BOOST_TASK:
		if (!arg)
			return 0;
		if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
			return -EFAULT;
		if (req.pid > 0 && req.time_ms > 0)
			metis_mark_pid(req.pid, METIS_VIP_BOOST_BIT, true,
				       min((unsigned int)req.time_ms, 3000U));
		else if (req.pid > 0)
			metis_mark_pid(req.pid, METIS_VIP_BOOST_BIT, false, 0);
		atomic64_inc(&stat_ioctl_boost);
		return 0;

	case METIS_IOCTL_CLUSTER_START:
		if (!arg)
			return 0;
		if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
			return -EFAULT;
		if (req.pid > 0) {
			unsigned int ms = (req.time_ms > 0) ?
				min((unsigned int)req.time_ms, 3000U) : 1000U;
			metis_mark_pid(req.pid, METIS_VIP_BIG_BIT, true, ms);
			metis_mark_pid(req.pid, METIS_VIP_BOOST_BIT, true, ms);
		}
		atomic64_inc(&stat_ioctl_cluster);
		return 0;

	case METIS_IOCTL_CLUSTER_END:
		if (!arg)
			return 0;
		if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
			return -EFAULT;
		if (req.pid > 0) {
			metis_mark_pid(req.pid, METIS_VIP_BIG_BIT, false, 0);
			metis_mark_pid(req.pid, METIS_VIP_BOOST_BIT, false, 0);
		}
		atomic64_inc(&stat_ioctl_cluster);
		return 0;

	default:
		if (_IOC_TYPE(cmd) == 'U' && _IOC_SIZE(cmd) == sizeof(req) && arg != 0) {
			if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
				return -EFAULT;
			if (req.pid > 0 && req.time_ms > 0)
				metis_mark_pid(req.pid, METIS_VIP_BOOST_BIT, true,
					       min((unsigned int)req.time_ms, 3000U));
			else if (req.pid > 0)
				metis_mark_pid(req.pid, METIS_VIP_BOOST_BIT, false, 0);
			atomic64_inc(&stat_ioctl_dynvip);
		}
		return 0;
	}
}

static const struct file_operations metis_fops = {
	.owner = THIS_MODULE,
	.open = metis_open,
	.release = metis_release,
	.mmap = metis_mmap,
	.unlocked_ioctl = metis_ioctl,
	.compat_ioctl = metis_ioctl,
};

static struct miscdevice metis_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "metis",
	.fops = &metis_fops,
	.mode = 0666,
};

static void metis_input_event(struct input_handle *handle,
			      unsigned int type, unsigned int code, int value)
{
	if (!READ_ONCE(input_boost_enable))
		return;

	if (type == EV_ABS &&
	    ((code == ABS_MT_TRACKING_ID && value >= 0) ||
	     code == ABS_MT_POSITION_X)) {
		unsigned int dur = atomic_read(&metis_speed_touch_en) ? 90U : 80U;

		if (metis_kick_boost(dur, 1))
			atomic64_inc(&stat_touch_boost);
	} else if (type == EV_KEY && code == KEY_POWER && value == 1) {
		cpu_boost_kick_high(250);
	}
}

static int metis_input_connect(struct input_handler *handler,
			       struct input_dev *dev,
			       const struct input_device_id *id)
{
	struct input_handle *handle;
	int err;

	if (!test_bit(ABS_MT_POSITION_X, dev->absbit) &&
	    !test_bit(KEY_POWER, dev->keybit))
		return -ENODEV;

	handle = kzalloc(sizeof(*handle), GFP_KERNEL);
	if (!handle)
		return -ENOMEM;

	handle->dev = dev;
	handle->handler = handler;
	handle->name = "metis_boost";

	err = input_register_handle(handle);
	if (err)
		goto err_free;

	err = input_open_device(handle);
	if (err)
		goto err_unreg;

	return 0;

err_unreg:
	input_unregister_handle(handle);
err_free:
	kfree(handle);
	return err;
}

static void metis_input_disconnect(struct input_handle *handle)
{
	input_close_device(handle);
	input_unregister_handle(handle);
	kfree(handle);
}

static const struct input_device_id metis_input_ids[] = {
	{
		.flags = INPUT_DEVICE_ID_MATCH_EVBIT |
			 INPUT_DEVICE_ID_MATCH_ABSBIT,
		.evbit = { BIT_MASK(EV_ABS) },
		.absbit = { [BIT_WORD(ABS_MT_POSITION_X)] =
				BIT_MASK(ABS_MT_POSITION_X) },
	},
	{
		.flags = INPUT_DEVICE_ID_MATCH_EVBIT |
			 INPUT_DEVICE_ID_MATCH_KEYBIT,
		.evbit = { BIT_MASK(EV_KEY) },
		.keybit = { [BIT_WORD(KEY_POWER)] = BIT_MASK(KEY_POWER) },
	},
	{ },
};

static struct input_handler metis_input_handler = {
	.event		= metis_input_event,
	.connect	= metis_input_connect,
	.disconnect	= metis_input_disconnect,
	.name		= "metis_boost",
	.id_table	= metis_input_ids,
};

static int __init xiaomi_metis_init(void)
{
	int err;

	INIT_WORK(&metis_boost_work, metis_boost_work_fn);
	INIT_DELAYED_WORK(&metis_unboost_work, metis_unboost_work_fn);
	metis_boost_wq = alloc_workqueue("metis_boost_wq",
					 WQ_HIGHPRI | WQ_UNBOUND, 1);
	if (!metis_boost_wq)
		return -ENOMEM;

	err = input_register_handler(&metis_input_handler);
	if (err)
		pr_warn("metis: input handler register failed: %d\n", err);

	return misc_register(&metis_misc);
}
late_initcall(xiaomi_metis_init);

MODULE_LICENSE("GPL");

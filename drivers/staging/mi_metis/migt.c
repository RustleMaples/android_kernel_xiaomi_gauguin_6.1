// SPDX-License-Identifier: GPL-2.0
/*
 * Xiaomi MiGT (Mi Game Turbo) bridge for HyperOS 4 on SM7225 (lagoon).
 * Exposes /sys/module/migt/parameters/* backed by real Metis VIP and
 * UID cluster affinity tables used by init.target.rc and miui-services.jar.
 */
#include <linux/init.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/ctype.h>
#include <linux/atomic.h>
#include <linux/mi_metis.h>

#define MIGT_MAX_AFFINITY_UIDS	32
#define MIGT_PARAM_BUF_SZ	64

struct migt_uid_entry {
	uid_t uid;
	u8 pref; /* 0 = none, 1 = Silver (little), 2 = Gold (big) */
};

struct migt_str_param {
	char val[MIGT_PARAM_BUF_SZ];
};

static DEFINE_SPINLOCK(migt_uid_lock);
static struct migt_uid_entry migt_uid_table[MIGT_MAX_AFFINITY_UIDS];
static int migt_uid_count;

static DEFINE_SPINLOCK(migt_store_lock);
static atomic_t migt_frame_boost_en = ATOMIC_INIT(1);
static char migt_version_str[] = "4.0";

int mi_metis_uid_cluster_pref(uid_t uid)
{
	unsigned long flags;
	int i, pref = 0;

	if (unlikely(READ_ONCE(migt_uid_count) == 0))
		return 0;

	spin_lock_irqsave(&migt_uid_lock, flags);
	for (i = 0; i < migt_uid_count; i++) {
		if (migt_uid_table[i].uid == uid) {
			pref = migt_uid_table[i].pref;
			break;
		}
	}
	spin_unlock_irqrestore(&migt_uid_lock, flags);
	return pref;
}
EXPORT_SYMBOL_GPL(mi_metis_uid_cluster_pref);

static int migt_parse_ints(const char *buf, int *out, int max_n)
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

		if (has_digit)
			out[count++] = (int)(neg ? -val : val);
	}
	return count;
}

static void migt_uid_update(uid_t uid, u8 pref, bool add)
{
	unsigned long flags;
	int i;

	if (uid == 0)
		return;

	spin_lock_irqsave(&migt_uid_lock, flags);
	for (i = 0; i < migt_uid_count; i++) {
		if (migt_uid_table[i].uid == uid) {
			if (add) {
				migt_uid_table[i].pref = pref;
			} else {
				migt_uid_table[i] = migt_uid_table[migt_uid_count - 1];
				migt_uid_count--;
			}
			spin_unlock_irqrestore(&migt_uid_lock, flags);
			return;
		}
	}
	if (add && migt_uid_count < MIGT_MAX_AFFINITY_UIDS) {
		migt_uid_table[migt_uid_count].uid = uid;
		migt_uid_table[migt_uid_count].pref = pref;
		migt_uid_count++;
	}
	spin_unlock_irqrestore(&migt_uid_lock, flags);
}

static int migt_set_uid_list(const char *buf, u8 pref, bool add)
{
	int vals[MIGT_MAX_AFFINITY_UIDS];
	int n = migt_parse_ints(buf, vals, MIGT_MAX_AFFINITY_UIDS);
	int i;

	for (i = 0; i < n; i++) {
		if (vals[i] > 0)
			migt_uid_update((uid_t)vals[i], pref, add);
	}
	return 0;
}

static int migt_get_uid_list(char *buf, u8 pref)
{
	unsigned long flags;
	int i, len = 0;

	spin_lock_irqsave(&migt_uid_lock, flags);
	for (i = 0; i < migt_uid_count && len < PAGE_SIZE - 16; i++) {
		if (migt_uid_table[i].pref == pref)
			len += scnprintf(buf + len, PAGE_SIZE - len, "%s%u",
					 len ? "," : "", migt_uid_table[i].uid);
	}
	spin_unlock_irqrestore(&migt_uid_lock, flags);
	len += scnprintf(buf + len, PAGE_SIZE - len, "\n");
	return len;
}

static int set_add_lclus(const char *buf, const struct kernel_param *kp)
{
	return migt_set_uid_list(buf, 1, true);
}
static int set_del_lclus(const char *buf, const struct kernel_param *kp)
{
	return migt_set_uid_list(buf, 1, false);
}
static int get_lclus(char *buf, const struct kernel_param *kp)
{
	return migt_get_uid_list(buf, 1);
}

/* SM7225 is 2-cluster (6 Silver + 2 Gold): map both mclus and bclus to Gold */
static int set_add_mclus(const char *buf, const struct kernel_param *kp)
{
	return migt_set_uid_list(buf, 2, true);
}
static int set_del_mclus(const char *buf, const struct kernel_param *kp)
{
	return migt_set_uid_list(buf, 2, false);
}
static int set_add_bclus(const char *buf, const struct kernel_param *kp)
{
	return migt_set_uid_list(buf, 2, true);
}
static int set_del_bclus(const char *buf, const struct kernel_param *kp)
{
	return migt_set_uid_list(buf, 2, false);
}
static int get_bclus(char *buf, const struct kernel_param *kp)
{
	return migt_get_uid_list(buf, 2);
}

static int set_reset_clus(const char *buf, const struct kernel_param *kp)
{
	unsigned long flags;

	spin_lock_irqsave(&migt_uid_lock, flags);
	migt_uid_count = 0;
	spin_unlock_irqrestore(&migt_uid_lock, flags);
	return 0;
}

static int get_migt_zero(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE, "0\n");
}

static int set_migt_viptask(const char *buf, const struct kernel_param *kp)
{
	int tids[MIGT_MAX_AFFINITY_UIDS];
	int n = migt_parse_ints(buf, tids, MIGT_MAX_AFFINITY_UIDS);
	int i;

	for (i = 0; i < n; i++) {
		if (tids[i] > 0)
			mi_metis_mark_pid_vip(tids[i], METIS_VIP_STATIC_BIT,
					      true, 0);
		else if (tids[i] < 0)
			mi_metis_mark_pid_vip(-tids[i], METIS_VIP_STATIC_BIT,
					      false, 0);
	}
	return 0;
}

static int set_frame_boost_enable(const char *buf, const struct kernel_param *kp)
{
	int vals[2];

	if (migt_parse_ints(buf, vals, 2) >= 1) {
		atomic_set(&migt_frame_boost_en, vals[0] ? 1 : 0);
		if (vals[0])
			cpu_boost_kick(80);
	}
	return 0;
}

static int get_frame_boost_enable(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE, "%d\n", atomic_read(&migt_frame_boost_en));
}

static int get_migt_version(char *buf, const struct kernel_param *kp)
{
	return scnprintf(buf, PAGE_SIZE, "%s\n", (const char *)kp->arg);
}

static int set_migt_store(const char *buf, const struct kernel_param *kp)
{
	struct migt_str_param *sp = kp->arg;
	unsigned long flags;
	size_t len;

	if (!sp || !buf)
		return 0;

	spin_lock_irqsave(&migt_store_lock, flags);
	strscpy(sp->val, buf, MIGT_PARAM_BUF_SZ);
	len = strlen(sp->val);
	while (len > 0 && (sp->val[len - 1] == '\n' || sp->val[len - 1] == '\r'))
		sp->val[--len] = '\0';
	spin_unlock_irqrestore(&migt_store_lock, flags);
	return 0;
}

static int get_migt_store(char *buf, const struct kernel_param *kp)
{
	struct migt_str_param *sp = kp->arg;
	char tmp[MIGT_PARAM_BUF_SZ];
	unsigned long flags;

	if (!sp)
		return 0;

	spin_lock_irqsave(&migt_store_lock, flags);
	strscpy(tmp, sp->val, MIGT_PARAM_BUF_SZ);
	spin_unlock_irqrestore(&migt_store_lock, flags);
	return scnprintf(buf, PAGE_SIZE, "%s\n", tmp);
}

static const struct kernel_param_ops ops_add_lclus = { .set = set_add_lclus, .get = get_lclus };
static const struct kernel_param_ops ops_del_lclus = { .set = set_del_lclus, .get = get_lclus };
static const struct kernel_param_ops ops_add_mclus = { .set = set_add_mclus, .get = get_bclus };
static const struct kernel_param_ops ops_del_mclus = { .set = set_del_mclus, .get = get_bclus };
static const struct kernel_param_ops ops_add_bclus = { .set = set_add_bclus, .get = get_bclus };
static const struct kernel_param_ops ops_del_bclus = { .set = set_del_bclus, .get = get_bclus };
static const struct kernel_param_ops ops_reset_clus = { .set = set_reset_clus, .get = get_migt_zero };
static const struct kernel_param_ops ops_migt_viptask = { .set = set_migt_viptask, .get = get_migt_zero };
static const struct kernel_param_ops ops_frame_boost = { .set = set_frame_boost_enable, .get = get_frame_boost_enable };
static const struct kernel_param_ops ops_migt_version = { .get = get_migt_version };
static const struct kernel_param_ops ops_migt_store = { .set = set_migt_store, .get = get_migt_store };

#define MIGT_STORE_PARAM(_name, _init) \
	static struct migt_str_param migt_store_##_name = { .val = _init }; \
	module_param_cb(_name, &ops_migt_store, &migt_store_##_name, 0664)

/* Functional MiGT bridge parameters */
module_param_cb(version, &ops_migt_version, migt_version_str, 0444);
module_param_cb(mi_viptask, &ops_migt_viptask, NULL, 0664);
module_param_cb(frame_boost_enable, &ops_frame_boost, NULL, 0664);
module_param_cb(add_lclus_affinity_uidlist, &ops_add_lclus, NULL, 0664);
module_param_cb(del_lclus_affinity_uidlist, &ops_del_lclus, NULL, 0664);
module_param_cb(add_mclus_affinity_uidlist, &ops_add_mclus, NULL, 0664);
module_param_cb(del_mclus_affinity_uidlist, &ops_del_mclus, NULL, 0664);
module_param_cb(add_bclus_affinity_uidlist, &ops_add_bclus, NULL, 0664);
module_param_cb(del_bclus_affinity_uidlist, &ops_del_bclus, NULL, 0664);
module_param_cb(reset_clus_affinity_uidlist, &ops_reset_clus, NULL, 0664);

/* Stored compatibility HyperOS 4 MiGT parameters */
MIGT_STORE_PARAM(up_thresh_margin, "0");
MIGT_STORE_PARAM(down_thresh_margin, "0");
MIGT_STORE_PARAM(target_delta, "0");
MIGT_STORE_PARAM(flw_enable, "0");
MIGT_STORE_PARAM(flw_freq_enable, "0");
MIGT_STORE_PARAM(flw_debug, "0");
MIGT_STORE_PARAM(flt_target_fps, "0");
MIGT_STORE_PARAM(flt_target_delta, "1610");
MIGT_STORE_PARAM(flt_low_freq, "902400,844800,499200,902400");
MIGT_STORE_PARAM(flt_choose_avg_num, "2,2,2,2");
MIGT_STORE_PARAM(flt_frame_divisor, "100");
MIGT_STORE_PARAM(flt_in_frame_up_margin, "0");
MIGT_STORE_PARAM(flt_in_frame_down_margin, "20");
MIGT_STORE_PARAM(flt_preboost_gamemode, "0");
MIGT_STORE_PARAM(choose_load_policy, "0");
MIGT_STORE_PARAM(choose_wake_state, "0");

MODULE_LICENSE("GPL");

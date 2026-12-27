/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _GAUGUIN_AUDIO_6_1_COMPAT_H_
#define _GAUGUIN_AUDIO_6_1_COMPAT_H_

#include <linux/types.h>
#include <linux/time64.h>
#include <linux/ktime.h>

#ifndef _GAUGUIN_AUDIO_TIMEVAL_COMPAT
#define _GAUGUIN_AUDIO_TIMEVAL_COMPAT
struct audio_compat_timeval {
	s64 tv_sec;
	s64 tv_usec;
};
#define timeval audio_compat_timeval
#endif

#ifndef devm_ioremap_nocache
#define devm_ioremap_nocache devm_ioremap
#endif

#define snd_soc_component_read32(comp, reg) snd_soc_component_read((comp), (reg))

#ifndef SOUNDWIRE_NAME_SIZE
#define SOUNDWIRE_NAME_SIZE	32
#define SOUNDWIRE_MODULE_PREFIX "swr:"
struct swr_device_id {
	char name[SOUNDWIRE_NAME_SIZE];
	kernel_ulong_t driver_data;
};
#endif

#ifndef PM_QOS_DEFAULT_VALUE
#define PM_QOS_DEFAULT_VALUE		(-1)
#endif
#ifndef PM_QOS_CPU_DMA_LATENCY
#define PM_QOS_CPU_DMA_LATENCY		1
#endif
#define pm_qos_add_request(req, cls, val) cpu_latency_qos_add_request((req), (val))
#define pm_qos_update_request(req, val) cpu_latency_qos_update_request((req), (val))
#define pm_qos_remove_request(req) cpu_latency_qos_remove_request((req))
#define pm_qos_request_active(req) cpu_latency_qos_request_active((req))
static inline s32 msm_cpuidle_get_deep_idle_latency(void) { return 100; }

#endif /* _GAUGUIN_AUDIO_6_1_COMPAT_H_ */

/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _GAUGUIN_AUDIO_6_1_COMPAT_H_
#define _GAUGUIN_AUDIO_6_1_COMPAT_H_

#include <linux/types.h>
#include <linux/time64.h>
#include <linux/ktime.h>
#include <linux/compat.h>
#include <linux/slab.h>
#include <linux/errno.h>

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

#ifndef kzfree
#define kzfree kfree_sensitive
#endif

#ifndef VERIFY_WRITE
#define VERIFY_WRITE 1
#endif

#ifndef PCM_RUNTIME_CHECK
#define PCM_RUNTIME_CHECK(sub) snd_BUG_ON(!(sub) || !(sub)->runtime)
#endif

#ifndef SND_JACK_UNSUPPORTED
#define SND_JACK_OC_HPHL 0x0040
#define SND_JACK_OC_HPHR 0x0080
#define SND_JACK_UNSUPPORTED 0x0100
#endif

struct swr_device;
struct regmap;
struct regmap_config;
struct lock_class_key;
struct regmap *__devm_regmap_init_swr(struct swr_device *dev,
				      const struct regmap_config *config,
				      struct lock_class_key *lock_key,
				      const char *lock_name);
#ifndef devm_regmap_init_swr
#define devm_regmap_init_swr(swr, config) \
	__regmap_lockdep_wrapper(__devm_regmap_init_swr, #config, swr, config)
#endif

#ifndef SNDRV_HWDEP_IFACE_AUDIO_BE
#define SNDRV_HWDEP_IFACE_AUDIO_BE 25
#define SNDRV_HWDEP_IFACE_AUDIO_CODEC 26
#endif

#define snd_soc_component_read32(comp, reg) snd_soc_component_read((comp), (reg))

#ifndef SND_SOC_DAPM_MICBIAS_E
#define SND_SOC_DAPM_MICBIAS_E(wname, wreg, wshift, winvert, wevent, wflags) \
{	.id = snd_soc_dapm_micbias, .name = wname, \
	SND_SOC_DAPM_INIT_REG_VAL(wreg, wshift, winvert), \
	.kcontrol_news = NULL, .num_kcontrols = 0, \
	.event = wevent, .event_flags = wflags}
#endif

#ifndef SOUNDWIRE_NAME_SIZE
#define SOUNDWIRE_NAME_SIZE	32
#define SOUNDWIRE_MODULE_PREFIX "swr:"
struct swr_device_id {
	char name[SOUNDWIRE_NAME_SIZE];
	unsigned long driver_data;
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

/* QTI 4.19 ALSA PCM volume/usr control compat stubs */
struct snd_pcm;
struct snd_kcontrol;
struct snd_pcm_volume_elem {
	int volume;
};
struct snd_pcm_volume {
	struct snd_pcm *pcm;
	int stream;
	struct snd_kcontrol *kctl;
	const struct snd_pcm_volume_elem *volume;
	int max_length;
	void *private_data;
};
static inline int snd_pcm_add_volume_ctls(struct snd_pcm *pcm, int stream,
					  const struct snd_pcm_volume_elem *volume,
					  int max_length,
					  unsigned long private_value,
					  struct snd_pcm_volume **info_ret)
{
	if (info_ret)
		*info_ret = NULL;
	return 0;
}

struct snd_pcm_usr_elem {
	int val[128];
};
struct snd_pcm_usr {
	struct snd_pcm *pcm;
	int stream;
	struct snd_kcontrol *kctl;
	const struct snd_pcm_usr_elem *usr;
	int max_length;
	void *private_data;
};
static inline int snd_pcm_add_usr_ctls(struct snd_pcm *pcm, int stream,
				       const struct snd_pcm_usr_elem *usr,
				       int max_length, int max_control_str_len,
				       unsigned long private_value,
				       struct snd_pcm_usr **info_ret)
{
	if (info_ret)
		*info_ret = NULL;
	return 0;
}

struct snd_soc_card;
static inline void snd_soc_card_change_online_state(struct snd_soc_card *card,
						    int online)
{
}

#endif /* _GAUGUIN_AUDIO_6_1_COMPAT_H_ */

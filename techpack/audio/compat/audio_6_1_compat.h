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

#endif /* _GAUGUIN_AUDIO_6_1_COMPAT_H_ */

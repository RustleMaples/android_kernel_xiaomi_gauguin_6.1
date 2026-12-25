#ifndef _COMPAT_LINUX_MSM_BUS_H
#define _COMPAT_LINUX_MSM_BUS_H

#include <linux/types.h>
#include <linux/device.h>

struct msm_bus_paths {
	int num_paths;
	void *vectors;
};

struct msm_bus_scale_pdata {
	struct msm_bus_paths *usecase;
	int num_usecases;
	const char *name;
	unsigned int active_only;
};

struct msm_bus_client_handle;

static inline struct msm_bus_client_handle *
msm_bus_scale_register(u32 mas, u32 slv, char *name, bool active_only)
{
	return NULL;
}

static inline void msm_bus_scale_unregister(struct msm_bus_client_handle *cl)
{
}

static inline int msm_bus_scale_update_bw(struct msm_bus_client_handle *cl,
					  u64 ab, u64 ib)
{
	return 0;
}

#endif

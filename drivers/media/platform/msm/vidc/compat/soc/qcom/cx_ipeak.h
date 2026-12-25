#ifndef _COMPAT_SOC_QCOM_CX_IPEAK_H
#define _COMPAT_SOC_QCOM_CX_IPEAK_H

#include <linux/device.h>

struct cx_ipeak_client;

static inline struct cx_ipeak_client *cx_ipeak_register(struct device_node *np,
							const char *client_name)
{
	return NULL;
}

static inline void cx_ipeak_unregister(struct cx_ipeak_client *client)
{
}

static inline int cx_ipeak_update(struct cx_ipeak_client *client, bool vote)
{
	return 0;
}

#endif

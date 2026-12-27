#ifndef _AC_SOC_QCOM_RAMDUMP_H
#define _AC_SOC_QCOM_RAMDUMP_H
#include <linux/types.h>
struct device;
struct ramdump_segment {
	unsigned long address;
	void *v_address;
	unsigned long size;
};
static inline void *create_ramdump_device(const char *name, struct device *dev)
{
	return NULL;
}
static inline void destroy_ramdump_device(void *rd_dev) {}
static inline int do_ramdump(void *rd_dev, struct ramdump_segment *segs, int n)
{
	return 0;
}
#endif

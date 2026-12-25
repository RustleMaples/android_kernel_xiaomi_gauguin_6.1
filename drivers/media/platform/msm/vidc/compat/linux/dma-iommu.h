#ifndef _COMPAT_LINUX_DMA_IOMMU_H
#define _COMPAT_LINUX_DMA_IOMMU_H
struct device;
static inline void iommu_dma_enable_best_fit_algo(struct device *dev) {}
#endif

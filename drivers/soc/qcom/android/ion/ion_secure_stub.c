// SPDX-License-Identifier: GPL-2.0
/*
 * Stubs for the secure system-heap paths when only the SYSTEM and DMA
 * (qseecom) ION heaps are built.
 */

#include <linux/err.h>
#include "ion_system_secure_heap.h"

int ion_system_secure_heap_prefetch(struct ion_heap *heap, void *data)
{
	return 0;
}

int ion_system_secure_heap_drain(struct ion_heap *heap, void *data)
{
	return 0;
}

struct page *alloc_from_secure_pool_order(struct ion_system_heap *heap,
					  struct ion_buffer *buffer,
					  unsigned long order)
{
	return ERR_PTR(-ENOMEM);
}

struct page *split_page_from_secure_pool(struct ion_system_heap *heap,
					 struct ion_buffer *buffer)
{
	return ERR_PTR(-ENOMEM);
}

int ion_secure_page_pool_shrink(struct ion_system_heap *sys_heap,
				int vmid, int order_idx, int nr_to_scan)
{
	return 0;
}

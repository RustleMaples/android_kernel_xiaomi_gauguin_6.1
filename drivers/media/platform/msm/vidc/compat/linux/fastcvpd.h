#ifndef _COMPAT_LINUX_FASTCVPD_H
#define _COMPAT_LINUX_FASTCVPD_H
#include <linux/errno.h>
#include <linux/types.h>
static inline int fastcvpd_video_send_cmd_hfi_queue(phys_addr_t *phys_addr, u32 size) { return -ENODEV; }
static inline int fastcvpd_video_suspend(u32 flags) { return 0; }
static inline int fastcvpd_video_resume(u32 flags) { return 0; }
static inline int fastcvpd_video_shutdown(u32 flags) { return 0; }
#endif

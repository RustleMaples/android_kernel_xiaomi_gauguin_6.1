# SPDX-License-Identifier: GPL-2.0-only

subdir-ccflags-y += \
	-I$(srctree)/techpack/camera/include/uapi \
	-I$(srctree)/techpack/camera/include \
	-include $(srctree)/techpack/camera/config/litocameraconf.h \
	-Wno-error

obj-$(CONFIG_SPECTRA_CAMERA) += drivers/

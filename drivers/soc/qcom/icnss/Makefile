ccflags-y += -I$(srctree)/drivers/soc/qcom/icnss/compat \
	     -I$(srctree)/drivers/soc/qcom/icnss \
	     -Wno-unused-function \
	     -Wno-unused-variable \
	     -Wno-implicit-fallthrough

obj-$(CONFIG_ICNSS) += msm_icnss.o
msm_icnss-y := icnss.o
msm_icnss-$(CONFIG_ICNSS_QMI) += icnss_qmi.o wlan_firmware_service_v01.o

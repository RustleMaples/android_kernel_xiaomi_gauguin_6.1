// SPDX-License-Identifier: GPL-2.0
// Copyright (c) 2017-18 Linaro Limited

#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/reboot.h>
#include <linux/reboot-mode.h>
#include <linux/regmap.h>
#include <linux/io.h>

#define PON_SOFT_RB_SPARE		0x8f

#define GEN1_REASON_SHIFT		2
#define GEN2_REASON_SHIFT		1

struct pm8916_pon {
	struct device *dev;
	struct regmap *regmap;
	u32 baseaddr;
	struct reboot_mode_driver reboot_mode;
	long reason_shift;
};

static int pm8916_reboot_mode_write(struct reboot_mode_driver *reboot,
				    unsigned int magic)
{
	struct pm8916_pon *pon = container_of
			(reboot, struct pm8916_pon, reboot_mode);
	int ret;

	ret = regmap_update_bits(pon->regmap,
				 pon->baseaddr + PON_SOFT_RB_SPARE,
				 GENMASK(7, pon->reason_shift),
				 magic << pon->reason_shift);
	if (ret < 0)
		dev_err(pon->dev, "update reboot mode bits failed\n");

	/* Also write Xiaomi/QCOM IMEM restart_reason (0x146aa65c) for ABL */
	{
		void __iomem *imem_reason = ioremap(0x146aa65c, 4);
		if (imem_reason) {
			u32 imem_val = 0x77665501;
			if (magic == 0x2 || magic == 0x1) {
				unsigned int r5a = 0, r5b = 0, r8f = 0;

				imem_val = (magic == 0x2) ? 0x77665500 : 0x77665502;
				reboot_mode = REBOOT_WARM;
				/* Match 4.19 qpnp_pon_reset_config(): disable RESET_EN, wait 500us, set WARM_RESET, re-enable */
				regmap_update_bits(pon->regmap, pon->baseaddr + 0x5b, BIT(7), 0);
				udelay(500);
				regmap_update_bits(pon->regmap, pon->baseaddr + 0x5a, 0x0f, 0x01);
				regmap_update_bits(pon->regmap, pon->baseaddr + 0x5b, BIT(7), BIT(7));
				regmap_read(pon->regmap, pon->baseaddr + 0x5a, &r5a);
				regmap_read(pon->regmap, pon->baseaddr + 0x5b, &r5b);
				regmap_read(pon->regmap, pon->baseaddr + PON_SOFT_RB_SPARE, &r8f);
				dev_info(pon->dev, "qcom-pon: mode_write magic=0x%x imem=0x%x 5a=0x%x 5b=0x%x 8f=0x%x\n",
					 magic, imem_val, r5a, r5b, r8f);
			} else {
				dev_info(pon->dev, "qcom-pon: mode_write magic=0x%x imem=0x%x\n", magic, imem_val);
			}
			writel_relaxed(imem_val, imem_reason);
			__iowmb();
			iounmap(imem_reason);
		}
	}

	return ret;
}

static int pm8916_pon_probe(struct platform_device *pdev)
{
	struct pm8916_pon *pon;
	int error;

	pon = devm_kzalloc(&pdev->dev, sizeof(*pon), GFP_KERNEL);
	if (!pon)
		return -ENOMEM;

	pon->dev = &pdev->dev;

	pon->regmap = dev_get_regmap(pdev->dev.parent, NULL);
	if (!pon->regmap) {
		dev_err(&pdev->dev, "failed to locate regmap\n");
		return -ENODEV;
	}

	error = of_property_read_u32(pdev->dev.of_node, "reg",
				     &pon->baseaddr);
	if (error)
		return error;

	pon->reboot_mode.dev = &pdev->dev;
	pon->reason_shift = (long)of_device_get_match_data(&pdev->dev);
	pon->reboot_mode.write = pm8916_reboot_mode_write;
	error = devm_reboot_mode_register(&pdev->dev, &pon->reboot_mode);
	if (error) {
		dev_err(&pdev->dev, "can't register reboot mode\n");
		return error;
	}

	dev_info(&pdev->dev, "qcom-pon: registered reboot-mode base=0x%x shift=%ld\n", pon->baseaddr, pon->reason_shift);
	platform_set_drvdata(pdev, pon);

	return devm_of_platform_populate(&pdev->dev);
}

static const struct of_device_id pm8916_pon_id_table[] = {
	{ .compatible = "qcom,pm8916-pon", .data = (void *)GEN1_REASON_SHIFT },
	{ .compatible = "qcom,pms405-pon", .data = (void *)GEN1_REASON_SHIFT },
	{ .compatible = "qcom,pm8998-pon", .data = (void *)GEN2_REASON_SHIFT },
	{ .compatible = "qcom,pmk8350-pon", .data = (void *)GEN2_REASON_SHIFT },
	{ }
};
MODULE_DEVICE_TABLE(of, pm8916_pon_id_table);

static struct platform_driver pm8916_pon_driver = {
	.probe = pm8916_pon_probe,
	.driver = {
		.name = "pm8916-pon",
		.of_match_table = of_match_ptr(pm8916_pon_id_table),
	},
};
module_platform_driver(pm8916_pon_driver);

MODULE_DESCRIPTION("pm8916 Power On driver");
MODULE_LICENSE("GPL v2");

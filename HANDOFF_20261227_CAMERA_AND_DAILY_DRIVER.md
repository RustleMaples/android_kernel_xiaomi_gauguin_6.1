# Redmi Note 9 Pro 5G (`gauguinpro` / SM7225) Linux 6.1 日用化与相机移植交接文档

- **更新时间**：2026-12-27 13:32 (UTC+8)
- **仓库**：`RustleMaples/android_kernel_xiaomi_gauguin_6.1`
- **分支**：`bringup/daily-driver-6.1`
- **当前 HEAD**：`29e690e03`（Run #224，编译全绿但首次上机 bootloop）
- **最新确认稳定可启动镜像**：`boot219.img`（`d4fda56bd`，Run #219 — 含完整 `techpack/camera/` 驱动与 `camcc-lagoon` + 6 个 GDSC，不含相机 DTS）
- **真机状态**：`639a0846`（Non-A/B，`boot` 分区仍保留原厂 `4.19.325`，`dtbo` 为 `134-dtbo.img`，当前通过 `fastboot boot` 运行 `boot219.img`）

---

## 一、已完成并真机验证通过的核心里程碑 ✅

| 模块 | 状态 | 关键提交 / Run | 说明 |
| :--- | :--- | :--- | :--- |
| **睡死根因修复** | ✅ 已实机验证 | `88869e7de` (Run #186) | 修复 `arm_smmu_pm_prepare()` `-EAGAIN` 死循环与 `dpm_prepare()` 重试上限；实测连续运行 7h38m+、447 次真休眠零睡死 |
| **移动数据（4G/5G）** | ✅ 已实机验证 | `1d4177389` (Run #190) | `drivers/net/ipa/data/ipa_data-v4.7.c` 补齐 `.checksum = true`（QMAPv5 8 字节头），双栈 0 丢包 |
| **6 档原生 DFPS** | ✅ 已实机验证 | `34517f72b` (Run #183) | `120 / 90 / 60 / 50 / 48 / 30 Hz`，修复 `mi_dsi_panel.c` 无符号长度 OOM bug |
| **屏幕 DPI 修复** | ✅ 已实机验证 | `9810a87ae` (Run #195) | 反汇编 `libsdmcore.so` 实锤 HyperOS 按 `0.01 mm` 除 `100.0f`；DTS 改为 `6950 × 15444`，`dumpsys display` 恢复精确 `xDpi=394.705, yDpi=394.716` |
| **`adb reboot bootloader`** | ✅ 已实机验证 | `0d79da9bd` (Run #197) | 修复 `mtdoops_reboot_nb_handle()`（`mem_address == 0` 导致重启 panic 跳过 `qcom-pon`）并对齐 `4.19` `PON_PS_HOLD` 时序；每次稳定进 `fastboot` |
| **HWC 硬件叠加层透明变白** | ✅ 已实机验证 | `ffd0e8ff4` (Run #206) / `41dc6520d` (Run #207) | 同步修复 `SDE_HW_UBWC_VER()`、`qcom,sde-highest-bank-bit = <0x0 0x1>`、`LM_BORDER_COLOR_0/1` 清零，最终根因为恢复 `smart_dma_v2p5` + `qcom,sde-sspp-smart-dma-priority = <4 1 2 3>`；Run #207 已清理 `/proc/j17_hwc` 调试节点 |
| **截图保存失败 (`EACCES`)** | ✅ 已修复 | 用户态权限 | `/data/media/0/DCIM/Screenshots` 权限被改成 `2700`，已恢复 `chmod 2775` |
| **性能与私有模块基础** | ✅ 已集成 | 日用分支 | `BBR`、`fq_codel`、`zram0 [zstd]`、`MGLRU=0x0003`、`EROFS`、`BLK_WBT`、`WQ_POWER_EFFICIENT_DEFAULT`、`millet`、`/dev/metis`、`thermal_message`、`kprofiles`、`boeffla_wl_blocker`、KernelSU v3.3.2 |

---

## 二、相机移植当前进度（基于本地 `4.19` 内核树，匹配 HyperOS 4.19 HAL ABI）

### ✅ Phase 1：`camcc-lagoon` 时钟控制器 + 6 个相机 GDSC（已真机验证）
- 文件：
  - `include/dt-bindings/clock/qcom,camcc-lagoon.h`（89 个时钟 + 6 个 GDSC ID：`BPS_GDSC`、`IFE_0/1/2_GDSC`、`IPE_0_GDSC`、`TITAN_TOP_GDSC`）
  - `drivers/clk/qcom/camcc-lagoon.c`（注册 `cam_cc_pll2_out_early` via `clk_hws` + 6 个 `struct gdsc`）
  - `arch/arm64/boot/dts/qcom/sm7225-xiaomi-gauguin.dts`（`camcc: clock-controller@ad00000`）
- 验证：`boot210.img` 与 `boot219.img` 真机均确认 `/sys/bus/platform/drivers/lagoon-camcc/ad00000.clock-controller` 绑定成功。

### ✅ Phase 3：`techpack/camera/` 全栈驱动编译与注册（已真机验证）
- 从本地 `4.19`（`/mnt/d/Workspace/android_kernel_xiaomi_gauguin/techpack/camera/`）完整移植 14 个子目录、130 个 `.c` 文件（共 393 文件）并完成 Linux `6.1` 适配：
  - 头文件：`include/dt-bindings/msm/msm-camera.h`、`msm-bus-ids.h`、`<soc/qcom/of_common.h>`、`<linux/qcom_scm.h>`、移除 `<linux/ion.h>` / `<linux/dma-iommu.h>` / `<mm/slab.h>`
  - SCM：`cam_csiphy_core.c` → `qcom_scm_camera_protect_phy_lanes()`，`cam_cpastop_hw.c` → `qcom_scm_io_readl/writel()`，`cam_ife_hw_mgr.c` safe LUT 桩化
  - 内存：`cam_mem_mgr.c` 从 ION + `dma_buf_kmap` 迁至 `dma-heap` + `dma_buf_vmap(iosys_map)`
  - 其他：`cx_ipeak` 桩化、`struct timeval` → `struct __kernel_old_timeval`、`VFL_TYPE_GRABBER` → `VFL_TYPE_VIDEO`、17 处 `void` 返回型 `debugfs_create_bool/u32` 修复、`writel_relaxed_no_log` → `writel_relaxed`、6 处 `i2c/spi_driver.remove` 转 `void`、`kzfree` → `kfree_sensitive`、3 处导出静态符号去 `static`
- 验证：**Run #219（`d4fda56bd`，`boot219.img`）** 0 错误编译链接，真机 `/sys/bus/platform/drivers/` 成功注册全部 32 个相机平台驱动（`cam_req_mgr`、`cam_sync`、`msm_cam_smmu`、`cam-cpas`、`msm_cam_cdm`、`cam_isp`、`cam_vfe`、`cam_icp`、`cam-a5`、`cam-bps`、`cam-ipe`、`cam-csiphy-driver`、`cam-cci-driver`、`cam_jpeg`、`cam_fd`、`cam_lrme`、`CAM-FLASH-DRIVER`、`qcom,camera` 等）。

### 🚧 Phase 4：相机 DTS + PM8008 + `genpd`（Run #224 `29e690e03` 已编绿，首次启动 bootloop 待二分定位）
- 已合入内容（`601a85901..29e690e03`）：
  - `arch/arm64/boot/dts/qcom/sm7225-gauguin-camera.dtsi`（核心 Spectra 硬件节点、PM8008 `@8`/`@9` on `&i2c10`、全部 CCI/MCLK/Sensor Reset pinctrl）
  - `arch/arm64/boot/dts/qcom/sm7225-gauguin-camera-sensors.dtsi`（5 颗摄像头 + EEPROM + 对焦马达 + 独立 GPIO LDO）
  - `arch/arm64/configs/vendor/gauguin_6_1.config` 开启 `CONFIG_MFD_I2C_PMIC=y` 与 `CONFIG_REGULATOR_QCOM_PM8008=y`
  - `techpack/camera/drivers/cam_utils/cam_soc_util.c` 增加 `pm_runtime` genpd 钩子
- **现象**：Run #224（`boot224.img`，`dtb=172401` 字节）通过 `fastboot boot` 启动时发生早期 bootloop 并自动回落 `4.19.325`，`/sys/fs/pstore/` 为空（未留 `console-ramoops-0`）。
- **重点排查方向（下一步直接做二分）**：
  1. **先拆分验证**：在 `sm7225-gauguin-camera.dtsi` 中按顺序二分启用，1~2 轮即可锁定引发早期硬复位的节点：
     - **A. `pm8008_8` / `pm8008_9`（`qcom,i2c-pmic`）**：检查 `6.1` `qcom-i2c-pmic.c` + `qcom_pm8008-regulator.c` 在 `i2c10` 上是否与 `aw8624_haptic@5a` 或中断/pinctrl 冲突，先验证纯 `pm8008` 能否独立正常启动并注册 `pm8008_l1..l7`。
     - **B. `qcom,cam_smmu`（`iommus = <&apps_smmu ...>`）**：核对 `6.1` `arm-smmu` 与 `cam_smmu_api.c` 绑定时 `qcom,iommu-dma-addr-pool` / `iommu_get_domain_for_dev()` 是否导致空指针或 SMMU 异常。
     - **C. `power-domains = <&camcc *_GDSC>`**：已确认 `gcc-sm6350.c` 中 `gcc_camera_ahb_clk` 带有 `CLK_IS_CRITICAL`，仍需核对 `cam_cc_titan_top_gdsc`（`0x14004`）及其子 GDSC 在 `camcc-lagoon.c` 中的寄存器位/标志（如 `HW_CTRL`、`RETAIN_FF_ENABLE`）以及 `cam_soc_util.c` 中 `pm_runtime_resume_and_get()` 调用时机。
     - **D. `sm7225-gauguin-camera-sensors.dtsi` 中的 `wide_ldo_*_regulator` / `led_flash_*`**：检查 `&soc` 下 32-bit `reg = <0x0 0x00>;` 或 GPIO regulator 节点是否与 `6.1` `#address-cells = <2>` 冲突。

---

## 三、工具链、环境与操作约定（重要）

1. **GitHub CLI（`gh`）已安装并登录**：
   - 路径：`C:\Program Files\GitHub CLI\gh.exe`（已登录为 `RustleMaples`，5,000 req/hr）。
   - 查看状态与报错日志：`& "C:\Program Files\GitHub CLI\gh.exe" run list -R RustleMaples/android_kernel_xiaomi_gauguin_6.1 -L 5` 与 `gh run view <runId> --log-failed`。
   - `.github/workflows/build_kernel_6_1.yml` 中 `Image` 编译步骤目前开启了 `make -k`（调试完毕可移除 `-k`）。
2. **Release 下载与打包**：
   - Release 资产名固定为 `gauguin-6.1-p1-ksu.zip`（内部内核文件名为 `Image`）与 `sm7225-xiaomi-gauguin.dtb`。
   - 本地产物目录：`D:\Workspace\gauguin-dev-workspace\kgsl44\`（已存 `boot180.img`~`boot224.img`、`134-dtbo.img`、`stock.img`）。
3. **刷机约定**：
   - 用户已表示稳定版本可直接 `fastboot flash boot`，但**未验证通过的相机测试版建议继续先用 `fastboot boot`**，确认不 bootloop 后再 `flash`，防止破坏 `boot` 分区。
   - **禁止修改** `/data/adb/modules/gauguin_hyperos4_kernel_addon/`。
4. **WSL Arch 资源**：
   - 宿主机可用物理内存 `6.9 GB`，`C:\Users\13722\.wslconfig` 为 `memory=2GB` / `processors=2`；源码在 `/root/android_kernel_xiaomi_gauguin_6.1`，`4.19` 参照树在 `/mnt/d/Workspace/android_kernel_xiaomi_gauguin`。
5. **已知旁路/待办项**：
   - **相机**：完成 Phase 4 启动二分 → 点亮 `/dev/video*` & `/dev/media*` & `PM8008` → 验证 108MP 主摄 / 超广角 / 微距 / 景深 / 前摄出图 + 补回 PM6150L 闪光灯节点。
   - **33W 快充实测**：电量降至 80% 以下插原装 33W 充电器，读 `battery/current_now`、`usb/voltage_now`、`charge_pump_master/*`（`SMB1398_V3`）。
   - **整机日用流畅度与续航调优（对标 Note 12 Turbo 体验）**：`schedutil` / `uclamp` 升频响应、Adreno 619 GPU 频点与温控、120Hz/90Hz DFPS 切换与息屏深睡功耗。
   - **DSPP 色彩校准（可选）**：`sde_color_processing.c` 目前保持 `lagoon_bypass` 安全运行；如需开启需适配 `SIXZONE` (`56 vs 48`) 与 `GAMUT` (`3104 vs 4648`) blob 长度。

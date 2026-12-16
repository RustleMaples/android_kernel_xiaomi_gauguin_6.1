# `gauguinpro`（Redmi Note 9 Pro 5G / SM7225）Linux 6.1 移植交接文档（HANDOFF）

> **更新日期**：2026-12-16  
> **当前阶段**：Phase 1（最小可启动内核 + 无 Root + 干净 DTBO + GitHub Actions CI）**UFS QMP 兼容修复后的云端构建已全绿并发布 Release `p1-7-4850122`**，下一步进入 **实机双备份与 Phase 1 首次开机实测**。  
> **详细架构审计蓝图**：[`bringup_6_1_blueprint.md`](file:///root/.gemini/antigravity-cli/brain/68ab117a-ebc9-4632-aab0-3b739c8cdcfc/bringup_6_1_blueprint.md)

---

## 1. 项目目标与红线约束（务必严格遵守）

1. **核心目标**：将 `gauguinpro`（`M2007J17C`，`SM7225` / `lagoon`）从 Linux `4.19` 升级至 **Linux `6.1.128`**（`android14-6.1` 基线），满足 Android 18+ eBPF / VINTF 内核基线并获得 MGLRU、新一代 F2FS/EROFS/调度等收益。
2. **禁止内置 Root**：用户明确要求**不内置任何 Root 实现**（严禁合入 BakaSU / KernelSU / `gauguin_hyperos4_kernel_addon`）。
3. **绝对隔离 4.19 生产环境**：
   - **禁止改动** `/workspace/gauguin-kernel`（4.19 分支 `hyperos4-bakasu`，当前 commit `4ccaef240`）。
   - **禁止删除或修改** `/root/b9-work/*`、`/root/b8-work/*`、`/root/HyperTi-4.0-B*.img`。
4. **本地磁盘保护（`/` 仅余 ~4.3–5.5G）**：
   - **绝不允许**在本地克隆完整 6.1 源码树或在本地执行内核编译。
   - `/workspace/gauguin-kernel-6.1` 采用 **`git clone --filter=blob:none --sparse`** 稀疏检出（当前仅占 **`~20M`**）。
   - 修改新文件时按需单文件展开：`git sparse-checkout add --no-cone '/path/to/file'`，编译全部走 **GitHub Actions**。
5. **凭据与网络注意**：
   - 当前环境用 `gh auth login` 设备码登录 `RustleMaples`，凭据保存在 `~/.config/gh/hosts.yml`，由 `gh auth setup-git` 配置 git credential helper（权限含 `repo`、`workflow`、`read:org`、`gist`）；**严禁打印或输出 token 明文**。环境重置后需重新登录。
   - 本机访问 `api.github.com` / GitHub OAuth 接口偶发 EOF 断流；`gh` 命令失败时应重试，`git`/API 也可用 `GODEBUG=http2client=0` 强制 HTTP/1.1。

---

## 2. 仓库、基线与本地路径总表

| 用途 | 地址 / 路径 | 分支 / Commit / 说明 |
| :--- | :--- | :--- |
| **当前 6.1 移植主仓** | `https://github.com/RustleMaples/android_kernel_xiaomi_gauguin_6.1` | `main`（最新代码提交 `4850122245a9857d72bdd712f0939917a3d08407`） |
| **本地稀疏工作区** | `/workspace/gauguin-kernel-6.1` | `--filter=blob:none --sparse`，体积 `~20M` |
| **上游 6.1 内核基线** | `https://github.com/xiaomi-spring/android_kernel_xiaomi_sm6375` | `spring/upstream`，Linux `6.1.128`（`179c3da02077c16dca8fcaa4b7b30196d56850d3`，作为无父提交根提交 `e9fdc56` 导入本仓） |
| **上游 6.1 外置 Techpack 模块仓** | `https://github.com/xiaomi-spring/android_kernel_modules_and_devicetree_xiaomi_sm6375` | `spring/upstream` (`192fdfd4c0db21b79a3896190c2186c7ce37f265`) / `spring-v-oss` (`643340e74a12900ddf07b9b252eeafc97d61856c`)；含 `graphics-kernel`（支持 **A619**）、`display-drivers`（`gki_lahainadisp.conf`）、`audio-kernel`（`litoauto.conf`）、`camera-kernel`（`litocamera.conf`）、`video-driver`、`dataipa`、`datarmnet*`、`wlan`（`qcacld-3.0` + `platform/icnss2`）、`touch-drivers/nt36xxx`、`vendor/nxp`、`vendor/xiaomi/kernel/` |
| **4.19→GKI 跨代参考** | `https://github.com/rofikkerneldev/kona_msm-5.15` | `rofikkernel` / `msm-5.15`（老 4.19 RPMh SoC 升级 5.15 参考） |
| **主线 SM6350/SM7225 参考** | `https://github.com/sm6350-mainline/linux` | 上游 `sm6350`/`sm7225`/`fairphone-fp4` DTS、时钟、电源域补丁 |
| **4.19 现网参考仓（只读）** | `/workspace/gauguin-kernel`（当前环境未挂载；在线 `https://github.com/RustleMaples/android_kernel_xiaomi_gauguin`） | `hyperos4-bakasu` (`4ccaef240`)，外设 DTS 参数及驱动移植源（如 `arch/arm64/boot/dts/vendor/qcom/gauguin-sm6350.dtsi`） |
| **现网 HyperOS 4 ROM 仓** | `/root/HyperTi-f8b124f` | `RustleMaples/gauguin-hyperos4-port`（`vndk=30` Android 11 vendor） |

---

## 3. 当前精确进度与已验证产出（Phase 1 CI = GREEN）

- **最新绿灯 CI 构建**：Run #7 [`49726015484`](https://github.com/RustleMaples/android_kernel_xiaomi_gauguin_6.1/actions/runs/49726015484)（commit `4850122245a9857d72bdd712f0939917a3d08407`，`conclusion: success`）
- **最新 GitHub Release**：[`p1-7-4850122`](https://github.com/RustleMaples/android_kernel_xiaomi_gauguin_6.1/releases/tag/p1-7-4850122)
  - `gauguin-6.1-p1-noroot.zip`（`18,002,481` 字节）— 无 Root、`split_boot`/`flash_boot` 纯换核 AnyKernel3 包（不解包/破坏 ramdisk）
  - `dtbo.img`（`319` 字节）— Android DTBO v0 干净覆盖镜像（匹配 `msm-id <434, 459>`、`board-id <0x23 0>`）
  - `sm7225-xiaomi-gauguin.dtb`（`36,133` 字节）
- **CI 缓存状态（均已预热）**：
  - `aosp-clang-r487747c-v1`（`~646 MB`）：工作流已改用 `actions/cache/restore@v4` + 下载后**立刻** `actions/cache/save@v4`，后续构建直接跳过下载。
  - `gauguin-6.1-p1-ccache-*`（`~584 MB`）：工作流在编译步后通过 `if: always()` 强制保存 `ccache`，即使中途报错也保留已编对象。
- **本仓相对 `xiaomi-spring` 6.1.128 基线的全部改动**：
  1. `arch/arm64/boot/dts/qcom/sm7225-xiaomi-gauguin.dts`：Phase 1 极简启动 DTS（基于 `sm7225-fairphone-fp4.dts` + `gauguin-sm6350.dtsi` 对齐 `board-id <0x23 0>`、`1080x2400` `simple-framebuffer@a0000000`、`android,firmware/vbmeta`、`ufs_mem_hc`、USB 2.0 高速专用 `usb_1_dwc3`、音量键、PMIC 调压器、`rmtfs_mem`；`adsp`/`cdsp`/`mpss`/`wifi`/`uart9` 均关闭）。
  2. `arch/arm64/boot/dts/qcom/sm7225-xiaomi-gauguin-overlay.dts` + `arch/arm64/boot/dts/qcom/Makefile`。
  3. `arch/arm64/configs/vendor/gauguin_6_1.config`：叠加在 `gki_defconfig` 之上的 Phase 1 **单内核内置（`=y`）** 配置片段（已含 `SM_GCC_6350`、`PINCTRL_SM6350`、`INTERCONNECT_QCOM_SM6350`/`DEBUG`、`QCOM_IOMMU_UTIL`、`IOMMU_IO_PGTABLE_FAST`、`SPMI_MSM_PMIC_ARB`、`SCSI_UFS_QCOM`、`PHY_QCOM_QMP_UFS`、`PHY_QCOM_UFS`、`PHY_QCOM_UFS_V3_SM4350`、`USB_DWC3_QCOM`、`PHY_QCOM_QUSB2`、`FB_SIMPLE`、`PSTORE_RAM`、`MTD_BLOCK2MTD`、`MTD_OOPS`、`EROFS_FS`、`F2FS_FS`、`ZRAM`、`LRU_GEN`，关闭 `MODULE_SIG*` 与 LTO 加速迭代）。
  4. `.github/workflows/build_kernel_6_1.yml`：`ubuntu-22.04` + `dwarves` (`pahole` BTF) + AOSP Clang `r487747c` + 23 项 `REQUIRED_Y` 强制断言 + 无 Root 校验 + 先编 DTB 再编 `Image` + DTBO v0 打包 + AnyKernel3 + Release。
  5. `drivers/block/zram/zram_drv.c`：为 Xiaomi 残留的 `low_compress_ratio_store`/`show` 补上 `__maybe_unused` 以消除 `-Werror,-Wunused-function`。
  6. 清理 `xiaomi-spring` 中 5 个指向外部仓 `vendor/xiaomi/kernel/` 的失效软链接（`mm/xiaomi_mm`、`kernel/xiaomi_cpu`、`drivers/input/touchscreen/xiaomi_touchscreen`、`drivers/soc/xiaomi/{boot,storage}`）及其在 `mm/`、`drivers/input/touchscreen/`、`drivers/soc/`、`kernel/` 的 `Kconfig`/`Makefile` 引用。
  7. `drivers/phy/qualcomm/phy-qcom-ufs.c` + `drivers/ufs/host/ufs-qcom.c`（commit `4850122`）：为下游旧 `ufs_qcom_phy_*` 辅助函数增加 legacy PHY 判定，避免把 QMP PHY 的 `struct qmp_phy` 误当 `struct ufs_qcom_phy` 解引用（probe 与 link startup 崩溃）；`vdd_hba` regulator 不存在时不再空指针注册 notifier；DTS 无 `qcom,ufs-bus-bw` 带宽表时安全跳过 bus vote。已通过 CI Run #7 编译。

---

## 4. 关键硬件、引导与 ABI 避坑备忘（实机已核实）

1. **A-only 无 `vendor_boot` / 无 `vendor_dlkm`**：
   - 实机分区：`boot -> /dev/block/sde55`、`dtbo -> /dev/block/sde45`、`recovery -> /dev/block/sda29`、`super -> /dev/block/sda33`，`ab_update=` 为空（`IS_SLOT_DEVICE=0`）。
   - 核心启动驱动**必须保持 `=y` 内置**，不可盲目照搬 `blair_GKI.config` 的 `=m`。
2. **ABL DTBO 陷阱**：
   - 现网 `/proc/cmdline` 包含 `androidboot.dtbo_idx=16`，ABL 会自动把 `/dev/block/sde45` 中的 4.19 DTBO 叠加到 `boot.img` 的 DTB 上。
   - **刷 6.1 内核时必须同步刷入本仓生成的干净 `dtbo.img`**，回滚 4.19 时也必须同步刷回 `backup_4.19_dtbo.img`！
3. **`lagoon`（RPMh）≠ `blair`（RPM-SMD）**：
   - `gauguinpro`（`soc_id=459`）是 RPMh 架构（`gcc-sm6350`、`qnoc-sm6350`、`pm6350`/`pm7250b`/`pm6150l`）；不要开启 `ARCH_BLAIR`/`MSM_RPM_SMD`。
4. **USB 仅支持 2.0 High-Speed**：
   - 4.19 `gauguin-sm6350.dtsi` 禁用了 `usb_qmp_dp_phy`，`dwc3@a600000` 强制 `high-speed`。`sm7225-xiaomi-gauguin.dts` 已按此配置（`qcom,select-utmi-as-pipe-clk`、`phys = <&usb_1_hsphy>`）。
5. **QUPv3 SE9 冲突**：
   - `gauguin` 将 `0x98c000`（`qupv3_se9_spi`）接到了红外 `irled@0`，**禁止**像 `fairphone-fp4.dts` 那样启用 `&uart9`（`0x98c000`）。
6. **UFS QMP 兼容修复（已合入 Release `p1-7-4850122`，实机仍待验证）**：
   - `xiaomi-spring` 树内的 `drivers/ufs/host/ufs-qcom.c` 带有 QCOM 下游 `ufs_qcom_phy_*` 钩子，而 `sm6350.dtsi` 的 `ufs_mem_phy` 绑定的是主线 `qcom,sm6350-qmp-ufs-phy`（私有数据是 `struct qmp_phy` 而非 `struct ufs_qcom_phy`）。commit `4850122` 已让旧辅助函数只处理 legacy `qcom,ufs-phy-*` PHY；另修复缺失 `vdd-hba-supply` 时的空指针（4.19 用 `gcc_ufs_phy_gdsc`，6.1 用 `power-domains` 不需要该 supply）和无总线带宽表时的 bus vote。若首次开机仍卡在 UFS 探测/挂载阶段，继续看 `pstore`/`dmesg` 中 `ufs-qcom` 与 `phy` 的 probe 日志。
7. **无硬件 UART 时的唯一黑盒日志通道**：
   - 现网 cmdline 带有 `ramoops_memreserve=4M` 与 `block2mtd.block2mtd=/dev/block/sda15,2097152 mtdoops.mtddev=0 mtdoops.record_size=2097152`，`sm6350.dtsi` 也内置了 `ramoops@ffc00000`。若首次启动失败重启，回滚到 Recovery/4.19 后第一时间提取 `/sys/fs/pstore/*` 与 `/dev/block/sda15`。
8. **Phase 2/3 的 HyperOS 4 `vndk=30` ABI 代差**：
   - 现网 HyperOS 4 依赖闭源 `libEGL_adreno.so`、`vulkan.adreno.so`、`gralloc.lito.so`、`audio.primary.lito.so`、`camera.qcom.so`、`vendor.qti.hardware.display.composer-service`。
   - Phase 1 用 `simple-framebuffer` 仅验证启动/存储/ADB；Phase 2 起需从 `android_kernel_modules_and_devicetree_xiaomi_sm6375` 整合 QCOM 6.1 `display-drivers`（移植 `j17-36-02-0a` / `j17-42-02-0b` 面板）与 `graphics-kernel`（Adreno 619），并针对 Android 11 vendor 做内核 UAPI shim 或在 `HyperTi` 升级对应用户态 HAL。

---

## 5. 接班后立即可执行的下一步（Phase 1 实机验证）

### Step 1：刷机前强制双备份（未备份严禁刷机）
在手机 TWRP 或现网 Root Shell 中备份并拉取到本机保存：
```bash
adb shell su -c 'dd if=/dev/block/bootdevice/by-name/boot of=/sdcard/backup_4.19_boot.img bs=4M'
adb shell su -c 'dd if=/dev/block/bootdevice/by-name/dtbo of=/sdcard/backup_4.19_dtbo.img bs=4M'
```

### Step 2：下载 Release `p1-7-4850122` 并刷入测试
1. 从 [`p1-7-4850122`](https://github.com/RustleMaples/android_kernel_xiaomi_gauguin_6.1/releases/tag/p1-7-4850122) 下载 `gauguin-6.1-p1-noroot.zip` 和 `dtbo.img`。
2. 在 Recovery 刷入 `gauguin-6.1-p1-noroot.zip`，并通过 Fastboot（或 TWRP `dd`）刷入干净 `dtbo.img`：
   ```bash
   fastboot flash dtbo dtbo.img
   fastboot reboot
   ```
3. 插 USB 数据线观察：
   - 若能识别 `adb devices`：立刻抓取 `adb shell uname -r`、`adb shell mount`、`adb shell dmesg > dmesg_6_1_p1.log`、`adb shell ls -la /sys/fs/pstore`。
   - 若卡开机/踢回 Fastboot：立刻回滚：
     ```bash
     fastboot flash boot backup_4.19_boot.img
     fastboot flash dtbo backup_4.19_dtbo.img
     fastboot reboot
     ```
     回到 4.19 / Recovery 后立即提取 `/sys/fs/pstore/*` 与 `dd if=/dev/block/sda15 of=/sdcard/mtdoops_sda15.bin bs=1M count=2` 分析精确崩溃点！

### Step 3：Phase 2 → Phase 4 路线
- **Phase 2**：接入 `display-drivers`（`j17` 面板 + `pm6150l_lcdb`/`wled`）、`graphics-kernel`（A619 `/dev/kgsl-3d0`）、触控（从 4.19 移植 `nt36672c` SPI）、充电与电池认证（结合 6.1 `qpnp-smb5`/`smb1398` + 移植 4.19 `bq2597x_charger.c` & `maxim/ds28e16.c`）。
- **Phase 3**：基带/Wi-Fi/BT（对齐 `lagoon.dtsi` 保留内存、`qcacld-3.0` + `icnss2` `wcn3990`、`IPA3`/`dataipa`）、音频（`audio-kernel` `litoauto` + 双 `cs35l41` + `fsa4480`）、相机（`camera-kernel` `litocamera` + 移植 `camcc-lagoon`）、视频硬解（`video-driver` + `videocc-lagoon`）、指纹（`goodix`）、马达（`aw8624`）、NFC（`nq-nci`/`vendor/nxp`）、红外（`ir-spi`）。
- **Phase 4**：MGLRU、ARM64 eBPF JIT（`BPF_CMPXCHG`）、`ZRAM ZSTD`、调度与温控（`mi_thermal`）整机调优（保持无内置 Root）。

# `gauguinpro`（Redmi Note 9 Pro 5G / M2007J17C / SM7225）Linux 6.1 移植交接文档（给 `gpt-6.3-astra`）

> 更新时间：2026-12-18 18:50（Asia/Shanghai）
> 仓库：`https://github.com/RustleMaples/android_kernel_xiaomi_gauguin_6.1`（分支 `main`）
> 当前最新代码提交：`cddd876`（CI Run #44 `completed/success`，Release：`p1-44-cddd876`）
> 目标机当前状态：**`4.19.325-cip137-st21-perf-g4ccaef240148-dirty`**、原厂 `dtbo`、`sys.boot_completed=1`、用户数据安全

---

## 0. 一句话总览

- **Phase 1 已 100% 打通并在实机验证通过**（`be83c56` / `boot39-clean.img`）：`qseecomd` 全程存活、`keymaster-4-1` 正常、`vold` 正常、`/data`（`f2fs` + `inlinecrypt`）已解密挂载、`zygote` / `zygote_secondary` 已运行、Linux `6.1.128-gauguin-6.1-p1+` 下 **USB ADB 与实时 `logcat` 均可用**。
- **当前阶段（Phase 2A：Adreno 619 GPU / KGSL）**：`xiaomi-spring` 的 `graphics-kernel`（`CONFIG_QCOM_KGSL=y`）与 `gpucc-sm6350` + Adreno 619 DTS 节点已在 **CI Run #44 (`p1-44-cddd876`) 编译链接绿灯**，**尚未上机实测**（因下载限速赶在 13:35 前安全恢复了 4.19）。
- **卡在第一屏的原因**：`SurfaceFlinger` 报缺少 `/sys/class/kgsl/kgsl-3d0/gpu_model`（Phase 2A 刚编好待测），且 `vendor.qti.hardware.display.composer-service`（`SDM`）报 `DRMMaster::Init: drmOpen failed with error -1` 与 `/sys/class/drm/card0-DSI-1/wp_info` 缺失（Phase 2B 待移植 `display-drivers`）。

---

## 1. 铁律与环境约束（务必遵守）

1. **禁止内置任何 Root**：不启用 KernelSU / BakaSU / 任何 root addon（CI 已有断言拦截 `CONFIG_KSU`）。
2. **绝不刷写 `boot` 分区**：6.1 测试**一律只用 `fastboot boot <img_file>`**，确保手机重启即可回退 4.19。
3. **测试前刷 clean `dtbo.img`，结束后恢复原厂 `dtbo`**：
   - `gauguinpro` 为 A-only 分区且 ABL 会加载 `sde45`（`androidboot.dtbo_idx=16`）。
   - 原厂 4.19 备份：`/sdcard/Download/DSH-Go/backups-4.19/backup_4.19_dtbo.img`（及 `backup_4.19_boot.img`）。
4. **禁止本地全量克隆或本地编译内核**：
   - `/` 空间紧张（仅剩 ~4.3G）。本地仓库 `/workspace/gauguin-kernel-6.1` 为 `--filter=blob:none --sparse` 稀疏检出。
   - **提交不在 sparse 列表里的文件必须加 `git add --sparse`**！
   - 全部编译走 GitHub Actions；`/workspace/gauguin-kernel`（4.19 生产树）严禁修改。
5. **下载 CI 产物优先走 GitHub Release URL**：`api.github.com/actions/artifacts` 会被限速到 ~60 KB/s，而 `github.com/.../releases/download/...` 正常跑 3–5 MB/s。
6. **网络抖动重试**：本机访问 `github.com` / `api.github.com` 偶发 TLS reset，建议 `curl` 加 `--http1.1 --retry 5 --retry-all-errors`，`git push` 加 `-c http.version=HTTP/1.1`。

---

## 2. 已完成里程碑与关键修复

### 2.1 Phase 1 打通（`qseecomd` → `keymaster` → `/data` 解密 → `zygote` → USB ADB）
之前 `qseecomd` 在打开 `/dev/qseecom` 和 `/dev/ion` 前退出 255，已定位并修复以下 3 个根因（所有临时调试 log / 20s auto-panic / SELinux permissive hack 已在 `be83c56` 彻底清理）：
1. **`CONFIG_CHR_DEV_SG=y`**（[gauguin_6_1.config](file:///workspace/gauguin-kernel-6.1/arch/arm64/configs/vendor/gauguin_6_1.config)）：`librpmb.so` 需要 `/dev/sg1`（UFS RPMB WLUN）。
2. **`UFS_IOCTL_QUERY (0x5388)`**（[include/uapi/scsi/ufs/ioctl.h](file:///workspace/gauguin-kernel-6.1/include/uapi/scsi/ufs/ioctl.h)、[drivers/ufs/core/ufshcd.c](file:///workspace/gauguin-kernel-6.1/drivers/ufs/core/ufshcd.c)）：反汇编 `librpmb.so` 确认其在 `chown("/dev/sg1", 1000, 1000)` 之前调用 `ioctl(fd, 0x5388)`，Linux 6.1 主线已移除该 ioctl，现已按 6.1 UFS API 签名还原并挂载 `.ioctl = ufshcd_ioctl`。
3. **非 `mem_buf` HLOS ION 缓冲区跳过 `qtee_shmbridge`**（[drivers/soc/qcom/qseecom/qseecom.c](file:///workspace/gauguin-kernel-6.1/drivers/soc/qcom/qseecom/qseecom.c)）：`qseecom_create_bridge_for_secbuf()` 先用 `mem_buf_dma_buf_get_vmperm()` 判断，对 4.19 风格 `/dev/ion` 分配的普通 HLOS 缓冲区直接 `return 0`，避免 `mem_buf_dma_buf_exclusive_owner()` 触发 `WARN_ON` 并返回 `-22`。

### 2.2 Phase 2A（Adreno 619 KGSL）已集成并编译绿灯（`cddd876` / `p1-44-cddd876`）
1. **源码来源**：`xiaomi-spring/android_kernel_modules_and_devicetree_xiaomi_sm6375`（`spring/upstream`）的 `vendor/qcom/opensource/graphics-kernel`，已内置到 `drivers/gpu/kgsl/`（`CONFIG_QCOM_KGSL=y` 单体编译进 `Image`，`REQUIRED_Y` 已强制校验）。
2. **Kconfig 修复**（`ab5b963`）：将 `drivers/gpu/kgsl/Kconfig` 中的 `depends on NVMEM_QCOM_QFPROM || QCOM_QFPROM` 改为 `select NVMEM_QCOM_QFPROM`，防止 `CONFIG_QCOM_KGSL=y` 在配置合并时被裁剪。
3. **GDSC Regulator 兼容降级**：6.1 `gpucc-sm6350.c` 通过 `power-domains`（`GPU_CX_GDSC`、`GPU_GX_GDSC`）供电而非独立 regulator；已修改 `kgsl_pwrctrl.c`、`adreno_a6xx_gmu.c`、`adreno_a6xx.c`、`kgsl_iommu.c` 使用 `devm_regulator_get_optional()` 并对 `cx_gdsc`/`gx_gdsc` 加判空保护。
4. **DTS 节点**（[sm7225-xiaomi-gauguin.dts](file:///workspace/gauguin-kernel-6.1/arch/arm64/boot/dts/qcom/sm7225-xiaomi-gauguin.dts)）：已添加 `gpucc@3d90000`（实测已成功 probe）、`gpu_opp_table`、`kgsl_smmu@3da0000`、`qcom,kgsl-3d0@3d00000`、`qcom,kgsl-iommu@3da0000`、`qcom,gmu@3d6a000`。

---

## 3. 设备连接与测试工作流

- **目标机 USB ADB**：`639a0846`（优先使用；无线 `192.168.1.9:5555` 易 stale）。
- **Fastboot 桥接**（运行在宿主机 root 环境，队列目录 `/sdcard/Download/DSH-Go/fbq/`）：
  ```bash
  fb() {
    local Q=/sdcard/Download/DSH-Go/fbq
    rm -f "$Q/out"
    echo "$*" > "$Q/cmd"
    for i in $(seq 1 120); do [ -f "$Q/out" ] && { cat "$Q/out"; return 0; }; sleep 0.5; done
    return 1
  }
  ```
- **纯 Python 本地重打包 boot 镜像（无需切回 4.19 调 `magiskboot`）**：
  直接以 `/sdcard/Download/DSH-Go/boot39-clean.img`（Android boot header v2，`pagesize=4096`，含 stock 4.19 ramdisk 与 `initcall_debug ignore_loglevel`）为底包替换 `Image` 与 `sm7225-xiaomi-gauguin.dtb` 并重算 SHA1 checksum。
- **单次测试流程**：
  1. `adb -s 639a0846 reboot bootloader`
  2. `fb flash dtbo <new_dtbo.img>`
  3. `fb boot <new_boot.img>`
  4. 进入 6.1 后可直接 `adb -s 639a0846 shell` 看 `logcat`、`/dev/`、`/sys/`（注意 6.1 下无 root）。
  5. 测完/失败恢复：`adb -s 639a0846 reboot bootloader`（或长按电源 10s + 音量下）→ `fb flash dtbo /sdcard/Download/DSH-Go/backups-4.19/backup_4.19_dtbo.img` → `fb reboot`。

---

## 4. 交给 `gpt-6.3-astra` 的下一步路线

### Step 1：立即实测 `p1-44-cddd876`（KGSL / Adreno 619）
1. 从 Release `p1-44-cddd876` 下载 `gauguin-6.1-p1-noroot.zip`、`dtbo.img`、`sm7225-xiaomi-gauguin.dtb`，解出 `Image` 并确认 `strings Image | grep kgsl-3d` 有输出。
2. 基于 `boot39-clean.img` 打包 `boot44-kgsl.img`，刷 `dtbo.img` 并 `fastboot boot boot44-kgsl.img`。
3. 进 6.1 ADB 检查：
   - `/dev/kgsl-3d0` 与 `/sys/class/kgsl/kgsl-3d0/gpu_model` 是否存在；
   - `ls -l /sys/devices/platform/soc/*3d00000*/driver`、`*3d40000*/driver`、`*3d6a000*/driver`；
   - 若 probe 失败或 GMU 报 firmware/clock/iommu/interconnect 错误（如 `a619_gmu.bin` / `a630_sqe.fw` / `a615_zap.mdt` / `kgsl_smmu`），结合 `logcat` 与 `/sys/bus/platform/` 精准修补 DTS 或 `kgsl` 适配代码。
   - 同时检查 `SurfaceFlinger` 的 `renderer` 是否已识别出 `Adreno (TM) 619`。

### Step 2：Phase 2B — Display（`display-drivers` + `dispcc-sm6350` + `j17` 面板）
1. **代码源**：同样从 `xiaomi-spring/android_kernel_modules_and_devicetree_xiaomi_sm6375`（`spring/upstream`）的 `vendor/qcom/opensource/display-drivers`（参考 `gki_lahainadisp.conf`）稀疏拉取并内置编译（`=y`）。
2. **时钟**：`drivers/clk/qcom/dispcc-sm6350.c` 已在 6.1 内核树中（`CONFIG_SM_DISPCC_6350=y`），需在 `sm7225-xiaomi-gauguin.dts` 补齐 `dispcc@af00000` 及 `mdss` / `sde` / `dsi` / `smmu` 节点。
3. **面板与供电**：从 4.19 树（`/workspace/gauguin-kernel/arch/arm64/boot/dts/vendor/qcom/`）移植 `j17` 面板 DTSI（`36-02-0a` / `42-02-0b` DSC video）及 `pm6150l_lcdb` / `wled` / reset GPIO 配置，对齐 `/dev/dri/card0` 与 `/sys/class/drm/card0-DSI-1/`（满足 `SDM` / `composer-service`），撤掉 `simple-framebuffer` 占位。

### Step 3：Phase 2C & Phase 3（点亮 UI 之后）
- **触控**：`touch-drivers`（`nt36xxx`）
- **充电/电池/音频/WiFi/相机**：`bq2597x` / `ds28e16`、`audio-kernel`、`qcacld-3.0` + `icnss2`、`camera-kernel`。
- **参考资料**：`sakurakingfifth-debug/ebba-nordce-Mainline-Kernel-sm7225`（同 SM7225 的 6.12 mainline `REPORT.md`，仅作思路参考，勿直接照搬 6.12 API 或他机 DTS）。

## 2026-12-18 PC 实测更新
#44 的 Image 缺失 KGSL。Kbuild 强制覆盖为模块，#45 42d004389 修复并校验最终 Image。使用手机根目录 backup_4.19_boot.img 的 ramdisk 打包，fastboot boot 实测 6.1 ADB 和 zygote 正常。kgsl-3d、GPUCC、GMU、kgsl-iommu 已绑定，3da0000.iommu 和 gfx3d_secure 未绑定，无 /dev/kgsl-3d0，SDM drmOpen 失败。已恢复原厂 DTBO，SHA256 c1a86b1cdc42a9531a3c0e178d057061e2f596f98bc88fc6bd1d3dfde9849a04，4.19 启动和 LTE 正常。
下一版按 lito 原厂 msm-arm-smmu-lito.dtsi 修正 1 个全局和 8 个上下文 IRQ。原来 2 个 IRQ 全部作为全局 IRQ，arm-smmu.c 会拒绝 0 个上下文 IRQ。待实测，写 dtbo 前重新确认。无需改写 boot。

### #46 fae20744f 实测
三个 Release 文件 SHA-256 通过。临时启动后 ADB 未上线，手动返回 Fastboot 后恢复原厂 DTBO，哈希与上文一致，4.19 启动完成，LTE 恢复。未写 boot。
console-ramoops-0 部分字符损坏。约 0.471 秒 T10 输出 3da0000.iommu SMMUv2 with 后未见该 probe 完成，随后 CPU7 RCU stall 指向 PID 10 deferred_probe_work_func。不能据此确定具体挂起指令。
下一版仅补齐 4.19 gpucc-lito.c 和 msm-arm-smmu-lito.dtsi 中的 GPU_CC_HLOS1_VOTE_GPU_SMMU_CLK（0x5000 bit 0），随 SMMU 请求。待实测，仍有卡首屏风险。每次测试重新确认，保留原厂 DTBO 备份，恢复后立即读 pstore。

### #47 feac380f6 实测及更正
#47 和 #46 最后均停在 GPU SMMU 输出 SMMUv2 with 之后，下一步是 ID0 读。#47 PID 10 在 CPU2 停滞，CPU3 等待跨核调用。原厂 DTBO 哈希一致，4.19 和 LTE 已恢复。
前文 Lito 推断作废。真机 /proc/device-tree/soc 下 GCC 为 Lagoon，arm,smmu-kgsl@3d40000 使用 qcom,smmu-v2，SPI 229、231 和 364–371。参照 4.19 msm-arm-smmu-lagoon.dtsi 和 lagoon-gpu.dtsi。不要再启动 #46/#47。
下一版撤销 Lito 时钟，修正 SMMU 与 KGSL 基址、IRQ、SID、保护区和 GPU/GMU 资源。CI 校验编译后的 DTB。待验证 ID0、上下文绑定和 /dev/kgsl-3d0。尚未移植 attach-impl-defs。测试前单独确认，仍需恢复原厂 DTBO。

#48 实测补充
修正 Lagoon SMMU 后，3d40000.iommu、user/secure context、GMU 与 GPUCC 均绑定成功。KGSL 主探测因 qcom,level 缺失返回 -EINVAL。实机可用频率与原厂表 169 一致，未确认熔丝值。六档 800/650/565/430/355/253 MHz，电压角 384/320/256/192/128/64，bus-freq 12/10/9/8/7/5；低频档 bus-min/max 按 Lagoon 原表。按旧 Lagoon MSM-bus DDR vectors 转成 KGSL kB/s 表。
原厂 DTBO 已恢复并校验，4.19 与 LTE 正常。指纹 HAL 服务存在、/dev/goodix_fp 存在，但 Android framework 报 HIDL daemon null；这不是 #48 试启动残留的 6.1 内核，需与 GPU Bring-up 分开调查。

#50 仅编译，勿测试。当前 6.1 DTS 无 speed_bin NVMEM，驱动匹配 0。下一版使用本机实测六档作为 bin 0，其他设备应先验证频率上限。同步 OPP，430 MHz 用 SVS_L1 (192)，CI 核对每档。
4.19 指纹 HAL 在 setActiveGroup 崩溃一次，重启后 FPC 初始化成功，用户实测解锁通过。无需重录。尚未定位首次初始化失败原因。

### #51 d9245d2fb 实测
临时启动 ADB、zygote 正常。已通过电源表解析，KGSL 已绑定 IOMMU 和 user/secure CB。GMU attach 返回 -19，主驱动未绑定，无 /dev/kgsl-3d0。pstore 文本部分损坏，本地 kgsl44/ramoops51.txt。恢复原厂 DTBO 后哈希一致，4.19、开机完成、LTE 正常。指纹记录仍为 1，近期未见 setActiveGroup 失败，本次未实际解锁验收。
下一版按 adreno_a6xx_gmu.c 中 iommu_attach_device 的目标将 Lagoon SID 4/5 从旧子节点移至 GMU 自身。CI 核对 phandle 与 SID。未上机，须重新确认。继续查 GMU attach 和 KGSL probe 后续日志。

### #52 4015146a3 实测
首次成功绑定 KGSL 主设备、GMU 和 SMMU。6.1 ADB 实测 /dev/kgsl-3d0 已创建，gpu_model 为 Adreno619v1。尚未验证 GPU 渲染。pstore 在 23 和 28 秒记录 a630_sqe.fw 请求失败 -2，用户态 GSL open 返回 ENOENT，eglInitialize 报 EGL_BAD_ALLOC。另缺 /dev/dri/card0，SDM drmOpen 失败。shell 无法读取频率表。
恢复原厂 DTBO 并核验哈希，4.19 开机完成，LTE 正常，指纹记录保留，未实测解锁。
原厂 /vendor/firmware 包含 a630_sqe.fw 和 a619_gmu.bin。当前 6.1 默认搜索 /lib/firmware。已另备 boot52-fw.img，只在 boot52.img 的 v2 启动参数末尾加 firmware_class.path=/vendor/firmware，SHA256 5fd1b5683a21fa4ee0dc747536bdd62aca0d6d72c686e12afa5b356cb7269bf2。再次测试前确认。

### #52-fw 临时启动实测
仅增加上述固件路径，ADB 未上线，手动进入 Fastboot 后恢复原厂 DTBO，读回 SHA-256 与备份一致，4.19、sys.boot_completed=1、LTE 正常。指纹仍有 1 条记录，HAL deaths=0，未实际验证解锁。未写 boot。
本地 kgsl44/ramoops52fw.txt 有字符损坏。GMU 与 KGSL 已绑定，未再看到 #52 的 SQE ENOENT。约 21.98 秒发生 kgsl hfi poll abort，随后出现 CPU 停滞。adreno_a6xx_hfi.c 的 abort 分支对应 A6XX_GMU_CM3_FW_INIT_RESULT & 0xe00 非零。不能据此认定固件完全正常或确认停滞原因。
下一步记录失败 HFI 命令、轮询目标及原始复位状态，核对 Lagoon GMU 初始化顺序。勿直接重复启动 #52-fw。新测试另行确认。

### #53 3319f14b2 实测
带 firmware_class.path=/vendor/firmware 启动，未连上 ADB，已手动返回 Fastboot，恢复原厂 DTBO 并校验。4.19 已开机。ramoops53.txt 显示第一条 HFI 命令 id=0 seq=1 hdr=0x00100500，fw_init=0xbabeface。该值在 adreno_a6xx_gmu.c 中是 core <= 0x20010004 的启动成功标记，却命中 HFI 的 0xe00 复位掩码。下一版只在轮询时排除该旧固件成功值，保留超时、快照及其他复位检测。需实测确认。
实机 4.19 面板参数 mdss_dsi_j17_36_02_0a_dsc_video，显示移植先对照 Lagoon 的 mdss_mdp、DSI0、dispcc@af00000。尚未移植 DRM。

### #54 0aec53019 实测
2026-12-19 带 firmware_class.path=/vendor/firmware 临时启动，未检测到 ADB，手动返回 Fastboot。原厂 DTBO 已写回且读回 SHA-256 一致，4.19 开机完成、LTE 正常。指纹服务保留一枚记录，未实际解锁验证。
pstore 为空，无 /proc/last_kmsg，DropBox 和 vendor/diag 的记录均早于测试。不能判定第一条 HFI 应答或当前故障位置。下一版为前 16 个序号的同步请求增加 queued 和 processed 日志。processed 表示队列处理返回，仍需检查 rc 和后续初始化。

### #55 实测
ADB 未上线。ramoops55.txt 部分字符损坏，可辨首条 HFI queued seq=1、ACK Cannot find sender、Waiter 0x00100500。4.19 kgsl_hfi.c 按序号匹配，6.1 比较报文头。下一版只对旧版 ACK 比较 ID 和序号。原厂 DTBO 哈希、4.19、LTE 已恢复。

### #56 实测
第一条 HFI ACK 和 seq=4 处理成功，seq=5 id=30 在默认 GPU 档位设置超时。故障快照在 kgsl_iommu_enable_clk 路径出现停滞。原厂 DTBO 校验通过，4.19 和 LTE 恢复。实机原厂 GPU 节点存在 qcom,gpu-quirk-hfi-use-reg，下一版恢复此属性。

### #57 df90e40ac 实测
2026-12-19 原厂 qcom,gpu-quirk-hfi-use-reg 路径使 a6xx_gmu_gfx_rail_on 在 a6xx_hfi_start 前执行。ramoops57.txt 中约 22.12 秒 ADRENO Init，23.63 秒 GMU watchdog，后续栈可辨 a6xx_gmu_oob_set、gmu_core_fault_snapshot、kgsl_iommu_enable_clk。不能判定 #56 第五条消息的问题已解决。下步核对原厂 boot/slumber OOB 请求与应答位、上电投票和失败快照时钟路径。显示 DRM 尚未移植。
#55–57 均已测试并恢复。#57 恢复后读回原厂 DTBO 哈希一致，4.19 启动完成，LTE 正常，指纹记录一枚，未实测解锁。未写 boot。

### #58–61
#58 初始档位 253 MHz，上电请求 0x400000 无应答。#59–60 已实测增量构建。#61 按 4.19 提前加载 RSC/PDC，ramoops61.txt 可辨 HFI 序号 5 processed，随后 surfaceflinger 线程停滞。日志部分损坏，未确认出帧。已恢复原厂 DTBO 校验一致，4.19 启动完成。下一版记录首次 GPU 启动步骤。

### #62–64 GPU 里程碑
#62 最后可辨标记为 kgsl_mmu_start。#63 将 KGSL 的 reg 双 u32 解析改成 platform_get_resource，ADB、Zygote 恢复，GSL 打开节点返回 ENODEV。#64 dcbd48176 增加 zap-shader 引用 6.1 pil_gpu_mem，沿用 SCM 认证。带 firmware_class.path=/vendor/firmware 临时启动，实机 SurfaceFlinger SkiaGLRenderEngine::createContexts 报 OpenGL ES 3.2 V@0762.31.1，PFP 0x016ee197。此前 EGL_BAD_ALLOC 未再观察到。尚未验证离屏绘制、Vulkan 或实际出帧。SDM 仍持续 drmOpen failed，缺 /dev/dri/card0。#63/#64 pstore 空，依据本地 gl64.txt、probe63.txt、probe64.txt。
已恢复原厂 DTBO 并读回哈希一致，4.19 启动完成。下一阶段为 Lagoon SDE/DRM、J17 36-02-0A DSC 面板和 DSI0。保留 #64 作为对照。

### Phase 2B 显示驱动注册验证（#65–68）

- main #65 ecd5bb45a 添加 Lagoon DISP_CC，4.19 实机地址 0xaf00000，长度 0x20000。6.1 实测 af00000.clock-controller/driver 指向 disp_cc-sm6350，SurfaceFlinger GLES 3.2 仍正常创建。
- 分支 bringup/lagoon-display #68 91556afa8 已通过完整 Image 链接和实机注册检查。来源见 drivers/gpu/drm/lagoon/ORIGIN。#66 缺的 VBIF 头已补，#67 缺少 msm_fbdev_init/free，关闭 DRM_FBDEV_EMULATION，保留 FB_SIMPLE。暂不合并主线。
- #68 临时启动使用原 ramdisk 和 firmware_class.path=/vendor/firmware。ADB、Zygote、KGSL 节点正常，平台驱动目录出现 msm_drm、msmdrm_smmu、drm_dsi_ctrl、dsi_phy、msm-dsi-display、sde_rsc、sde_rsc_rpmh、sde_wb。仅 DISP_CC 确认绑定。无 /dev/dri/card0，SDM 仍报 drmOpen failed。记录见 Windows kgsl44/gl65.txt、gl68.txt、probe68.txt。两轮恢复原厂 dtbo，读回哈希一致，未写 boot。
- 下一步以 4.19 lagoon-sde.dtsi、lagoon-sde-display.dtsi、lagoon-sde-pll.dtsi 和 dsi-panel-j17-36-02-0a-dsc-video.dtsi 为依据。核对 SDE 0xae00000 IRQ 83、显示 SMMU、RSC、电源域、DSI0 0xae94000、PHY 0xae94400、10nm PLL 的父时钟与 6.1 ID。需转换双 cell 地址并确认 splash 内存、面板供电及复位 GPIO。尚未点屏。

### #69 40b61237d
实机 4.19 核对 SDE 五组 reg 及 SMMU SID/mask 800/2、801/0，已接入 6.1 DTS。Actions 50453973077 成功。临时启动 Zygote running，ae00000*/driver 与 /dev/dri/card0 均未出现，见 probe69.txt。已回刷原 DTBO 并校验。msm_drv.c add_display_components 对 qcom,sde-kms 解析 connectors，当前未提供，空 match 会返回 -ENODEV，实机未捕获具体 errno。下一步接入真实 sde_dsi 及 DSI0/PHY、J17 36-02-0A 面板，核对供电与 PLL，切勿仅重复测试 #69。

### #70 fe3514963
Actions 50455660332 成功。加入 J17 36-02-0A DSC、connectors、10nm PHY PLL 两路时钟、LCDB、WLED、refgen。实机 6.1 Zygote running，/sys/class/backlight/backlight 出现。probe70.txt 未见 drm_dsi_ctrl、dsi_phy、msm-dsi-display 或 msm_drm 绑定，缺 card0，composer 在 CreatePrimaryDisplay 崩溃。回刷原 DTBO 哈希一致，未写 boot。只有 pmsg-ramoops，无 kernel console。下一轮需捕获各 probe 返回码和 deferred supplier，检查 dispcc 与 PHY 时钟依赖、gdsc regulator 与 genpd 差异。此次用 SM6350_MX required-opps NOM 代替 4.19 S5A level，未验证实际投票，不能宣称点亮。仅针对 36-02-0A。

### #79 5c50b7ea8
修正 regdma poll 参数后，6.1 临时启动已创建 /dev/dri/card0、card0-DSI-1、renderD128 和 HWC display 4630946480857061761。第一次 modeset 进入 DSI enable，Android bootanim 启动。仍有两项阻碍：面板寄存器状态读取失败触发 PANEL_DEAD，system_server 的 android.display 线程反复崩溃，尚未达到 sys.boot_completed=1。临时测试完成后已回刷原 DTBO，哈希一致，4.19/LTE/指纹恢复。#78/#79 日志显示首次显示提交已走到 regdma flush。下一步可关闭仅用于 bring-up 的 ESD 状态检查并保留错误日志，再定位 android.display code -13 的服务权限。

### #80–86 首次完成 Android 启动及桌面合成排查

分支 bringup/lagoon-display。#80 关闭 J17 DCS ESD 检查仅供调试，仍复现 android.display / ILights.setLightState -13。#81 恢复 4.19 的 ae00000.qcom,mdss_mdp 路径后，6.1.128 的 sys.boot_completed 首次为 1，bootanim stopped，system_server 未重启。用户看见开机动画，随后背光亮但黑屏。复测 Awake 且 Launcher 有焦点，sdm81.txt 仍反复报 AtomicCommit -22。
#82 修正另五处 read_poll_timeout 参数顺序，#83 临时删除 sixzone 后仍失败。旧版 3104 字节与新版 4648 字节调色结构不兼容，待专门适配。#85 诊断版追到 sde_plane_validate_multirect_v2 选择 NONE 返回 -EINVAL，见 visible85.txt。#86 撤回临时行号诊断，恢复 sixzone，移除 Smart DMA rev/priority，仅提供物理 SSPP。与 #82 只差这两项 DTS 属性。
#86 a2d0d54ad，Actions 50470551083。visible86.txt 记录 6.1、sys.boot_completed=1、Awake、bootanim stopped，窗口焦点采样为 null。sdm86.txt 无 AtomicCommit 失败，仍有 disp_pcc 缺失和 Preferred mode 0 is disallowed。需实屏确认并延长观察，不能由日志断定桌面可见。诊断材料在 Windows gauguin-dev-workspace/kgsl44。原厂 DTBO 已读回校验。使用临时 boot，未写 boot/super。
仍为单一 120 Hz 模式，ESD 检查和多矩形复用暂关。仅 J17 36-02-0A。未确认触控、指纹、相机、通信和休眠唤醒在 6.1 可用。启动测试必须继续区分 6.1 与恢复后的 4.19。

### #86 实屏反馈与 #87 回退
用户确认 #86 动画后仍只有背光。复测 6.1 sys.boot_completed=1 且唤醒后 NotificationShade 拿到焦点，SDM AtomicCommit failed 计数 0。#87 关闭整个调色属性注册后，厂商 DPPS 反复提交 prop_id 0，启动回退到动画阶段，截图超时，已撤回这次改动。不要使用 #87。保留 #86 为可进入系统的对照。

### 暂停交接 · #88（2026-12-19）

**6.1 已能启动 Android，开机动画可见，动画结束后实屏只有背光。** 用户要求因预算暂停，等待明确继续指令。当前分支 bringup/lagoon-display，源码在 WSL Arch 的 /root/android_kernel_xiaomi_gauguin_6.1。

- #86 a2d0d54ad 为推荐对照。复测时 sys.boot_completed=1、bootanim stopped、NotificationShade 获焦。1080×2400 截图仅在内存统计，动画期灰度均值 2.48，锁屏期 128.24，锁屏有 99.6% 像素灰度不低于 16。系统可合成非黑画面，不能据此确认面板出图。4.19 的 8ddd662 修正 dma_fence 时间戳覆盖，6.1 已用 dma_fence_signal_timestamp_locked。
- [#88 9e95cf8df](https://github.com/RustleMaples/android_kernel_xiaomi_gauguin_6.1/actions/runs/50473171853) 限制为单 CRTC 和主 VIG。启动完成且 Awake，SurfaceFlinger 报 usesClientComposition=true，用户仍确认只有背光。单通道未解决问题，可能增加 GPU 负载。该实验改动仍在分支上，恢复多通道可仅还原该提交对 drivers/gpu/drm/lagoon/msm/sde/sde_kms.c 的修改。未开始 #89。
- 本地记录在 D:\Workspace\gauguin-dev-workspace\kgsl44，查 pixelrun86.txt、visible88.txt、sf88.txt、sdm88.txt。下轮建议对比动画与锁屏切换前后的 DSI 命令、WLED 亮度、帧提交、vblank 和 underrun 计数，核对显示控制器是否持续输出。保留厂商调色属性注册，参考 #87 回退记录。实际锁屏可见及灭屏唤醒均待验收。
- #88 结束已回刷原厂 DTBO，读回 SHA-256 c1a86b1cdc42a9531a3c0e178d057061e2f596f98bc88fc6bd1d3dfde9849a04。已恢复 4.19.325，启动完成，LTE 和指纹服务在线。未写 boot 或 super。

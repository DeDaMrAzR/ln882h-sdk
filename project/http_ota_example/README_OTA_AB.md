# LN882H A/B 双分区 OTA 升级说明（http_ota_example）

本文档描述 `http_ota_example` 工程的 **A/B 双分区原始固件 OTA** 方案（含失败自动回滚机制）。
该方案替代了旧版"OTA 临时分区 + XZ 解压恢复"的单备份区方案，核心目标是：**任何一次 OTA
失败（下载断电、CRC 校验失败、新固件无法启动、新固件功能异常）都不会导致设备变砖，
旧固件在整个升级过程中永不被擦除。**

---

## 1. Flash 分区布局

由 `cfg/flash_partition_cfg.json` 定义（编译时自动生成 `cfg/flash_partition_table.h`，
并同步改写 `gcc/ln882h.ld` 的 FLASH 区域）：

| 分区     | 起始地址    | 大小            | 说明                          |
|----------|-------------|-----------------|-------------------------------|
| BOOT     | 0x00000000  | 24 KB (0x6000)  | 2nd boot（`lib/boot_ln882h.bin`） |
| PART_TAB | 0x00006000  | 4 KB            | 分区表（运行时由 boot/app 读取） |
| APP      | 0x00007000  | 996 KB (0xF9000)| 固件槽 A                      |
| APP2     | 0x00100000  | 996 KB (0xF9000)| 固件槽 B                      |
| NVDS     | 0x001F9000  | 12 KB           | 升级状态/控制块（乒乓写）      |
| KV       | 0x001FC000  | 16 KB           | 键值参数                      |

## 2. XIP 执行与两槽共用链接地址

芯片通过 QSPI cache 映射执行 flash 代码（XIP）：`flash_cache_init(base)` 把虚拟地址
`0x10000000+X` 映射到 flash 物理偏移 `base+X`。

- APP 槽固件链接地址 = `0x10000000 + 0x7000 + 0x100`（0x100 = 256 字节镜像头）= **0x10007100**
- APP2 槽固件使用**完全相同的链接地址**，只是 boot 跳转前把 cache 窗口平移
  `flash_cache_init(APP2.start - APP.start)` = `flash_cache_init(0xF9000)`
- 因此**两个槽烧写的是同一份固件文件**，无需为 APP2 单独编译
- 运行时判断自己在哪个槽的唯一依据是 cache 基址寄存器
  `cache_flash_base_addr_getf()==0 → 槽A(APP)`，否则槽B(APP2)

> 依赖前提：flash 操作后调用 `flash_cache_init(cache_flash_base_addr_getf())` 恢复原窗口
> （`hal_flash.c` 已实现），KV/NVDS 读 flash 一律走 `hal_flash_read` 而非 cache 地址。

## 3. 升级状态机（NVDS）

### NV1_OTA_UPG_STATE（沿用旧偏移，新增 A/B 状态值）

| 值   | 宏                       | 含义                                   |
|------|--------------------------|----------------------------------------|
| 0x10 | UPG_STATE_AB_NORMAL      | 正常运行已确认固件                      |
| 0x11 | UPG_STATE_AB_TRYING      | 正在试运行未确认的新固件                 |
| 0x12 | UPG_STATE_AB_ROLLBACK_REQ| 应用层请求回滚（下次开机生效）           |
| 0x13 | UPG_STATE_AB_REQ_TRY     | 应用层请求试运行新槽（下次开机生效）      |

旧值 0~5（DOWNLOAD_OK/RESTORE_* 等）保留，legacy 布局工程继续使用。

### NV14_OTA_AB_INFO（新增，4 字节，单次原子写）

```
bit:  [7:0]  active_slot   当前持有启动权的槽(0=APP, 1=APP2)。正常态=已确认
                             固件所在槽；试运行态=正在试运行的新固件所在槽
      [15:8] try_slot      下次开机要试运行的槽(无试运行时=0xFF/NONE)
      [23:16]try_cnt       本次试运行已连续开机的次数（自动回滚关闭时饱和在0xFF）
      [31:24]flags         功能开关位域。bit0=OTA_AB_FLAG_AUTO_RB_DIS：
                            1=关闭"3次未确认自动回滚"；擦除态 0xFF 即默认关闭，
                            由应用层 ota_ab_auto_rollback_enable() 决定是否打开
```

### 2nd boot 每次开机的决策（ota_boot_upgrade_agent）

```
读取 NV1/NV14
├─ 0x13 AB_REQ_TRY 或 0x11 AB_TRYING：
│    目标槽 = NV14.try_slot
│    ├─ TRYING 且 try_cnt >= 3(OTA_AB_MAX_BOOT_RETRY) 且已使能自动回滚
│    │     → 新固件连续 3 次开机都未能调用确认（大概率起不来/连不上）
│    │       自动回滚：全量校验另一槽(旧固件)，active 切回旧槽并跳转它
│    │       （默认关闭：NV14 flags bit0，由 ota_ab_auto_rollback_enable() 打开）
│    ├─ 校验目标槽镜像：第 1 次(try_cnt==0)做 全镜像 CRC32；
│    │   重试时只做 镜像头CRC（加快反复重启场景的回滚速度）
│    │   ├─ 校验失败 → 放弃本次试运行，直接启动 active 旧固件
│    │   └─ 校验通过 → 先写 NV14{active=新槽, try=新槽, cnt+1}，再置 NV1=TRYING
│    │                 （active 在试运行期间指向新槽），flash_cache_init(按槽)后跳转
├─ 0x12 AB_ROLLBACK_REQ：全量校验另一槽 → 跳转它并维持其为 active
└─ 其他/首次开机：启动 active 槽；若 active 槽镜像头损坏且另一槽完整，
     自愈切换到另一槽
```

### 试运行失败自动回滚（3 次计数）逐步分解

> **默认关闭。** 客户设备电源不稳定时，试运行窗口内的快速连续上下电也会被计入
> 开机次数，健康的新固件会被误判回滚——因此该机制**默认不启用**，由应用层评估后
> 调用 `ota_ab_auto_rollback_enable(LN_TRUE)` 显式打开（`AT+OTA_STATUS` 可查看
> 当前开关状态）。以下时间线均为**已使能**时的行为。

以槽 A 运行已确认的 v0.1、OTA 下载 v0.2 到槽 B 为例，最坏情况（新固件一直起不来）
的完整开机时间线：

```text
[应用层]  v0.2 → 槽B(非运行槽)  头CRC + 全镜像CRC ✓
          写 NV14{active:A, try:B, cnt:0} → 写 NV1=REQ_TRY → 重启
             │
[boot #1] NV1=REQ_TRY, cnt=0 → 全量CRC校验槽B ✓
          写 NV14{active:B, try:B, cnt:1}, NV1=TRYING → 跳转B
             │  新固件没跑到应用层自检就崩溃/死机 → 复位
             ▼
[boot #2] NV1=TRYING, cnt=1 < 3 → 只验镜像头 ✓ → cnt=2 → 跳转B → 又崩溃
             ▼
[boot #3] NV1=TRYING, cnt=2 < 3 → 只验镜像头 ✓ → cnt=3 → 跳转B → 又崩溃
             ▼
[boot #4] NV1=TRYING, cnt=3 ≥ 3 → 判定：新固件连续 3 次开机都没能在应用层
          调用 ota_ab_confirm()——它根本跑不到那儿
             │
          全量CRC校验槽A（旧固件，试运行期间从未被擦）✓
          写 NV14{active:A, try:NONE, cnt:0}, NV1=NORMAL → 跳转A
             ▼
          ✔ v0.1 恢复运行，设备救回（重新下发 OTA 可再试）
```

关键设计点：

1. **计数器存在 NVDS（NV14.try_cnt），不依赖固件自己计数。** 2nd boot 在每次跳转
   试运行固件前把它 +1；新固件哪怕第一行就 hardfault 也无法阻止计数增长——这是该
   机制能兜住"起不来的固件"的根本原因。
2. **每个写点幂等。** 固定顺序先 NV14 后 NV1：两写之间掉电，NV1 仍是旧状态，下次
   开机重入同一分支、重算出同样的决策；最坏结果只是计数多 1，不存在"跳转未校验
   镜像"的路径。
3. **首次全量校验、重试只验镜像头。** 全镜像 CRC（约 600KB）只在 cnt==0 时做一次；
   崩溃循环中每次开机只花头部校验的时间，回滚更快（flash 内容不会自己变化）。
4. **与人工回滚互补不重叠。** 自动回滚只负责"连自检都跑不到"的死固件；固件能跑
   但功能异常，由应用层 `ota_new_image_self_check()` 判定后走 `ota_ab_rollback()`。

已知取舍：

- 计的是**开机次数**而非崩溃次数：试运行窗口内（上电到自检确认之间）快速连续
  上下电 3 次也会触发回滚。客户设备电源不稳定时恰是这种场景——健康的新固件会被
  误判，所以该机制**默认关闭**，由写 APP 的人确认自己的固件总能跑到自检点、且
  需要崩溃循环兜底时，才调用 `ota_ab_auto_rollback_enable(LN_TRUE)` 打开。
  关闭期间计数器饱和在 0xFF，不会回绕、永不触发。
- 阈值 `OTA_AB_MAX_BOOT_RETRY`（当前 3）在 `components/fota/ota_agent/ota_types.h` 可调。
- 两槽同时损坏才无路可退：试运行期间旧槽只读不写；boot 对此的处理是留在当前槽
  等待再次 OTA。

> 配图：`ota_ab_rollback_diagram.html`（与本文件同目录，浏览器打开）——彩色全过程
> 时间线、boot 决策流程图、掉电分析表。

## 4. 掉电安全性分析（防变砖的关键）

一次完整 OTA 的写入顺序为：**下载镜像到备用槽 → 下载完校验（头 CRC + 全镜像 CRC）→
写 NV14 → 写 NV1=REQ_TRY → 重启**。任一时刻掉电：

| 掉电时机                | 重启后行为                                        | 结果     |
|-------------------------|--------------------------------------------------|----------|
| 下载中/校验前           | NV1/NV14 未变，boot 照常启动旧固件                 | 升级未生效，无影响 |
| 校验失败（传输损坏）     | 不写 NVDS；立即重启恢复系统（OTA 期间可能已释放资源） | 升级被拒绝，重启后照常运行旧固件 |
| 状态提交失败（NVDS 出错） | 无条件重启；NV1 未写成功则 boot 走默认分支启动旧固件 | 升级未生效，系统恢复完整 |
| 写完 NV14、NV1 未写      | NV1 仍为旧状态，boot 走默认分支启动 active 旧固件   | 升级未生效 |
| NV1=TRYING 后反复重启    | try_cnt 递增，≥3 次且已使能自动回滚则回滚旧固件（默认关闭） | 自动恢复（需使能） |
| 试运行中应用层自检失败    | 应用层 `ota_ab_rollback()` 置 NV1=ROLLBACK_REQ 并重启 | 手动回滚 |
| NVDS 写入本身掉电        | NVDS 为乒乓双区+标志扇区，最多丢最后一次写入，不会凭空造出危险状态 | 安全 |

所有分支重复进入均幂等；最坏结果是"本次升级未生效"，不存在"启动了未校验镜像"的路径。

## 5. 应用层 API（`components/fota/ota_agent/ota_agent.h`）

```c
int  ota_ab_is_supported(void);          /* 布局中存在 APP2 分区返回 LN_TRUE */
uint8_t ota_ab_running_slot(void);       /* 0=APP槽 1=APP2槽（读 cache 基址寄存器） */
int  ota_ab_get_status(ota_ab_status_t*);/* state/active/try/cnt/running 快照 */
int  ota_ab_request_try(uint8_t slot);   /* 请求下次开机试运行 slot（OTA 下载校验后调用）*/
int  ota_ab_confirm(void);               /* 新固件自检通过后确认（仅 TRYING 态可调用）*/
int  ota_ab_rollback(void);              /* 请求回滚，成功后调用方负责重启 */
int  ota_ab_auto_rollback_enable(uint8_t en); /* "3次未确认自动回滚"开关，默认关闭，应用层决定是否打开 */
int  ota_ab_auto_rollback_is_enabled(void);   /* 查询该开关当前状态（AT+OTA_STATUS 亦可见） */
```

`app/usr_app.c` 内置了使用模板：

- `ota_new_image_self_check()`：**项目自定义自检**（当前示例只查 `netdev_got_ip()`，
  请按实际产品补充：传感器/执行器通信、业务服务器连通、关键参数读写等）；
- `ota_ab_post_process()`：开机联网后 3 秒执行——处于 TRYING 态时，自检通过 →
  `ota_ab_confirm()` 转正；自检失败 → `ota_ab_rollback()` + `ln_chip_reboot()` 回滚。

> 若已调用 `ota_ab_auto_rollback_enable(LN_TRUE)` 使能自动回滚，即使应用层自检
> 代码永远执行不到（新固件早期 hardfault），boot 侧 try_cnt≥3 的强制回滚仍然兜底。

## 6. AT 命令

| 命令                              | 说明                                        |
|-----------------------------------|---------------------------------------------|
| `AT+START_HTTPC_OTA=<uri>`        | 从 HTTP 服务器下载固件到备用槽并自动进入试运行（下载结束后无论校验/提交成败均重启恢复系统） |
| `AT+OTA_STATUS`                   | 查询 A/B 状态（state/运行槽/active/try/次数/自动回滚开关） |
| `AT+OTA_CONFIRM`                  | 手动确认当前试运行固件                        |
| `AT+OTA_ROLLBACK`                 | 手动回滚到另一槽（校验通过后自动重启）          |

典型日志关键行：`ota_ab_post_process` 打印 `OTA A/B: state=...`，升级提交时打印
`ota request committed, rebooting...`。

## 7. 镜像产物（编译输出 `build-http_ota_example-release/bin/`）

| 文件                                | 用途                                          |
|-------------------------------------|-----------------------------------------------|
| `flashimage.bin`                    | 整片出厂镜像（boot+分区表+APP 槽固件+NVDS/KV 初值） |
| `flashimage-ota-orig-vX.Y.bin`      | **A/B OTA 服务器用文件**。原始未压缩，与 flashimage 的 APP 区**字节级完全一致**（含 256 字节镜像头） |
| `flashimage-ota-xz-vX.Y.bin`        | XZ 压缩 OTA 镜像，仅供旧布局（OTA 临时分区）工程使用，本工程不用 |

版本号 X.Y 来自 `cfg/proj_config.h` 的 `FLASH_IMAGE_VER_MAJOR/MINOR`。
**每次发布请递增版本号**：下载预检会拒绝"与当前运行版本相同"的镜像。

## 8. 首次启用步骤（必读）

1. **用 Keil 重编 2nd boot**：打开 `project/bootcode/bootload/keil_ln882h/boot_ram.uvprojx`
   编译，把生成的 `boot_ram.bin` 拷贝覆盖 `lib/boot_ln882h.bin`。
   > 当前仓库里的 `lib/boot_ln882h.bin` 仍是**旧版 boot**：跳转时固定
   > `flash_cache_init(0)`，只会启动 APP 槽——不会变砖，但 A/B 试运行/回滚不会生效
   > （APP2 固件永远不会被启动）。共享源码 `ota_agent.c/ota_port.c/ota_image.c/
   > flash_partition_mgr.c/ln_nvds.c/main.c` 均已同步修改，Keil 直接重编即可。
2. 重跑 `python3 .\start_build.py rebuild`，重新生成含新 boot 的 `flashimage.bin`。
3. 产线/烧录器 **全片擦除后** 刷 `flashimage.bin`（APP2 槽初始为 0xFF，首次 OTA 时才写入）。

## 9. 旧设备迁移警告

**旧分区布局（APP 1200KB/OTA 680KB/NVDS@0x1E9000/...）的存量设备，无法通过 OTA 升级到
本新布局**：分区表、NVDS、KV 的物理地址全部变化，OTA 过程本身依赖这些分区。
存量设备迁移必须走一次性产线重刷（JFlash 全片擦除 + 新 `flashimage.bin`）。

## 10. 其他工程兼容性

2nd boot 按运行时读到的分区表自动分发：存在 **APP2 分区 → A/B 代理**；否则存在
**OTA 分区 → 旧版 XZ 恢复流程**（如 `combo_mcu_basic_example`）。旧布局工程源码零改动，
行为不变。bootload 的 ramcode 逃生通道（awo r_idle_reg 魔数 0xaeaebebe）保持不变。

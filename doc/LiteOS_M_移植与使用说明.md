# LN882H SDK LiteOS-M 移植与使用说明

> 本 SDK 在原有 FreeRTOS 的基础上，**并行移植了 OpenHarmony LiteOS-M 内核**。
> 两套内核通过统一的 OSAL（OS 抽象层）共存，业务代码（wifi/ble/lwip/at 等）**无需改动**
> 即可在两个内核之间切换。本文面向二次开发客户，说明目录结构、内核切换方法、
> **与 FreeRTOS 的关键差异**以及编译方式。

---

## 1. 概述

- LiteOS-M 内核源码（OpenHarmony `kernel_liteos_m`）已**内置在仓库**中：
  `components/kernel/LiteOS_M/`，与 `components/kernel/FreeRTOS/` 平级。
- 上层通过 `OS_*` 系列 API（`osal.h`）访问内核能力，OSAL 在编译期根据宏选中后端：
  - 定义 `__CONFIG_OS_LITEOS_M` → 使用 `LiteOS_M_Adapter`（LOS 原生 API 实现）
  - 定义 `__CONFIG_OS_KERNEL RTOS_FREERTOS` → 使用 `FreeRTOS_Adapter`（默认，行为不变）
- 适配层采用 **LOS 原生 API（非 CMSIS-RTOS2）**，接口契约与 `FreeRTOS_Adapter` 完全一致。

```
                 ┌──────────────────────────────────────────┐
   业务代码 ──►   │ osal.h  (OS_Thread/Mutex/Sem/Queue/Timer) │
   (wifi/ble/    │   __CONFIG_OS_LITEOS_M ─► LiteOS_M_Adapter │ ──► LiteOS-M 内核 (LOS_*)
    lwip/at)     │   __CONFIG_OS_KERNEL   ─► FreeRTOS_Adapter │ ──► FreeRTOS 内核 (xTask*)
                 └──────────────────────────────────────────┘
```

## 2. 目录结构

```
components/kernel/
├── FreeRTOS/             # 原 FreeRTOS 内核源码（保持不变）
├── FreeRTOS_Adapter/     # FreeRTOS 的 OSAL 实现
├── LiteOS_M/             # 【新增】LiteOS-M 内核源码（精简子集：kernel/arch/utils/kal/...）
├── LiteOS_M_Adapter/     # 【新增】LiteOS-M 的 OSAL 实现（19 个文件）
│   ├── liteosm_common.{c,h}     # 类型/堆(LOS_Mem)/临界区(LOS_Int)/errno/SysTick
│   ├── liteosm_thread.{c,h}     # LOS_Task*，优先级映射
│   ├── liteosm_semaphore.{c,h}  # LOS_Sem*
│   ├── liteosm_mutex.{c,h}      # LOS_Mux*（原生递归）
│   ├── liteosm_queue.{c,h}      # LOS_Queue* (WriteCopy/WriteHeadCopy/ReadCopy)
│   ├── liteosm_timer.{c,h}      # LOS_Swtmr*
│   ├── liteosm_time.h           # LOS_TickCountGet + tick 频率
│   ├── liteosm_debug.h / liteosm_errno.h / liteosm_cpuusage.h
│   ├── target_config.h          # ★ LiteOS-M 配置（等价于 FreeRTOSConfig.h）
│   └── README.md                # 适配层设计说明（含 7 个编译坑记录）
└── osal/osal.h           # ★ 单点开关：根据宏二选一
```

## 3. 如何选择内核

内核选择由**工程的 `cfg/proj_config.h`** 决定（OSAL 通过 `osal.h` → `proj_config.h` 引入）：

```c
// 用 LiteOS-M：
#define __CONFIG_OS_LITEOS_M

// 用 FreeRTOS（默认）：
#define __CONFIG_OS_KERNEL          RTOS_FREERTOS
```

> 没有任何工程默认定义 `__CONFIG_OS_LITEOS_M`，所以**现有 FreeRTOS 工程完全不受影响**。

选择工程则在**顶层 `CMakeLists.txt`** 的 `USER_PROJECT` 区注释/取消注释：

```cmake
set(USER_PROJECT  liteos_m_demo)   # 最小内核点亮（无 wifi/ble）
# set(USER_PROJECT  liteos_m_wifi) # WiFi STA+AP，跑在 LiteOS-M 上
# set(USER_PROJECT  liteos_m_combo)# WiFi + BLE 双栈，跑在 LiteOS-M 上
```

提供的 3 个 LiteOS 示例工程：

| 工程 | 对应 FreeRTOS 工程 | 说明 |
|---|---|---|
| `project/liteos_m_demo` | （无） | 最小内核点亮：2 个任务 + FPU 跨切换验证 |
| `project/liteos_m_wifi` | `wifi_mcu_basic_example` | WiFi STA+AP + lwip，全栈跑在 LiteOS-M |
| `project/liteos_m_combo` | `combo_mcu_basic_example` | WiFi + BLE 双栈，跑在 LiteOS-M |

---

## 4. ★ 与 FreeRTOS 的关键差异（二次开发必读）

业务代码使用 `OS_*` 接口时**无需关心**下面这些差异；但若你**直接使用内核原生 API**
（`LOS_*` / `xTask*`）或调试行为有疑问，请务必注意：

### 4.1 任务优先级方向相反 ⚠️
- FreeRTOS：**数值越大优先级越高**。
- LiteOS：**数值越小优先级越高**（0 最高，31 最低）。
- OSAL 已做映射（`liteosm_thread.c::os_priority_to_los`），把 `OS_Priority` 散布到 7..31，
  留出 0..6 给 LOS 内部高优先级任务：

  | OS_Priority | LOS 数值 |
  |---|---|
  | REAL_TIME(6) | 7 |
  | HIGH(5) | 11 |
  | ABOVE_NORMAL(4) | 15 |
  | NORMAL(3) | 19 |
  | BELOW_NORMAL(2) | 23 |
  | LOW(1) | 27 |
  | IDLE(0) | 31 |

  **若你直接调 `LOS_TaskCreate`，记得优先级数值是“小=高”。** 最多 32 级（`LOSCFG_BASE_CORE_TSK_PRIOR`）。

### 4.2 句柄语义：0 是合法值 ⚠️
- FreeRTOS 句柄是指针，`NULL` 表示无效。
- LiteOS 句柄是 `UINT32` 索引，**0 是合法句柄**。
- 因此 OSAL 用 `OS_INVALID_HANDLE = 0xFFFFFFFFU`（而非 NULL）作为“无效”标记。
  **不要用 `if (handle != NULL)` 判断 LOS 句柄有效性**，应使用 `OS_INVALID_HANDLE`。

### 4.3 递归互斥锁
- LiteOS 的 `LOS_Mux` **原生支持同一任务递归上锁**（内部 muxCount + owner）。
- 因此 OSAL 的 `OS_Mutex*` 与 `OS_RecursiveMutex*` 映射到**同一组** `LOS_Mux*` API。

### 4.4 软件定时器
- **单次定时器**映射到 `LOS_SWTMR_MODE_NO_SELFDELETE`（触发后休眠、可重启、不自动删除），
  匹配 FreeRTOS 单次语义；**不是** `LOS_SWTMR_MODE_ONCE`（后者会自删除）。
- **周期单位是 ms**（按 `los_swtmr.h` 文档）。`OS_TimerChangePeriod` 内部用
  stop+delete+recreate+start 实现，**改周期一定会重新启动**（WiFi 协议栈依赖此行为重投超时）。

### 4.5 队列支持“插队”
- `OS_QueueSendToFront` 映射到 `LOS_QueueWriteHeadCopy`（真·队头插入，CMSIS 做不到）。
- LOS 的 `WriteCopy/ReadCopy` 每次需传 size，OSAL 已把 `itemSize` 存入 `OS_Queue_t` 自动处理。

### 4.6 临界区
- `OS_ENTER_CRITICAL/EXIT_CRITICAL` 基于 `LOS_IntLock/LOS_IntRestore`（关中断）+ 全局嵌套计数
  `g_ln_crit_nest`，单核 Cortex-M4F 安全。语义与 FreeRTOS 的 `taskENTER_CRITICAL` 一致。

### 4.7 堆（内存）
- LiteOS 系统堆采用**外部堆模式**（`target_config.h` 里 `LOSCFG_SYS_EXTERNAL_HEAP=1`），
  池指向链接脚本 `ln882h.ld` 提供的 `heap0_start..heap0_end`——**与 FreeRTOS heap_5 同一区域**，
  所以 RAM 占用与 FreeRTOS 基本一致（wifi 约 136KB / combo 约 152KB RAM0）。
- `OS_Malloc/OS_Realloc/OS_Free` → `LOS_MemAlloc/Realloc/Free(g_ln_liteos_mem_pool, ...)`。
- `OS_GetFreeHeapSize` 通过 `LOS_MemInfoGet` 取 `totalFreeSize`。
- `OS_DefineHeapRegions()` 内部调用 `LOS_KernelInit()`（完成 LOS 内存池初始化）。

### 4.8 errno
- LiteOS 没有 FreeRTOS 那种线程局部存储（TLS），OSAL 的 errno 是**全局变量**
  （`OS_GetErrno/OS_SetErrno`）。多线程下语义与 FreeRTOS 略有不同，一般不影响使用。

### 4.9 启动流程对照

| 步骤 | FreeRTOS | LiteOS-M |
|---|---|---|
| 内核初始化 | `OS_DefineHeapRegions()` → `vPortDefineHeapRegions` | `OS_DefineHeapRegions()` → `LOS_KernelInit()` |
| 创建任务 | `OS_ThreadCreate()` → `xTaskCreate` | `OS_ThreadCreate()` → `LOS_TaskCreate` |
| 启动调度器 | `OS_ThreadStartScheduler()` → `vTaskStartScheduler()` | `OS_ThreadStartScheduler()` → `LOS_Start()` |

> `liteos_m_demo/app/main.c` 是最直观的参考：它直接用 `LOS_KernelInit` + `LOS_MemInit` + `LOS_Start`
> 点亮内核；而 `liteos_m_wifi`/`liteos_m_combo` 走 OSAL，与 FreeRTOS 版 main.c 几乎逐行一致。

---

## 5. `target_config.h` 关键配置（等价 FreeRTOSConfig.h）

文件：`components/kernel/LiteOS_M_Adapter/target_config.h`。重点项：

| 配置 | 值 | 说明 |
|---|---|---|
| `LOSCFG_ARCH_CORTEX_M4` / `LOSCFG_ARCH_FPU_ENABLE` | 定义 | Cortex-M4F，上下文切换保存 S0-S31+FPSCR（硬浮点编译必选） |
| `LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT` | **0** | **关键**：保留工程静态向量表，不让 LOS 重定位 VTOR 覆盖 WiFi 中断（MAC/UART/TIMER） |
| `OS_SYS_CLOCK` | 160000000 | 160MHz（用于编程 SysTick reload） |
| `LOSCFG_BASE_CORE_TICK_PER_SECOND` | 1000 | 1kHz tick（1ms，与 FreeRTOS 基线一致） |
| `LOSCFG_BASE_CORE_TSK_PRIOR` | 32 | 优先级级数 |
| `LOSCFG_BASE_CORE_TSK_LIMIT` | 32 | 最大任务数（wifi+lwip+app 需余量） |
| `LOSCFG_BASE_CORE_SWTMR_LIMIT` | **48** | **关键**：软件定时器上限。默认仅 5，WiFi 协议栈会触发“Create timer failed” |
| `LOSCFG_BASE_IPC_SEM/MUX/QUEUE_LIMIT` | 64/48/48 | 信号量/互斥锁/队列池大小 |
| `LOSCFG_SYS_EXTERNAL_HEAP` | 1 | 外部堆，指向 `heap0`（见 4.7） |

> tick HW 源为 SysTick；`SysTick_Handler` 由 `liteosm_common.c` 以**强符号**提供，调用 `OsTickHandler()`。

---

## 6. 启动文件差异（重要）

每个 LiteOS 工程用自己的 `startup/startup_ln882h_gcc.c`，其中**核心异常向量直接指向 LOS 的 `Hal*` 符号**：

```
PendSV  -> HalPendSV        (los_dispatch.S 中的纯汇编上下文切换，必须直连，不能包 C 函数)
SVC     -> HalExcSvcCall
SysTick -> SysTick_Handler  (liteosm_common.c 强符号 -> OsTickHandler)
NMI/HardFault/MemManage/BusFault/UsageFault -> HalExc*
```

⚠️ **LiteOS 工程的 `startup_ln882h_gcc.c` 与 FreeRTOS 版不可混用**：
- FreeRTOS 版用通用 CMSIS 名（`PendSV_Handler` 等 weak 符号），靠 `FreeRTOSConfig.h` 的宏重映射。
- LiteOS 版在静态向量表里**直接写死** `Hal*` 符号，并依赖 `LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT=0` 保留设备中断行。

新建 LiteOS 工程时，请从 `liteos_m_demo/wifi/combo` 拷贝该启动文件，勿复用 FreeRTOS 版。

---

## 7. 已知 stub 接口（监控类，不阻塞功能）

以下 OSAL 接口在 LiteOS 适配层当前为占位实现，**不影响编译与基本功能**，按需补齐：

| 接口 | 现状 | 补齐方法 |
|---|---|---|
| `OS_SemaphoreGetCount` | 返回 0 | LOS 无直接计数查询，可维护计数 |
| `OS_MutexGetOwner` | 返回 invalid | LOS 无 owner 查询 |
| `OS_QueueMessagesWaiting` | 返回 0 | `LOS_QueueInfoGet` 取计数 |
| `OS_ThreadGetStackMinFreeSize` | 返回 0 | `LOS_TaskInfoGet` → `TSK_INFO_S` 栈水位 |
| `OS_ThreadIsSchedulerRunning` | 恒 1 | LOS 无直接 API |
| `osGetCPUUsage` | 返回 0 | LOS 任务运行时统计 |
| `OS_HeapSizeGet` | 返回 heap0 总大小 | `LOS_MemPoolSizeGet` |

---

## 8. 编译方法（GCC）

与 FreeRTOS 工程完全一致，仅 `USER_PROJECT` 不同。

环境要求：`CROSS_TOOLCHAIN_ROOT`（arm-none-eabi-gcc 根）、`python3`、`ninja`、`cmake`。

```bash
# 1) 在顶层 CMakeLists.txt 选工程（见第 3 节），或直接保持示例默认
# 2) 构建
python3 start_build.py rebuild
#    其它动作：clean / config / build / jflash
```

产物（在 `build-<工程>-release/bin/`）：
- `<工程>.elf` / `<工程>.bin`
- `flashimage.bin`（含 bootloader + 分区表 + APP，可直接烧录）
- `flashimage-ota-xz-v0.1.bin`（OTA 镜像）

已验证 GCC 编译通过的工程（arm-none-eabi-gcc 10.2.1）：

| 工程 | FLASH 占用 | RAM0 占用 |
|---|---|---|
| liteos_m_demo | ~47 KB text | 极小 |
| liteos_m_wifi | 33.4% (~401 KB) | 45.3% (~137 KB) |
| liteos_m_combo | 54.2% (~650 KB) | 50.3% (~152 KB) |

回归验证：原 FreeRTOS 工程（`combo_mcu_basic_example` 等）在本次改动后**仍正常编译**，
OSAL 开关改动对 FreeRTOS 路径零影响。

---

## 9. 移植要点回顾（给维护者）

1. 内核源码精简子集放在 `components/kernel/LiteOS_M/`（排除了 testsuites/tools 等非构建目录）。
2. 各 LiteOS 工程的 `CMakeLists.txt`/`ProjModuleCollect.cmake` 里：
   `set(LITEOS_M_ROOT ${COMP_KERNEL_DIR}/LiteOS_M ...)` 指向内置内核。
3. 顶层 `CMakeLists.txt` 有 `if(DEFINED LITEOS_M_ROOT)` 块，为 lwip/dhcpd/ln_at 等组件
   全局暴露 LOS 头文件路径——FreeRTOS 工程不定义该变量，故该块被跳过。
4. 适配层移植时踩过的 7 个坑见 `LiteOS_M_Adapter/README.md`（类型头位置、`OS_FAIL` 宏冲突、
   SWTMR 必须有值等），均已固化在代码中，二次开发无需重复处理。

## 10. 待办（后续）

- [ ] Keil（`.uvprojx`）编译支持（工程文件已随示例拷入，未验证）。
- [ ] 硬件上板验证（任务书标注“后续再考虑”）。
- [ ] tickless 低功耗与 FreeRTOS 的对照（FreeRTOS 用 `ln_pm_rtos_pre/post_sleep_proc` 钩子，
      LiteOS 侧待对接 `LOS_KernelRegisterIdleHook` / 低功耗钩子）。
- [ ] 第 7 节 stub 接口按实际使用情况补齐。

# LiteOS\_M\_Adapter — LN882H OSAL → LiteOS-M (LOS 原生 API) 适配层

> 阶段 2 核心交付。把 `osal.h` 暴露的 `OS_*` 接口在 **LiteOS-M** 上用 **LOS 原生 API** 重新实现，
> 使现有 wifi/ble/lwip 等组件**不改业务代码**即可从 FreeRTOS 切到 LiteOS-M。
>
> 设计稿见仓库根 `openharmony鸿蒙适配认证计划.md` 的「阶段 2.1」。

## 方案：LOS 原生 API（非 CMSIS）

经核对，本适配层**改用 LiteOS 原生 `LOS_*` API**，理由：
- 不依赖 `third_party/cmsis`（标准 `cmsis_os2.h` 不在 `kernel_liteos_m` 仓库内，需全量 OH 树）；
- LOS 接口更全（如 `LOS_QueueWriteHeadCopy` 支持队头插入）；
- 全部头文件已在本地 `kernel_liteos_m` clone 内，可逐个精确核对签名。

## 文件清单（全部已落地）

| 文件 | 对应 FreeRTOS_Adapter | 状态 |
|---|---|---|
| `liteosm_common.h/.c` | freertos_common.* | ✅ 类型/堆(LOS_Mem)/临界区(LOS_Int) + errno/cpuusage stub |
| `liteosm_thread.h/.c` | freertos_thread.* | ✅ LOS_Task*，优先级映射 |
| `liteosm_semaphore.h/.c` | freertos_semaphore.* | ✅ LOS_Sem* |
| `liteosm_mutex.h/.c` | freertos_mutex.* | ✅ LOS_Mux*（含递归） |
| `liteosm_queue.h/.c` | freertos_queue.* | ✅ LOS_Queue* (WriteCopy/WriteHeadCopy/ReadCopy) |
| `liteosm_timer.h/.c` | freertos_timer.* | ✅ LOS_Swtmr* |
| `liteosm_time.h` | freertos_time.h | ✅ LOS_TickCountGet + LOS tick 频率 |
| `liteosm_debug.h` | freertos_debug.h | ✅ 内核无关，原样复制 |
| `liteosm_errno.h` | freertos_errno.h | ✅ 全局 errno（LOS 无 TLS） |
| `liteosm_cpuusage.h` | freertos_cpuusage.h | ✅ stub（定义在 common.c） |

> 构建开关：`osal.h` 用 `__CONFIG_OS_LITEOS_M` 选中本适配层；**默认未定义，现有 FreeRTOS 构建不受影响**。

## 隔离编译校验：已通过 ✅（2026-07-28）

用 LN882H 的 arm-none-eabi-gcc（GCC 10）+ 真实 `kernel_liteos_m` 头文件对全部 6 个 `.c` 做 `-fsyntax-only` 编译，**0 error 通过**。过程中抓出并修复 6 类问题（见下）。这套 include 路径 + 宏定义**直接用于阶段 1 的 CMake 接线**：

```
arm-none-eabi-gcc -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb -std=c99 \
  -DLN882H -D__CONFIG_OS_LITEOS_M \
  -I<SDK>/components/kernel \
  -I<SDK>/components/kernel/LiteOS_M_Adapter \
  -I<SDK>/mcu/ln882h \
  -I<SDK>/mcu/CMSIS_5.3.0 \
  -I<SDK>/components/utils \
  -I<SDK>/project/<proj>/cfg \
  -I<SDK>/components/libc \
  -I<KM>/kernel/include \
  -I<KM>/arch/include \
  -I<KM>/arch/arm/include \
  -I<KM>/arch/arm/cortex-m4/gcc \
  -I<KM>/utils \
  -I<KM>/kal \
  <adapter>.c
```
（`<SDK>` = 本仓库根，`<KM>` = 旁侧 `kernel_liteos_m` clone）

**编译校验中抓出并修复的问题**：
1. `./LiteOS_M_Adapter/...` 相对包含需父目录 `-Icomponents/kernel`（与 FreeRTOS_Adapter 同机制）。
2. `ln882h.h` 依赖 `core_cm4.h` → 加 `-Imcu/CMSIS_5.3.0`。
3. `ln882h.h` 设备类型检查 → 需 `-DLN882H`（CMake 里 `add_compile_definitions(LN882H)`）。
4. **`los_typedef.h`/`los_errno.h` 在本 LiteOS-M 树里不存在**；UINT32/VOID/UINTPTR/LOS_OK 都在 `utils/los_compiler.h`，改 include 它。
5. `LOSCFG_BASE_CORE_SWTMR` 必须有值（`1`），不能是空宏（`los_config.h` 做 `==1` 判断）。
6. **`OS_FAIL` 命名冲突**：`los_compiler.h` 定义遗留宏 `OS_FAIL=1`/`OS_ERROR=-1`/`OS_INVALID=-1`，与 `OS_Status` 枚举值撞名 → 在枚举前 `#undef`（LOS 内核是独立编译单元，不受影响）。
7. `LOS_WAIT_FOREVER/LOS_NO_WAIT` 仅在 `los_task.h` 定义，`liteosm_time.h` 没引入 → `OS_CalcWaitTicks` 改用等价值（`OS_WAIT_FOREVER`/`0`）。

## 关键设计点（均已对照真头文件）

- **接口契约不变**：所有 `OS_*` 函数签名、结构体名与 `FreeRTOS_Adapter` 一致；上层零改动。
- **invalid 句柄**：LOS 句柄是 `UINT32` 索引且 **0 是合法值**，故 `OS_INVALID_HANDLE = 0xFFFFFFFFU`（而非 NULL）。
- **优先级映射**：`OS_Priority`(0..6，大=重要) → LOS(0..31，小=高)，散布到 7..31，留 0..6 给 LOS 内部任务；可调，见 `liteosm_thread.c::os_priority_to_los`。
- **任务入口**：LOS 入口签名为 `VOID*(UINT32)`，SDK 入口为 `void(void*)`；32 位 Cortex-M4F 上 r0 寄存器一致，强转 ABI 安全。
- **递归互斥**：LOS `LOS_Mux` 原生支持同任务递归上锁（muxCount+owner），故 `OS_Mutex*` 与 `OS_RecursiveMutex*` 映射同一组 `LOS_Mux*`。
- **单次定时器**：映射到 `LOS_SWTMR_MODE_NO_SELFDELETE`（触发后休眠、可重启、不自动删除），匹配 FreeRTOS 单次语义；非 `LOS_SWTMR_MODE_ONCE`（后者会自删除）。
- **定时器周期**：按 `los_swtmr.h` 文档 interval 单位为 **ms**，直接传 `periodMS`；**阶段 1 实测确认单位**。
- **队列**：`itemSize` 存入 `OS_Queue_t`（LOS `WriteCopy/ReadCopy` 每次需传 size）；`SendToFront` 用 `LOS_QueueWriteHeadCopy` 真正支持（CMSIS 做不到）。
- **临界区**：全局嵌套计数 + `LOS_IntLock/Restore`，单核 Cortex-M4F 安全。

## 已知 TODO（stub，标注在各文件内）

| 接口 | 现状 | 待办 |
|---|---|---|
| `OS_SemaphoreGetCount` | 返回 0 | LOS 无直接计数查询 |
| `OS_MutexGetOwner` | 返回 invalid | LOS 无 owner 查询 |
| `OS_QueueMessagesWaiting` | 返回 0 | `LOS_QueueInfoGet` 取计数 |
| `OS_ThreadGetStackMinFreeSize` | 返回 0 | `LOS_TaskInfoGet` 栈水位 |
| `OS_ThreadIsSchedulerRunning` | 恒 1 | LOS 无直接 API，按需细化 |
| `osGetCPUUsage` | 返回 0 | LOS 任务运行时统计 |
| `OS_HeapSizeGet` | 返回 0 | `LOS_MemPoolSizeGet` |

> 以上均为非关键/监控类接口，不阻塞阶段 1 内核点亮；阶段 2 末按上层实际使用情况补齐。

# 参考 Tuya 插座组件库重构 OneNet 智能插座 —— 重构计划

> 参考对象：`tuyaos_wf_ln882h_elp_..._plug_20250827111134`（涂鸦电工类插座组件库）
> 目标工程：`project/mqtt_http_example`（LN882H + OneNet MQTTS + BLE 双通道智能插座）
> 版本：草案 v1  日期：2026-07-27

---

## 1. 背景与目标

当前工程已实现完整业务闭环（BLE+MQTT 双通道、共享 setter、计量/电量/定时/童锁/过充/故障/防抖持久化/电量 append 日志），
但存在两个痛点：

1. **硬编码**：通道数、继电器/按键/LED 管脚与电平、计量阈值、按键时长、功能开关等散落在 `socket_hal.c` / `socket_dev.c` 里，
   换一款插座（单通道插头 / 双通道排插 / 通断器）要改多个文件。
2. **不可裁剪**：童锁、过充、故障、各类定时、计量等始终全编入，单通道简版产品也要背上全部 flash 开销。

涂鸦组件库给出了很好的解法：**一个扁平的配置头文件 `tuya_app_config.h` 作为唯一真相源**，用 `ENABLE_*` 门控功能、
用 `ELEC_CHANNEL_N_*` / `ELEC_BUTTON_N_*` 表格描述硬件、用编译期选择计量芯片驱动。本计划借鉴这套思路重构本工程。

**目标**：
- 引入 `cfg/socket_app_config.h`（手工编辑版，对应涂鸦自动生成的 `tuya_app_config.h`），集中所有产品级配置。
- HAL 与业务模块全部改为**配置驱动**：通道数、管脚、电平、阈值、按键映射、计量芯片、功能开关均来自该头文件。
- 功能可**编译期裁剪**（`ENABLE_*` 关闭即不编入，省 flash）。
- **不引入**涂鸦的 TuyaOS 专有依赖（`tuya_cloud_types`、`OPERATE_RET`、`tal_*`、按名管理的 `tdl_*_manage`、OEM hashmap、事件循环），
  保留我们已验证的 OneNet/coreMQTT/mbedTLS/BLE 栈与 `socket_dev_set_*(src)` 单一入口模型。

---

## 2. Tuya 架构要点提炼（取其思想，不照搬代码）

| Tuya 做法 | 是否采纳 | 在本工程的落地 |
|---|---|---|
| 扁平配置头 `tuya_app_config.h`（功能门控 + 硬件表 + 阈值 + DPID） | ✅ 采纳 | `cfg/socket_app_config.h`（手工编辑） |
| `ELEC_CHANNEL_NUM` + 每通道 `RELAY_PIN/LEVEL/TYPE/LED` 表 | ✅ 采纳 | `SOCKET_CH_MAX` + `SOCK_CH_N_*` 表，循环驱动 |
| 计量芯片编译期多选（BL0937/BL0942/HLW8012/HLW8032） | ✅ 采纳 | `SOCK_METER_CHIP_*` 选编对应 `hal_meter_*.c` |
| 按键 click→功能 映射表（`SINGLE_CLICK=1→全开关`、`LONG=10→复位`、`REPEAT=11→童锁`） | ✅ 采纳 | `SOCK_KEY_N_CLICK_FUNC` 表，解耦按键识别与业务 |
| 功能 `ENABLE_*` 编译期裁剪 | ✅ 采纳 | 童锁/过充/故障/各定时/计量均可关 |
| `tdd_*`(驱动) / `tdl_*`(按名管理) 分层 | ⚠️ 简化 | 保留 `socket_hal` 单 facade + 按芯片选拆计量驱动；不做按名管理 |
| trigger + event_loop 解耦 | ❌ 不做 | 我们 `socket_dev_set_*(src)` 已是单一入口，再加事件循环属过度设计 |
| 通道属性按通道数编译期展开（`switch_ch1..chN`） | ✅ 采纳 | **OneNet 物模型云端可编辑**：每通道一个 bool 属性，镜像 ch1/ch2 的 JSON；设备侧用 X-macro 阶梯展开 rd/wr/notify + `tm_prop_list` 表项 |
| DPID 运行时动态映射 / OEM hashmap | ❌ 不做 | 不做运行时增删；通道属性走编译期展开（改 `SOCK_CH_MAX` + 云端补属性），其余属性名固定 |
| 产测 `ty_app_mf_test` / Matter / OTA agent | ❌ 不做 | 另行单独任务，不并入本次重构 |

---

## 3. 配置头文件设计：`cfg/socket_app_config.h`

放在 `cfg/`（已在 CMake `target_include_directories` 中）。分节、带默认值、所有项可被工程级 `-D` 或直接改文件覆盖。
拟定结构（宏名风格对齐涂鸦，便于对照）：

```c
/* ============ 1. 产品元信息 ============ */
#define SOCK_PRODUCT_NAME        "LN882H-OneNet-Socket"
#define SOCK_CHANNELS_TOTAL_EN   1          /* 是否启用"总开关"语义(作用于全部通道) */

/* ============ 2. 通道(继电器) ============ */
#define SOCK_CH_MAX              2          /* 1..8；云端物模型仅 ch1/ch2，ch3+ 仅本地/BLE */
/* 每通道：继电器类型 0=电保持 1=磁保持；管脚；合闸电平；是否带指示灯 */
#define SOCK_CH1_RELAY_TYPE      0
#define SOCK_CH1_RELAY_PIN       6
#define SOCK_CH1_RELAY_LEVEL     1
#define SOCK_CH1_LED_EN          0
/* SOCK_CH2_... 同理 */

/* 总控防浪涌(分通道错峰合闸) */
#define SOCK_SWITCH_STAGGER_EN   1
#define SOCK_SWITCH_STAGGER_MS   300

/* 上电状态 0=断电记忆 1=常开 2=常关 */
#define SOCK_POWER_ON_MODE       0

/* ============ 3. 按键 ============ */
#define SOCK_KEY_NUM             1
/* 每按键：管脚、有效电平、去抖、长按阈值、连击窗口/次数；以及 click→功能 映射 */
#define SOCK_KEY0_PIN            22
#define SOCK_KEY0_ACTIVE_LEVEL   0
#define SOCK_KEY0_DEBOUNCE_MS    50
#define SOCK_KEY0_LONG_MS        2000
#define SOCK_KEY0_MULTI_WIN_MS   400
#define SOCK_KEY0_MULTI_MIN      3
/* 功能码：0=无 1=全通道翻转 2..9=通道N翻转 10=本地复位配网 11=童锁解锁 */
#define SOCK_KEY0_FUNC_SHORT     1
#define SOCK_KEY0_FUNC_LONG      10
#define SOCK_KEY0_FUNC_MULTI     11

/* ============ 4. 指示灯 ============ */
#define SOCK_LED_NET_EN          1
#define SOCK_LED_NET_PIN         28
#define SOCK_LED_NET_LEVEL       1
#define SOCK_LED_NET_MUX_POWER   1          /* 网络灯与电源灯复用(涂鸦 MUX 模式) */
#define SOCK_LED_OFFLINE_BLINK_MS 1000
#define SOCK_LIGHT_MODE_DEFAULT  0          /* 0=跟随继电器 1=反相 2=常关 3=常开 */

/* ============ 5. 计量 ============ */
#define SOCK_METER_ENABLE        1
/* 芯片选择(多选一)：STUB / BL0942 / BL0937 / HLW8032 */
#define SOCK_METER_CHIP          SOCK_METER_CHIP_STUB
#define SOCK_METER_UART_ID       0
#define SOCK_METER_CAL_VOLTAGE   2200       /* 产测校准基准(×10) */
#define SOCK_METER_CAL_CURRENT   392
#define SOCK_METER_CAL_POWER     864
/* 上报策略 */
#define SOCK_METER_REPORT_PERIOD_MS 5000
#define SOCK_METER_REPORT_MIN_MS    1000
#define SOCK_METER_REPORT_DELTA_W   2.0f
#define SOCK_METER_REPORT_DELTA_PCT 0.10f

/* ============ 6. 保护(过充/故障) ============ */
#define SOCK_OVERCHARGE_EN       1
#define SOCK_OVERCHARGE_POWER_W  2.0f
#define SOCK_OVERCHARGE_DUR_MS   (60u*1000u)
#define SOCK_FAULT_EN            1
#define SOCK_FAULT_DEBOUNCE_MS   3000
#define SOCK_FAULT_OV_CURR_A     16.0f
#define SOCK_FAULT_OV_VOL_V      264.0f
#define SOCK_FAULT_OV_PWR_W      3680.0f
#define SOCK_FAULT_LS_VOL_V      140.0f

/* ============ 7. 定时 ============ */
#define SOCK_TIMER_COUNTDOWN_EN  1
#define SOCK_TIMER_CYCLE_EN      1
#define SOCK_TIMER_RANDOM_EN     1
#define SOCK_TIMER_INCHING_EN    1
#define SOCK_RANDOM_TOGGLE_PROB  5
#define SOCK_RANDOM_MIN_DWELL_MIN 5

/* ============ 8. 童锁 ============ */
#define SOCK_CHILD_LOCK_EN       1
#define SOCK_CHILD_LOCK_AUTO_LOCK_EN  1
#define SOCK_CHILD_LOCK_AUTO_LOCK_MS  5000

/* ============ 9. 云端属性名(对应涂鸦 DPID) ============ */
/* OneNet 物模型固定，这里集中便于改名/对齐 */
#define SOCK_PROP_SWITCH         "Switch"
#define SOCK_PROP_SWITCH_CH1     "switch_ch1"
#define SOCK_PROP_SWITCH_CH2     "switch_ch2"
#define SOCK_PROP_VOLTAGE        "Voltage"
#define SOCK_PROP_CURRENT        "Current"
#define SOCK_PROP_POWER          "Power"
#define SOCK_PROP_ENERGY         "PowerConsumption"
/* ... relay_status / light_mode / child_lock / overcharge_enable / remote_enable /
 *     cycle_timer / random_timer / switch_inching / fault */
```

> **关键修正（采纳用户反馈）**：OneNet 物模型在云端控制台是**可编辑**的——除固定属性外，
> **每通道一个 bool 属性 `switch_chN`**，其 JSON 描述可镜像 `switch_ch1/ch2` 自由新增到 `switch_ch8`。
> 因此通道数是**端到端可配**的：设备侧 `SOCK_CH_MAX` ↔ 云端补 `switch_chN` 属性 ↔ BLE 已支持 0x21–0x28。
> 其余属性（计量/定时/童锁…）由物模型定义，走配置做对齐/裁剪，不做运行时增删。

### 3.1 通道属性的编译期展开机制（核心技巧）

OneNet 属性注册三件套：`tm_prop_<name>_rd_cb` / `_wr_cb` / `_notify` + `tm_prop_list[]` 中的
`TM_PROPERTY_RW(<name>)` 表项。`switch_ch1/ch2` 现为手写两份；扩展到 N 通道用**宏阶梯展开**（同涂鸦
`#if ELEC_CHANNEL_NUM >= N` 套路），一份模板出全部通道：

```c
/* usr_onenet_tm_user.c —— 单通道属性三件套模板（N=通道号字面量） */
#define DEFINE_SWITCH_CH(n)                                          \
static int32_t tm_prop_switch_ch##n##_rd_cb(void *data) {            \
    return tm_data_set_bool(data, "switch_ch"#n, socket_dev_get_channel(n), 0); \
}                                                                    \
static int32_t tm_prop_switch_ch##n##_wr_cb(void *data) {            \
    boolean v = 0; tm_data_get_bool(data, &v);                       \
    socket_dev_set_channel(n, v, SOCK_SRC_MQTT);                     \
    return 0;                                                        \
}                                                                    \
int32_t tm_prop_switch_ch##n##_notify(void *data, boolean val, uint64_t ts, uint32_t to) { \
    void *r = (data) ? data : tm_data_create();                      \
    tm_data_set_bool(r, "switch_ch"#n, val, ts);                     \
    return (data) ? 0 : tm_post_property(r, to);                     \
}

#if SOCK_CH_MAX >= 1
DEFINE_SWITCH_CH(1)
#endif
#if SOCK_CH_MAX >= 2
DEFINE_SWITCH_CH(2)
#endif
/* … 直到 8 … */

/* tm_prop_list[] 表项同样阶梯展开 */
struct tm_prop_tbl_t tm_prop_list[] = {
    /* … 固定属性 … */
#if SOCK_CH_MAX >= 1
    TM_PROPERTY_RW(switch_ch1),
#endif
#if SOCK_CH_MAX >= 2
    TM_PROPERTY_RW(switch_ch2),
#endif
    /* … */
};
```

- `"switch_ch"#n` 利用相邻字符串字面量拼接 → `"switch_ch3"`；通道号同时作为 `socket_dev_get/set_channel(n)` 实参。
- 改 `SOCK_CH_MAX` → 设备自动注册对应通道属性；**云端需在控制台镜像新增同等数量的 `switch_chN`**（JSON 复制 ch1/ch2 改名）。
- `socket_dev` 的 `s.ch[]`、`notify_control_change`、apply/ledger 全部按 `SOCK_CH_MAX` 循环，不再写死 ch1/ch2。

---

## 4. 模块重构映射

| 现有文件 | 重构动作 | 关联配置 |
|---|---|---|
| **新增** `cfg/socket_app_config.h` | 全部产品配置的唯一入口 | — |
| `app/socket_hal.c/.h` | 继电器改为按 `SOCK_CH_MAX` 循环、管脚/电平/类型来自配置；按键时长与 click→功能 表来自配置；LED 管脚/模式/复用来自配置；新增 `hal_system_reset_pairing`（已有） | §2 §3 §4 §5 |
| **拆分** `app/hal_meter_stub.c` / `hal_meter_bl0942.c` / `hal_meter_bl0937.c` | 按 `SOCK_METER_CHIP` 选编其一，统一实现 `hal_meter_read`(+校准)；`socket_hal` 不再内含模拟计量 | §5 |
| `app/socket_dev.c/.h` | `s.ch[]` 维度改 `SOCK_CH_MAX`；set/get/notify/apply 全部循环化；各功能模块按 `ENABLE_*` 门控；阈值/防浪涌/上报策略取自配置 | §2 §5 §6 §7 §8 |
| `app/socket_proto.c/.h` | 通道通知/GET 循环化（BLE 0x21-0x28 已支持到 ch8）；notify 按门控裁剪 | §2 §7 §8 |
| `app/usr_onenet_tm_user.c` | **通道属性 `switch_chN` 用 `DEFINE_SWITCH_CH(n)` 阶梯展开到 `SOCK_CH_MAX`**（§3.1）；其余 cb 按 `ENABLE_*` 门控注册 | §3.1 §5 §6 §7 §8 |
| `app/socket_param.c` / `socket_store.h` | 定时/童锁/过充等 KV 键按门控裁剪 | §7 §8 |
| `project/mqtt_http_example/CMakeLists.txt` | `PROJ_ALL_SRC` 中计量驱动按 `SOCK_METER_CHIP` 条件加入；各功能 .c 可按门控条件加入 | §5 §6 §7 |
| `project/mqtt_http_example/mqtt_components.cmake` | 无需大改（protocol_gen/cJSON/onenet 不变） | — |

---

## 5. 分阶段实施

### 阶段 0：配置头落地（地基）
- 新建 `cfg/socket_app_config.h`（§3 内容，默认值=当前 2 通道插座行为，保证行为零变化）。
- 各模块 `#include "socket_app_config.h"`，先用配置宏**替换原有硬编码魔法数**（阈值、时长、防浪涌、上报策略、随机参数等）。
- **验证**：编译通过，行为与重构前完全一致（仅常量来源改变）。

### 阶段 1：HAL 配置驱动 + 通道数端到端可变
- `socket_hal`：继电器数组维度 `HAL_RELAY_CH_MAX` → `SOCK_CH_MAX`；`hal_relay_set/get`、`apply_relay_locked`、LED 跟随逻辑循环化。
- `socket_dev`：`s.ch[SOCK_CH_MAX]`、`Switch`=全通道 OR、`set_switch` 防浪涌按通道数错峰、`notify_control_change` 循环化（不再写死 ch1/ch2）。
- `usr_onenet_tm_user.c`：`switch_chN` 用 §3.1 的 `DEFINE_SWITCH_CH(n)` 阶梯展开到 `SOCK_CH_MAX`；`socket_proto` 通道通知/GET 循环化（BLE 0x21–0x28 已支持）。
- **云端配套（手工）**：在 OneNet 控制台镜像 `switch_ch1/ch2` 新增 `switch_ch3..chN` 属性（JSON 复制改名），与设备 `SOCK_CH_MAX` 对齐。
- 按键：`hal_key_poll` 的时长阈值取配置；新增 click→功能 查表（`SOCK_KEY0_FUNC_*`），`socket_dev_ui_tick` 改为"按键事件→功能码→执行"，不再写死 short=开关/multi=童锁。
- **验证**：`SOCK_CH_MAX=1` 与 `=2`（乃至 `=4`）各编一遍；setters/getters/属性上报对正确通道生效。

### 阶段 2：计量芯片可选 + 校准框架
- 拆 `hal_meter_*.c`：`stub`(现状模拟值)、`bl0942`(UART 读寄存器)、`bl0937`(CF/CF1 脉冲)。
- `CMakeLists.txt` 按 `SOCK_METER_CHIP` 选编；`socket_hal` 仅声明 `hal_meter_read`，实现在选中文件。
- 校准系数从 `SOCK_METER_CAL_*` 读入（产测写入 KV 后可覆盖编译默认值，为产测校准留接口）。
- **验证**：`STUB` 编译行为同前；切 `BL0942` 编译通过（真机验证待硬件）。

### 阶段 3：功能裁剪（`ENABLE_*` 门控）
- `socket_dev` / `usr_onenet_tm_user` / `socket_proto` / `socket_store` 内童锁、过充、故障、各定时、计量分别用 `#if SOCK_*_EN` 包裹注册与处理。
- 关闭某功能时：对应 setter/getter、KV 键、属性 cb、BLE 分支、周期 tick 段全部不编入。
- **验证**：全开=现状；逐一关闭计量/童锁/故障/随机定时，分别编译，对比 flash 体积下降。

### 阶段 4（可选，低优先）：轻量事件化
- 若后续通道/触发源增多，可引入小型 `sock_event` 派发（按键/定时/故障/云指令→事件→单一处理），替代当前分散调用。
- 当前 `socket_dev_set_*(src)` 已足够清晰，**默认不做**，仅在通道≥4 或触发源膨胀时再评估。

---

## 6. 两个配置示例

**示例 A —— 单通道插头（对齐涂鸦示例 `ELEC_CHANNEL_NUM 1`）**
```c
#define SOCK_CH_MAX              1
#define SOCK_CHANNELS_TOTAL_EN   0          /* 单通道无需"总开关"语义 */
#define SOCK_CH1_RELAY_PIN       6
#define SOCK_LED_NET_MUX_POWER   1
#define SOCK_METER_CHIP          SOCK_METER_CHIP_BL0942
#define SOCK_TIMER_RANDOM_EN     0          /* 单通道插头不要随机定时 */
```

**示例 B —— 双通道插座（当前默认）**
```c
#define SOCK_CH_MAX              2
#define SOCK_CHANNELS_TOTAL_EN   1
#define SOCK_CH1_RELAY_PIN       6
#define SOCK_CH2_RELAY_PIN       7
#define SOCK_METER_CHIP          SOCK_METER_CHIP_STUB
#define SOCK_TIMER_RANDOM_EN     1
```

切换产品 = 改这一个文件 + 重编，无需动业务代码。

---

## 7. 不做的部分（明确边界）

- 不移植 TuyaOS 专有层（`tuya_cloud_types` / `OPERATE_RET` / `tal_*` / `tdl_*_manage` 按名管理 / OEM hashmap / 事件循环）。
- 不改 OneNet 接入（`onenet.c` / `onenet_token.c` / coreMQTT / mbedTLS）与 BLE 协议层（`protocol_gen.*` schema 生成产物）。
- 不做产测（`ty_app_mf_test`）、Matter、OTA agent、2.4G 遥控、电量预存——各自独立任务。
- 不改电量 append 日志存储模型（`socket_energy`）与防抖持久化（`socket_param`）的内部实现，仅让其键/参数受门控。

---

## 8. 风险与权衡

| 风险 | 说明 | 对策 |
|---|---|---|
| 通道数可变引发越界 | `s.ch[SOCK_CH_MAX]`、BLE 通道号 1..8、云端 `switch_chN` | 统一以 `SOCK_CH_MAX` 为上限循环；通道号越界直接拒绝；设备 `SOCK_CH_MAX` 与云端新增属性数必须一致 |
| 门控误删导致属性空洞 | 关闭计量后物模型仍有 V/I/P/E 点 | 关闭即不上报、不注册 cb；云端该属性保持上次值（可接受） |
| 计量芯片切换未实测 | BL0942/BL0937 驱动无硬件验证 | 先保证编译通过 + 接口一致；真机调试单独排期 |
| 重构面广 | 触及 hal/dev/proto/tm_user/store/CMake | 分阶段提交，每阶段独立编译验证、行为可回退 |

---

## 9. 验证方法

1. **回归基线**：阶段 0 完成后，双通道默认配置行为与重构前逐项一致（BLE 下发开关/定时、MQTT set/get、计量上报、持久化重启恢复、电量累计）。
2. **配置切换**：阶段 1-3 后，单通道配置（示例 A）与双通道配置（示例 B）均 `cmake --build` 通过，0 错误、socket 模块 0 告警。
3. **裁剪生效**：关闭 `SOCK_METER_ENABLE`/`SOCK_CHILD_LOCK_EN` 等，确认对应代码段未编入（flash 体积下降、符号缺席）。
4. **芯片切换**：`SOCK_METER_CHIP` 在 STUB/BL0942/BL0937 间切换均能编译。
5. **产物**：`flashimage.bin` 与 `flashimage-ota-xz-v0.1.bin` 正常生成。

---

## 10. 待确认（开工前）

1. 配置头文件名与位置：`cfg/socket_app_config.h`（建议）还是沿用 `tuya_app_config.h` 命名？
2. 阶段推进顺序：是否按 0→1→2→3 顺序逐步交付（每阶段可单独验证/回退），还是一次性到位？
3. 首批要支持的真计量芯片：BL0942、BL0937 还是 HLW8032？（决定阶段 2 先实现哪个）
4. 通道上限：BLE 协议与展开模板上限为 **8**。是否就按 **1..8 可配**（排插 4/6/8 位也覆盖），还是先锁定一个更小的上限（如 4）？

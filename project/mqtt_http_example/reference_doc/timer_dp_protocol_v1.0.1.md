# 定时器 DP 协议说明



---

## 1. 模块与 DP 总览

| 功能 | DPID（宏） | DP 类型 | 数据格式 | 本地存储 KV Key |
|---|---|---|---|---|
| 倒计时 | **9**（`ELEC_COUNTDOWN_TM_1_DPID`） | value（整数） | 整数，单位：秒 | 无（内存态） |
| 循环定时 | **41**（`ELEC_CYCLE_TIMER_DPID`） | string | base64( N × 11 字节 ) | `dp_time_cycle_key` |
| 随机定时 | **42**（`ELEC_RANDOM_TIMER_DPID`） | string | base64( N × 7 字节 ) | `dp_time_rnd_key` |
| 点动开关 | **43**（`ELEC_DELAY_OFF_DPID`） | string | base64( N × 4 字节 ) | `inch_time_key` |
| 标准定时 | **44**（`ELEC_TIMER_DPID`） | string | base64( N × 9 字节 ) | `dp_time_task_key`（待实现） |

倒计时 DP 预留 9~16（通道 1~8 各一个倒计时 DP，本工程只启用 9）；通道开关 DP 为 1~8。

## 2. 通用约定（string 类 DP：循环/随机/点动）

1. DP 值为 **base64 编码字符串**，解码后为 N 个定长结构的连续字节流（多个定时点一次性全量下发，覆盖式更新）。
2. 所有多字节字段均为 **大端序（Big-Endian，高字节在前）**，代码中以 `xxx_h/xxx_l` 拼接或 `UNI_NTOHS()` 转换。
3. 每个 point 的**首字节为 `timer id`（1B）**：面板分配的定时点唯一标识，同一列表内不得重复（建议 1~255，0 保留）；设备用于跨全量更新对账与日志定位。
4. timer id 之后为控制字节 `ctrl`（全部定时 DP 统一布局）：
   - bit0：`enable/valid`（1=使能该定时点）
   - bit1~bit3：保留（填 0）；仅 DP 44 的 bit1 为 `op`（0=关/1=开）
   - bit4~bit7：通道索引 `ch`（4bit，**从 0 开始**，0=通道1 … 最多 16 通道）
5. ctrl 之后为星期位图 `week`（仅循环/随机/标准定时有）：

   | bit | 0x01 | 0x02 | 0x04 | 0x08 | 0x10 | 0x20 | 0x40 | 0x00 |
   |---|---|---|---|---|---|---|---|---|
   | 含义 | 周日 | 周一 | 周二 | 周三 | 周四 | 周五 | 周六 | 单次（仅当天有效） |

6. **DP 值为空字符串 `""` 表示删除该功能的所有定时点**（清 KV 并停止定时）。
7. 时间字段单位为"当天第几分钟"（0~1439），例如 08:00 = 480 = `0x01E0`。
8. 设备收到下发后会**先原样回显该 DP**（`dev_report_dp_json_async`），再异步生效；定时触发、定时点失效时会主动上报最新状态。

## 3. 倒计时（DP 9，value 型）

**下发**：`{"9": <seconds>}`，取值 0~86340（0~23h59m）。

- `>0`：以当前时刻为起点启动倒计时（内部每 30 秒回调刷新剩余时间）；
- `=0`：取消倒计时。

**上报**：`{"9": <remain_seconds>}`，当前剩余秒数。

- 设置/取消后立即上报一次设置值；
- 倒计时期间每约 30 秒周期性上报剩余值；
- 倒计时结束上报 0。

**行为**：

- 倒计时归零 → **翻转（toggle）对应通道开关**。
- **手动（本地按键或 APP）切换开关时，该通道倒计时被取消并上报 0**。
- 云端 DP 查询（如面板刷新）时上报当前剩余值。

## 4. 循环定时（DP 41，string 型，base64）

在 `[start_time, end_time]` 时间段内，按"开 on_time 分钟 → 关 off_time 分钟"循环控制通道。

### 原始结构（每个定时点 11 字节，`#pragma pack(1)`）

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 1B | id | 定时点 ID（列表内唯一，0 保留） |
| 1 | 1B | ctrl | bit0=enable；bit4~7=通道索引（0=通道1）；bit1~3 保留 |
| 2 | 1B | week | 星期位图（见上表）；0x00=单次 |
| 3~4 | 2B | start_time | 循环窗口开始，分钟（BE） |
| 5~6 | 2B | end_time | 循环窗口结束，分钟（BE） |
| 7~8 | 2B | on_time | 单次开启时长，分钟（BE） |
| 9~10 | 2B | off_time | 单次关闭时长，分钟（BE） |

### 行为与特殊规则

- `week=0x00` 且 `start_time < end_time` 视为**当天单次定时**；若下发时 `end_time` 对应时刻已过，该点立即置为失效，并在**下一个整分钟**上报一次最新 DP（把该点 disable 状态带回，见 `__next_minute_dp_upload_cb`）。
- 定时点到期触发时回调开/关通道，并在 `BASIC_TM_STATE_END_FOREVER`（单次到期）时上报 DP 41。
- 数据写入 KV `dp_time_cycle_key`（按 `TBL_TM_CYCLE_POINT_CFG_T` 数组、字节序转网络序存储），重启后恢复并上报。

## 5. 随机定时（DP 42，string 型，base64）

在 `[start_time, end_time]` 窗口内由设备**随机选取**实际生效的开启时刻与关闭时刻（用于"家中无人模拟有人"场景），每个周期独立随机。

### 原始结构（每个定时点 7 字节）

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 1B | id | 定时点 ID（列表内唯一，0 保留） |
| 1 | 1B | ctrl | bit0=enable；bit4~7=通道索引（0=通道1）；bit1~3 保留 |
| 2 | 1B | week | 星期位图；0x00=单次 |
| 3~4 | 2B | start_time | 随机窗口开始，分钟（BE） |
| 5~6 | 2B | end_time | 随机窗口结束，分钟（BE） |

### 行为与特殊规则

- 随机开始时刻到 → 通道 ON；随机结束时刻到 → 通道 OFF；**每次触发都上报一次 DP 42**。
- 上报内容为**原始配置的窗口区间**（非随机后的真实值），随机值仅在 SDK 内部使用。
- `week=0x00` 单次窗口若当天已过结束时刻，处理方式同循环定时（失效 + 整分钟补报）。

## 6. 点动开关 / 延时关闭（DP 43，string 型，base64）

配置后，通道**每次从 OFF 变 ON，经 time_s 秒自动关闭**（若 enable=0 或该通道无配置点则不延时）。

### 原始结构（每个定时点 4 字节）

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 1B | id | 定时点 ID（列表内唯一，0 保留） |
| 1 | 1B | ctrl | bit0=enable；bit4~7=通道索引（0=通道1）；bit1~3 保留 |
| 2~3 | 2B | time_s | 延时时间，秒（BE），合法范围 1~3600 |

### 行为与特殊规则

- 下发为**覆盖式更新**：本次未包含的通道，其原延时配置会被删除。
- 通道被打开（APP/本地/定时均可）时启动对应倒计时，到时自动 OFF；倒计时本身不额外周期上报，仅在设置后回显 DP。

## 7. 标准定时（DP 44，string 型，base64）

**SDK 标准定时（现有实现，无应用层 DP）**

云端/APP 面板创建定时组（如"每天 08:00 开"），SDK 内部完成同步与计时；到点后执行动作并反馈给app

**DPID 44**（`ELEC_TIMER_DPID`）；星期位图与 DP 41/42 统一；保留绝对日期 `date`（单次定时的重启发幂等依赖，且支持 24h 以上调度）；**每个定时点固定 9 字节（首字节为 timer id）**。

ALARM_TIMER_S 字段映射：

| ALARM_TIMER_S 字段       | 协议映射                       | 说明                                                         |
| ------------------------ | ------------------------------ | ------------------------------------------------------------ |
| `valid`                  | ctrl.bit0（valid）             | 使能位，0=保留该点但不生效                                   |
| `dps_info` 中的开关值    | ctrl.bit1（op）                | **0=关闭通道，1=打开通道**                                   |
| `dps_info` 中的通道号    | ctrl.bit4~7（ch，4bit）        | 通道索引（0=通道1，最多 16 通道）                            |
| `hour` / `min`           | 2 个 1B 字段                   | 0~23 / 0~59（"几点"）                                        |
| `loop`（=0 时用 date）   | `loop` + `date` 4 字段         | loop≠0 时 loop 本身即星期位图；loop==0 时 date 指定"哪一天"  |
| `day.date`（单次）       | `year`(2B)+`mon`(1B)+`day`(1B) | 大端，仅 loop==0 有效                                        |
| `day.weekday`（周期）    | 复用 `loop` 字节本身           | 位图与第 2 节通用约定一致                                    |
| `timer_id` | 每点首字节 `id`（1B） | 面板分配的定时点唯一标识（列表内唯一，0 保留） |
| `last_time` | **不进协议** | 运行态，设备本地记录，防重复触发 |


定时点结构（固定 9B/点）：

| 偏移 | 长度 | 字段 | 约束                                                         |
| ---- | ---- | ---- | ------------------------------------------------------------ |
| 0    | 1B   | id   | 定时点 ID（列表内唯一，0 保留）                              |
| 1    | 1B   | ctrl | bit0=valid；bit1=op（0=关/1=开）；bit2~3 保留（填 0）；bit4~7=ch（4bit，0=通道1） |
| 2    | 1B   | hour | 0~23                                                         |
| 3    | 1B   | min  | 0~59                                                         |
| 4    | 1B   | loop | 0x00=单次（date 生效）；≠0=周期，星期位图（同第 2 节）       |
| 5~6  | 2B   | year | 大端；loop==0 时有效，周期定时填 0                           |
| 7    | 1B   | mon  | 1~12；loop==0 时有效                                         |
| 8    | 1B   | day  | 1~31；loop==0 时有效                                         |

```c
#pragma pack(1)
typedef struct {
    UINT8_T   id;          // 定时点 ID(列表内唯一, 0 保留)
    UINT8_T   valid: 1;    // 使能
    UINT8_T   op:    1;    // 0=关 1=开
    UINT8_T   rsv:   2;    // 保留, 填 0
    UINT8_T   ch:    4;    // 通道索引(0=通道1), 位于 bit4~7
    UINT8_T   hour;        // 0-23
    UINT8_T   min;         // 0-59
    UINT8_T   loop;        // 0x00=单次(date) / 星期位图(与DP41/42一致)
    UINT16_T  year;        // BE, 单次时有效
    UINT8_T   mon;         // 1-12
    UINT8_T   day;         // 1-31
} APP_ELEC_TM_TASK_POINT_T;
#pragma pack()
```

星期位图同第 2 节通用约定（bit0=周日 … bit6=周六；每天 `0x7F`，工作日 `0x3E`，周末 `0x41`）。

编码与容量约束 / 行为：

- 整体 = N 个点顺序拼接后 base64，**全量覆盖**下发；`""` = 删除全部定时点。
- 定点 9B：N ≤ 20 点 → 180B 原始 / 240B base64，远小于平台 string DP 长度限制。
- `loop==0` 时要求年月日为合法日期；日期（或当天时刻）已过 → 该点置 valid=0，下一整分钟补报最新状态（沿用循环定时既有策略）；逐点校验，非法点跳过并打日志，处理完成后上报"实际生效列表"供面板对账。
- 上报时机：① 下发后回显；② 单次定时触发后（该点失效）；③ 处理完含非法点时；④ DP 查询 / 重连 / 重启恢复后全量上报；无点时上报 `""`。

  

## 8. 参考示例

### 8.1 倒计时（DP 9）

```json
// 下发：通道1 开启 1 小时倒计时
{"9": 3600}

// 下发：取消倒计时
{"9": 0}

// 上报：设置成功后立即回显
{"9": 3600}

// 上报：运行中每 ~30s 上报剩余秒数
{"9": 3570}

// 上报：倒计时结束（通道自动翻转）
{"9": 0}
```

### 8.2 循环定时（DP 41）

**例 1：单点** —— 通道1，每周一，08:00~20:00 窗口内"开 30 分钟 / 关 10 分钟"循环。

原始字节（11B）：

```
01    01    02    01 E0  04 B0  00 1E  00 0A
│     │     │     │      │      │      └ off_time=10min
│     │     │     │      │      └ on_time=30min
│     │     │     │      └ end_time=1200(20:00)
│     │     │     └ start_time=480(08:00)
│     │     └ week=0x02 周一
│     └ ctrl=0x01 使能,通道1(idx 0)
└ id=0x01
```

```json
// 下发
{"41": "AQECAeAEsAAeAAo="}

// 设备回显 & 后续状态上报（同一格式；无定时点时上报 ""）
{"41": "AQECAeAEsAAeAAo="}
```

**例 2：两点（演示多结构拼接，22 字节 → base64）** ——
点1 同例 1；点2：通道1，单次（week=0x00），05:00~06:40 窗口，开 10 分钟/关 20 分钟。

```
01 01 02 01 E0 04 B0 00 1E 00 0A   02 01 00 01 2C 01 90 00 0A 00 14
```

```json
{"41": "AQECAeAEsAAeAAoCAQABLAGQAAoAFA=="}
```

**例 3：删除全部循环定时**

```json
{"41": ""}
```

### 8.3 随机定时（DP 42）

**例 1：单点** —— 通道1，每周日 18:00~23:00 内随机开/关一次。

```
01    01    01    04 38  05 64
│     │     │     │      └ end_time=1380(23:00)
│     │     │     └ start_time=1080(18:00)
│     │     └ week=0x01 周日
│     └ ctrl=0x01 使能,通道1(idx 0)
└ id=0x01
```

```json
// 下发
{"42": "AQEBBDgFZA=="}

// 上报（回显及每次随机触发时；内容为原始配置窗口）
{"42": "AQEBBDgFZA=="}
```

**例 2：两点，每天（week=0x7F）** —— 08:00~12:00 与 14:00~18:00 两个随机窗口。

```
01 01 7F 01 E0 02 D0   02 01 7F 03 30 04 38
```

```json
{"42": "AQF/AeAC0AIBfwMwBDg="}
```

**例 3：删除全部随机定时**

```json
{"42": ""}
```

### 8.4 点动开关（DP 43）

**例 1：单点** —— 通道1 使能，开启 60 秒后自动关闭。

```
01    01    00 3C
│     │     └ time_s=60s
│     └ ctrl=0x01 使能,通道1(idx 0)
└ id=0x01
```

```json
// 下发
{"43": "AQEAPA=="}

// 上报（回显）
{"43": "AQEAPA=="}
```

**例 2：两点（多通道设备示例）** —— 通道1 延时 60 秒，通道2 延时 270 秒。

```
01 01 00 3C   02 11 01 0E
```

```json
{"43": "AQEAPAIRAQ4="}
```

**例 3：删除全部点动配置**

```json
{"43": ""}
```

### 8.5 定时 / 定时任务

参考示例（base64 已实测验证）：

```json
// 例1：每天 08:00 打开通道1（id=0x01，ctrl=0x03：valid+op）
// raw: 01 03 08 00 7F 00 00 00 00
{"44": "AQMIAH8AAAAA"}

// 例2：单次 2026-09-10 18:30 关闭通道1（id=0x02，ctrl=0x01：valid，op=0）
// raw: 02 01 12 1E 00 07 EA 09 0A
{"44": "AgESHgAH6gkK"}

// 例3：每周一、周三 22:30 关闭通道1（id=0x03，loop=0x0A）
// raw: 03 01 16 1E 0A 00 00 00 00
{"44": "AwEWHgoAAAAA"}

// 例4：两点组合（每天 08:00 开 + 23:00 关）
// raw: 01 03 08 00 7F 00 00 00 00 | 02 01 17 00 7F 00 00 00 00
{"44": "AQMIAH8AAAAAAgEXAH8AAAAA"}

// 例5：工作日 09:00 打开通道1（id=0x05，周一~周五=0x3E）
{"44": "BQMJAD4AAAAA"}

// 例6：保留但禁用的点（id=0x06，每天 09:00 开，valid=0 → ctrl=0x02）
{"44": "BgIJAH8AAAAA"}

// 例7：多通道设备示例——工作日 09:00 打开通道2（id=0x07，ch=1 → ctrl=0x13）
{"44": "BxMJAD4AAAAA"}

// 删除全部定时点
{"44": ""}
```

### 8.6 编码 / 解码辅助脚本（Python）

```python
import base64

def ctrl(enable: bool, chan_idx: int) -> int:      # chan_idx: 0=通道1, 位于 bit4~7
    return (chan_idx << 4) | (1 if enable else 0)

def be16(v: int) -> bytes:                          # 大端 16bit
    return v.to_bytes(2, 'big')

def cycle(tid, enable, chan, week, start, end, on, off):  # DP41, 11B/点
    return bytes([tid, ctrl(enable, chan), week]) + be16(start) + be16(end) + be16(on) + be16(off)

def random_(tid, enable, chan, week, start, end):        # DP42, 7B/点
    return bytes([tid, ctrl(enable, chan), week]) + be16(start) + be16(end)

def delay_off(tid, enable, chan, time_s):                # DP43, 4B/点
    return bytes([tid, ctrl(enable, chan)]) + be16(time_s)

def task(tid, valid, op, ch, hour, minute, loop,         # DP44, 9B/点
         year, mon, day):                                # op: 0=关 1=开; ch: 0=通道1
    return bytes([tid, valid | (op << 1) | (ch << 4), hour, minute, loop]) \
           + be16(year) + bytes([mon, day])

def encode(points: list) -> str:                    # 字节流 -> DP 字符串
    return base64.b64encode(b''.join(points)).decode()

def decode(s: str):                                 # DP 字符串 -> 字节流
    return base64.b64decode(s)

if __name__ == '__main__':
    # 通道1, 每周一, 08:00-20:00, 开30min关10min
    print(encode([cycle(1, True, 0, 0x02, 8*60, 20*60, 30, 10)]))      # AQECAeAEsAAeAAo=
    # 通道1, 每周日, 18:00-23:00 随机
    print(encode([random_(1, True, 0, 0x01, 18*60, 23*60)]))           # AQEBBDgFZA==
    # 通道1, 延时 60s
    print(encode([delay_off(1, True, 0, 60)]))                         # AQEAPA==
    # 通道1, 每天 08:00 开（DP44）
    print(encode([task(1, 1, 1, 0, 8, 0, 0x7F, 0, 0, 0)]))             # AQMIAH8AAAAA
```

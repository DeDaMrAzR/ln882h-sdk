# MQTT / BLE 报文构建与解析

> 本文档面向嵌入式固件与 APP / 云端开发团队，说明本系列设备 **MQTT（OneNET 物模型，JSON）** 与 **BLE（自定义二进制帧）** 两套报文各自的构建 / 解析方式，以及两者的**字段映射关系**，使两套报文统一于一份协议定义（schema），各端按需编码、避免分叉。
>
> - MQTT 侧属性定义来源：`MQTT-model-H8EAwfJ2a8.json`（OneNET 物模型，productId = `H8EAwfJ2a8`）
> - BLE 侧帧格式：见 `BLE通讯协议-电工类产品.md` 第七节
> - 协议单一真相源：`协议schema.yaml`

---

## 一、背景与目标

设备同时支持两套通讯：

| 通道 | 用途 | 编码 | 特点 |
|------|------|------|------|
| **MQTT** | 云端（OneNET）、远程控制、数据上报 | **JSON（物模型属性）** | 走 Wi-Fi，带宽宽；天然契合云端生态 |
| **BLE** | 本地直连、配网、近场控制 | **二进制帧（A0 帧）** | ATT_MTU 短，小包优先；MCU 解析零开销 |

**目标**：两套报文共用一份**协议定义（schema）**，各自编码。"统一"统一在**语义层（有哪些指令、字段含义）**，不统一在**编码层（线上字节怎么排）**——MQTT 用 JSON、BLE 用二进制，各取所长。详见 `BLE通讯协议-电工类产品.md` 第十节。

---

## 二、MQTT 侧：OneNET 物模型（JSON）

### 1. 物模型属性清单（来自 MQTT-model-H8EAwfJ2a8.json）

| identifier | 名称 | 数据类型 | 读写 | 取值 / 说明 |
|------------|------|----------|------|------------|
| `Switch` | 总开关 | bool | rw | true=开 / false=关 |
| `switch_ch1` | 通道1开关 | bool | rw | — |
| `switch_ch2` | 通道2开关 | bool | rw | — |
| `Current` | 当前电流 | float | r | 0~30000，步距 0.01，单位 A |
| `Voltage` | 当前电压 | float | r | 0~5000，步距 0.01，单位 V |
| `Power` | 当前功率 | float | r | 0~50000，步距 0.01，单位 W |
| `PowerConsumption` | 耗电量 | float | r | 0~10000，步距 0.01，单位 kW·h |
| `cycle_timer` | 循环定时 | **string(256)** | rw | 字段编码见第五节 |
| `random_timer` | 随机定时 | **string(256)** | rw | 字段编码见第五节 |
| `switch_inching` | 点动开关 | **string(256)** | rw | 字段编码见第五节 |
| `relay_status` | 上电状态 | enum | rw | 0=断电记忆 / 1=打开 / 2=关闭 |
| `light_mode` | 指示灯状态 | enum | rw | 0=指示继电器 / 1=指示位置(相反) / 2=常关 / 3=常开 |
| `child_lock` | 童锁开关 | bool | rw | — |
| `overcharge_enable` | 过充保护 | bool | rw | — |
| `remote_enable` | 遥控器 | bool | rw | — |
| `fault` | 故障告警 | enum | r | 0=ov_curr / 1=ov_vol / 2=ov_pwr / 3=ls_vol |
| `$OneNET_OneOS_VERSION` | OneOS 系统版本号 | string(struct) | rw | 系统/版本上报，特殊属性 |

> ⚠️ **倒计时（count_down）在物模型中无对应属性**，但 BLE 侧有 `CMD_SET/GET_COUNT_DOWN（0x30/0x31）`。若需云端控制倒计时，应在物模型补 `count_down` 属性；否则倒计时仅作 BLE 本地功能。

### 2. OneNET 报文外层结构（参考）

OneNET 物模型的属性上报 / 设置，`params` 内以 **identifier** 为 key。外层 envelope / topic 以 OneNET 平台文档为准，典型形式：

**设备 → 云（属性上报）**
```json
{
  "id": "1700000000001",
  "version": "1.0",
  "params": {
    "Current":            { "value": 1.25 },
    "Voltage":            { "value": 220.5 },
    "Power":              { "value": 275.6 },
    "PowerConsumption":   { "value": 0.32 }
  }
}
```

**云 → 设备（属性设置）**
```json
{
  "id": "1700000000002",
  "version": "1.0",
  "params": {
    "Switch":     { "value": true },
    "switch_ch1": { "value": true }
  }
}
```

> 具体 topic（如 `$sys/{pid}/{device}/thing/property/post|set`）与 `sys/ack` 等字段以 OneNET 平台规范为准；本协议只约束 `params` 内的 identifier 名与数据类型。

---

## 三、MQTT ↔ BLE 字段映射总表（核心）

> 同一个"功能"，在 MQTT 侧是一个**属性 identifier**，在 BLE 侧是一个**指令码 CMD**。下表是两端互转的依据。

| 功能 | BLE CMD | BLE 指令 | OneNET 属性 identifier | MQTT 类型 | 方向 |
|------|---------|----------|------------------------|-----------|------|
| 总开关 | 0x20 | SET_ALL_SW | `Switch` | bool | rw |
| 通道1开关 | 0x21 | SET_CH1_SW | `switch_ch1` | bool | rw |
| 通道2开关 | 0x22 | SET_CH2_SW | `switch_ch2` | bool | rw |
| 通道3~8开关 | 0x23~0x28 | SET_CH3~8_SW | ⚠️ 物模型未定义（仅 ch1/ch2） | — | rw |
| 实时电流 | 0x40 | NOTIFY_CURR | `Current` | float | r（设备上报） |
| 实时电压 | 0x41 | NOTIFY_VOL | `Voltage` | float | r |
| 实时功率 | 0x42 | NOTIFY_PWR | `Power` | float | r |
| 耗电量 | 0x43 | NOTIFY_ENERGY | `PowerConsumption` | float | r |
| 循环定时 | 0x32/0x33 | SET/GET_CYCLE_TIMER | `cycle_timer` | string(256) | rw |
| 随机定时 | 0x34/0x35 | SET/GET_RANDOM_TIMER | `random_timer` | string(256) | rw |
| 点动开关 | 0x36/0x37 | SET/GET_INCHING_SW | `switch_inching` | string(256) | rw |
| 上电状态 | 0x50/0x51 | SET/GET_POWER_UP_STATE | `relay_status` | enum | rw |
| 指示灯状态 | 0x52/0x53 | SET/GET_LED_INDICATOR | `light_mode` | enum | rw |
| 童锁 | 0x54/0x55 | SET/GET_CHILD_LOCK | `child_lock` | bool | rw |
| 过充保护 | 0x56/0x57 | SET/GET_OVERCHARGE | `overcharge_enable` | bool | rw |
| 遥控器 | 0x58/0x59 | SET/GET_REMOTE_CTRL | `remote_enable` | bool | rw |
| 故障告警 | 0x5A | NOTIFY_FAULT | `fault` | enum | r（设备上报） |
| 倒计时 | 0x30/0x31 | SET/GET_COUNT_DOWN | ⚠️ 物模型未定义 | — | rw |

**仅 BLE 本地、无 MQTT 属性**（属配网 / 设备管理类，不出现在物模型）：
握手 `0x00/0x01`、平台 `0x02/0x03`、MQTT 参数 `0x04`、版本/型号 `0x05/0x06`、时区/时间 `0x07/0x08`、IP/RSSI `0x09/0x0A`、OTA `0x0B/0x0C`、绑定/重置 `0x0D/0x0E`、配网 AP/SSID/密码/状态 `0x10~0x15`。

---

## 四、报文构建与解析

### 1. BLE 侧（二进制帧）

**帧格式（下行 APP → 设备）：**
```
[0xA0][CMD:1B][LEN:1B][Payload:LEN字节][CRC_L][CRC_H]
```
- CMD = 指令码（1 字节，见第三节映射表 / 指令码表）
- LEN = Payload 字节数（不含 CRC）
- CRC = Modbus CRC-16（poly 0xA001，init 0xFFFF，小端序），计算范围 帧头~Payload 末

**构建（组帧）步骤：** 拼 `[0xA0][CMD][LEN]` → 追加 Payload → 算 CRC 追加（低字节在前）→ Write Without Response 写入 RX 特征 `0xA0{PID}`。
**解析（拆帧）步骤：** 校验帧头 → 取 CMD/LEN → 按指令码查表定位 Payload 字段 → 校验 CRC → 分发处理。响应帧帧头用 `0xA1`，经 TX 特征 `0xF0{PID}` Notify 上报。

> 详见 `BLE通讯协议-电工类产品.md` 第七节。控制类小指令单包即可；大块数据走预留分片 `0xA2/0xA3`（见第十节）。

### 2. MQTT 侧（OneNET JSON）

**构建（设备上报）：** 采集本地值 → 按第三节映射成 identifier → 套 OneNET envelope（`params.<id>.value`）→ 发布到上报 topic。
**解析（接收云端设置）：** 收到属性设置消息 → 取 `params` 内的 identifier → 查映射表得到对应 BLE CMD/字段 → 写入设备本地状态（与 BLE 下发走同一处理函数）。

> 设计要点：**MQTT 收到的属性设置，建议在固件内转换成"等价的 BLE 指令"再调用同一处理函数**，这样 BLE 与 MQTT 共用一套业务逻辑，差别只在编解码层。

---

## 五、复杂属性的字符串编码（cycle_timer / random_timer / switch_inching）—— 关键设计点

这三个功能在 OneNET 物模型里是 **`string(256)`**，在 BLE 里是**定长二进制**（循环 10B / 随机 6B / 点动 3B，见 `BLE通讯协议-电工类产品.md` 第八节）。string 的**内容编码**需两端约定，二选一：

### 方案 A：hex 字符串（推荐，零语义转换）

MQTT string 直接承载 BLE Payload 的 hex 文本，固件侧 hex↔bin 几乎无损互转。

> 循环定时示例（channel_enable=0x03、week=0x7F、start=0x0708、end=0x0828、on=0x012C、off=0x0258，共 10B）：
> - BLE Payload：`03 7F 08 07 28 08 2C 01 58 02`
> - MQTT `cycle_timer` 值：`"037F0807280­82C015802"`（hex 文本）

### 方案 B：JSON 字符串（可读、APP 友好）

MQTT string 内放字段 JSON，两端按字段名编解码。

> 同一循环定时，方案 B：
> ```json
> "{\"channel_enable\":3,\"week\":127,\"start_time\":1800,\"end_time\":2088,\"on_time\":300,\"off_time\":600}"
> ```

**选型建议**：固件资源紧、且 BLE 已是二进制 → **方案 A（hex）**最省事（云端 string 直接等于 BLE 字节的 hex）；若 APP 端调试 / 多端展示要求高 → 方案 B。**两套只能选一套并固定**，否则互转混乱。

---

## 六、值类型转换注意事项

MQTT 与 BLE 的数值表示不同，互转时需统一缩放与类型：

| 字段 | BLE 表示 | MQTT 表示 | 转换 |
|------|----------|-----------|------|
| 开关类 | 1 字节 0/1 | bool true/false | `0↔false, 1↔true` |
| 电流/电压/功率/电量 | u16（整数） | float（步距 0.01） | BLE 值 ×0.01 = MQTT float（即 BLE 存"×100"的定点数，**以固件约定为准**） |
| enum（上电状态/指示灯/故障） | 1 字节整数 | enum 数值 | 数值一一对应；注意 BLE 故障可能为位图、MQTT `fault` 为单值 enum |
| 定时/点动 | 定长二进制 | string(256) | 见第五节 |

> 计量类（Current/Power/…）的 BLE→MQTT 缩放因子（×100 还是 ×10）须由固件确认后写入 schema，两端统一。

---

## 七、统一于 schema（单一真相源）

`协议schema.yaml` 集中定义所有指令 / 字段，每字段同时携带**两套编码信息**：

```yaml
- cmd: 0x32
  id: SET_CYCLE_TIMER
  mqtt: { identifier: cycle_timer, type: string }   # ← OneNET 属性
  payload:
    - { name: channel_enable, ble: {kind: bitmask, bytes: 1}, json: channel_enable }
    - { name: week,           ble: {kind: bitmask, bytes: 1}, json: week }
    - { name: start_time,     ble: {kind: u16le,   bytes: 2}, json: start_time }
    - ...
  mqtt_string_codec: hex        # ← 第五节方案 A
```

- `ble.kind`：告诉固件二进制怎么排字节；
- `mqtt.identifier`：告诉云端 / APP 用哪个 OneNET 属性；
- `mqtt_string_codec`：复杂属性 string 的编码方式（hex / json）；
- 改协议只改本文件 → 同步生成 BLE 编解码 + MQTT 编解码 + 文档。

> 当前 `协议schema.yaml` 的 `json:` 字段名为示意，**需按第三节映射表替换为真实 OneNET identifier**（如 `Current`/`cycle_timer`/`Switch` 等），并在计量字段补 `scale`、在 timer 字段补 `mqtt_string_codec`。

---

## 八、选型结论（摘要）

- **MQTT = JSON（OneNET 物模型）**：契合云端生态，APP 友好；复杂定时用 `string(256)` 承载（hex 或 JSON 字符串）。
- **BLE = 二进制（A0 帧）**：小包、单包完成、MCU 解析零开销；只有大块数据才走 `0xA2/0xA3` 分片。
- **统一**：靠一份 schema 定义语义，两套编码各自动生成，**不强行统一字节格式**。
- **业务逻辑共享**：固件内 MQTT 属性设置 ⇄ BLE 指令共用同一处理函数，差别仅在编解码层。

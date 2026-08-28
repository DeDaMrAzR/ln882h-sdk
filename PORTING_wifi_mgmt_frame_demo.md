# wifi_mcu_tx_rx_raw_frame 移植说明与注意事项

应用层 802.11 管理帧收发 demo（涂鸦 Pegasus 无感配网参考实现）移植指南。
适用 SDK：LN882H（本仓库 `feat/app-layer-mgmt-frame-rxtx` 分支，例程位于 `project/wifi_mcu_tx_rx_raw_frame/`）。

---

## 1. Demo 简介

| 角色 | 网络状态 | 行为 |
|---|---|---|
| **Server**（已配网设备） | STA 已关联路由器 | monitor 模式收 Probe Request；周期(102ms)发 raw Beacon；收到 ProbeReq 后回 unicast Probe Response，携带配网数据 |
| **Client**（待配网设备） | STA 启动但**不关联**路由器 | 1~13 信道轮询（每信道驻留 300ms），每信道发广播 Probe Request；收 Beacon/Probe Response，nonce 匹配后取出配网数据 |

双方通过 Vendor Specific IE（OUI `68:57:2D`）交换数据。**demo 配网数据为明文，量产必须加密。**

切换角色：`app/usr_app.c` 顶部 `PEGASUS_DEMO_ROLE` 宏（默认 CLIENT）。

## 2. 依赖的底层接口（SDK 导出 API，共 4 个）

| API | 用途 | 引入时间 |
|---|---|---|
| `wifi_sta_set_sniffer_cfg(cfg.type=1, cb)` | 开启 monitor 模式（协议栈照常工作，管理帧整帧回调应用） | 2021-10 已定形 |
| `ln_wifi_mgnt_cb_set(cb)` | 注册管理帧接收回调 | 2022-01 (`f7eb55f3`) |
| `wifi_send_80211_mgmt_raw_frame(data, len)` | 发送应用层自组管理帧，与关联状态无关 | repo init 即有 |
| `wifi_set_channel() / wifi_get_channel()` | Client 信道轮询 | 老接口 |

**移植前自查（30 秒）**：在目标 SDK 中确认——

```
1. grep "ln_wifi_mgnt_cb_set\|wifi_send_80211_mgmt_raw_frame" components/wifi/wifi_lib_export/wifi.h
2. 确认 sniffer_cfg_t 结构体含 type 字段（0=sniffer, 1=monitor）
3.（闭源库形态）nm lib/gcclib/libln882h_wifi.a | grep -E "mgnt_cb|raw_frame"
```

三条全过即可移植，无需更新 wifi 库；有缺则升级到 2022-01 之后的 SDK。
已在两套环境实测：源码编库（develop）与闭源预编译库（2026-08-21 truck）均零修改通过。

## 3. 移植步骤

### 3.1 拷贝文件（2 个）

```
project/wifi_mcu_tx_rx_raw_frame/app/pegasus_demo.c   -> 目标工程 app/
project/wifi_mcu_tx_rx_raw_frame/app/pegasus_demo.h   -> 目标工程 app/
```

demo 代码自包含，不依赖任何库内部头文件/私有改动。

### 3.2 接入 usr_app.c（3 处）

```c
#include "pegasus_demo.h"                              /* 1. 头文件 */

#define PEGASUS_DEMO_ROLE  PEGASUS_ROLE_CLIENT         /* 2. 角色宏 */

/* 3a. wifi_init_sta() 末尾按角色分支:
 *     SERVER: 正常 wifi_sta_connect_v2() 连路由器
 *     CLIENT: 不连接, 打印一条日志即可 */
/* 3b. usr_app_task_entry() 按角色分支:
 *     SERVER: 等 netdev_got_ip() 后 pegasus_server_start()
 *     CLIENT: 直接 pegasus_client_start() */
```

可直接参考 `project/wifi_mcu_tx_rx_raw_frame/app/usr_app.c`（`#if (PEGASUS_DEMO_ROLE == ...)` 三处）。

### 3.3 登记到构建系统（两种都要看）

**GCC/CMake**：工程 `CMakeLists.txt` 的 `PROJ_ALL_SRC` 加一行 `app/pegasus_demo.c`。

**Keil**：µVision 中右键 app 组 → *Add Existing Files to Group* → 选 `pegasus_demo.c`。
或直接编辑 `.uvprojx`，在 usr_app.c 的 `<File>` 节点后加：

```xml
<File>
  <FileName>pegasus_demo.c</FileName>
  <FileType>1</FileType>
  <FilePath>..\app\pegasus_demo.c</FilePath>
</File>
```

> ⚠️ 若 µVision 正开着，先关闭再改 `.uvprojx`，否则退出时会被内存中的旧配置覆盖。

include 路径不用动（demo 与 usr_app.c 同目录）。

### 3.4 编译烧录

```
python start_build.py build      # GCC；Keil 用 µVision Rebuild
python start_build.py jflash     # 或 Keil 的 Flash 按钮
```

## 4. 验证方法

1. **Server 板**：连上路由器拿 IP 后打印 `[peg-srv] start, mac=...`；手机 WiFi 列表出现 `LN-PEGASUS`（raw Beacon 已上空口）
2. **Client 板**：`[peg-clt] scan start, nonce=...` → 1~2 轮内打印
   `[peg-clt] ===== provisioning data from <server MAC> (chN) =====` + `ssid=HOME;pwd=12345678` hexdump
3. **Server 板**同时打印 `[peg-srv] ProbeReq from <client MAC>, uuid=..., nonce=...`

Server 角色需在 `usr_app.c` 的 `connect` 结构体填真实路由器 SSID/密码。

## 5. 注意事项（实测踩坑，务必遵守）

1. **角色宏必须用 `#define`，不能用 enum 值做 `#if` 比较**。
   预处理器不认识枚举名，未定义标识符按 C 标准替换为 `0`，`(CLIENT == SERVER)` 恒为真——无论宏填什么，编译进去的永远是 SERVER 分支（本 demo 曾因此排障两轮）。

2. **严禁在 `ln_wifi_mgnt_cb` 回调（wifi lib 任务上下文）里调用任何同步 wifi 接口**（`wifi_send_80211_mgmt_raw_frame`、`wifi_get_channel` 等都是同步等固件应答，超时 2s）。lib 等不到自己的应答 → 整个 wifi 子系统自死锁，实测现象：`rsp wait timeout` 每 2s 一条 + `rst-pacore / EC=16` HW 复位 + beacon 停发 + 其它任务的 wifi 查询全部卡死，仅断电可恢复。
   正确做法（demo 已实现）：回调里只做内存操作（解析/存参数/置 volatile 标志），所有 TX 收口到独立任务串行发送（见 `server_tx_task_entry`）。也不要用 OS_Timer 回调直接发送——超时会阻塞 FreeRTOS 共享定时器任务。

3. **sniffer(0) 与 monitor(1) 是两种模式**：type=0 栈停摆、走 sniffer 回调、>600B 帧被丢；type=1 栈照常跑、管理帧走 mgnt 回调整帧交付、已关联连接不受影响。本 demo 用 type=1。

4. **帧长约定**：帧体写到最后一字节即可（不写 FCS），调用发送接口时长度 = 实际写入字节数 **+ 4**（FCS 由 HW 生成）。帧序号建议软件自增（防接收端去重丢弃）。

5. **省电**：monitor 模式 FW 已禁止 MCU sleep；demo 显式 `wifi_sta_set_powersave(WIFI_NO_POWERSAVE)` 防 STA 省电漏帧，移植时保留。

6. **VSIE 容量**：单 IE payload 上限 64B，其中 nonce(4)+state(1) 占 5B，配网数据 ≤ 59B（`pegasus_server_set_data()` 已做限制）。更长的数据需应用层分包。

7. **量产安全差距**（demo 刻意简化）：配网数据明文传输（需加密）、nonce 为简易构造（需真随机数）、uuid/nonce 未上云校验（应换动态密钥）、拿到数据后需接 `wifi_sta_connect_v2()` 完成配网闭环。

## 6. 常见问题排查

| 现象 | 原因 | 处理 |
|---|---|---|
| 链接错误 `Undefined symbol pegasus_client_start` | Keil 工程没加 pegasus_demo.c | §3.3 加文件后 Rebuild |
| 改了角色宏行为不变 | 用了 enum 值做 `#if` | §5.1 改 `#define` |
| Server 出现 `rsp wait timeout` / `rst-pacore` / beacon 消失 | 在 mgnt 回调里调了同步接口 | §5.2 TX 移出回调 |
| Client 一直 `not found` | server 没 beacon（未拿 IP / 卡死）或不在 1~13 信道 | 先看 server 串口 + 手机能否扫到 LN-PEGASUS |
| Client `beacon seen, but no probe rsp` | beacon 通了但 Rsp 丢失（nonce 不匹配/被去重） | 查 server 是否打印 ProbeReq；确认 nonce 一致 |

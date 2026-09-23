/**
 * @file socket_app_config.h
 * @brief 智能插座产品级配置(唯一真相源)。
 *
 * 借鉴涂鸦 tuya_app_config.h 的"扁平配置头"思想：所有产品级参数集中于此，
 * 各模块(socket_hal/socket_dev/socket_proto/usr_onenet_tm_user)据此编译。
 * 切换产品(单通道插头 / 双通道插座 / 多位排插) = 改本文件 + 重编。
 *
 * 默认值 = 当前双通道插座行为。各宏可被工程级 -D 覆盖。
 */
#ifndef __SOCKET_APP_CONFIG_H__
#define __SOCKET_APP_CONFIG_H__

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ======================================================================== */
/* 1. 产品元信息                                                              */
/* ======================================================================== */
#ifndef SOCK_PRODUCT_NAME
#define SOCK_PRODUCT_NAME          "ln882h_onenet_socket_v1"
#endif

/* 开发期回退配网：KV 无凭据时用固定凭据直连(保持旧硬编码行为，方便无 APP 调试云端)。
 * 仅填 RAM 不写 KV。单个开关控制：量产置 0 即彻底走 BLE 配网。 */
#ifndef SOCK_DEV_WIFI_EN
#define SOCK_DEV_WIFI_EN           0       /* 1=开启开发回退 0=仅 BLE 配网 */
#endif
#if SOCK_DEV_WIFI_EN
#define SOCK_DEV_WIFI_SSID         "yl123"
#define SOCK_DEV_WIFI_PWD          "ln123456"
#else
#define SOCK_DEV_WIFI_SSID         ""
#define SOCK_DEV_WIFI_PWD          ""
#endif

/* 是否启用"总开关"语义(Switch 作用于全部通道)。单通道产品可关。 */
#ifndef SOCK_CHANNELS_TOTAL_EN
#define SOCK_CHANNELS_TOTAL_EN     1
#endif

/* ======================================================================== */
/* 2. 通道(继电器)                                                            */
/*    通道数端到端可配：设备 SOCK_CH_MAX ↔ OneNet 云端 switch_1..switch_N ↔ BLE 0x21..0x(20+N) */
/*    上限 8(BLE protocol_gen 已定义到 ch8)。默认 2(云端物模型 switch_1/switch_2)。 */
/* ======================================================================== */
#ifndef SOCK_CH_MAX
#define SOCK_CH_MAX                1u       /* 1..8 */
#endif

/* 继电器类型 */
#define SOCK_RELAY_TYPE_ELEC       0        /* 电保持(普通继电器) */
#define SOCK_RELAY_TYPE_MAG        1        /* 磁保持 */

/* 每通道：继电器类型/管脚/合闸电平。
 * 管脚号直接按 GPIO 顺序：0..15 = PA0..PA15，16..31 = PB0..PB15(socket_hal.c 换算)。
 * 0xFF = 板上未接(HAL 会跳过该通道的 GPIO 操作)。 */
#ifndef SOCK_CH1_RELAY_TYPE
#define SOCK_CH1_RELAY_TYPE        SOCK_RELAY_TYPE_ELEC
#endif
#ifndef SOCK_CH1_RELAY_PIN
#define SOCK_CH1_RELAY_PIN         19u       /* PB3 */
#endif
#ifndef SOCK_CH1_RELAY_LEVEL
#define SOCK_CH1_RELAY_LEVEL       1u       /* 1=高电平合闸 0=低电平合闸 */
#endif
#ifndef SOCK_CH1_LED_EN
#define SOCK_CH1_LED_EN            0
#endif

#ifndef SOCK_CH2_RELAY_TYPE
#define SOCK_CH2_RELAY_TYPE        SOCK_RELAY_TYPE_ELEC
#endif
#ifndef SOCK_CH2_RELAY_PIN
#define SOCK_CH2_RELAY_PIN         0xFFu    /* 参考板(涂鸦单通道插头)无 CH2；双通道板按原理图填 */
#endif
#ifndef SOCK_CH2_RELAY_LEVEL
#define SOCK_CH2_RELAY_LEVEL       1u
#endif
#ifndef SOCK_CH2_LED_EN
#define SOCK_CH2_LED_EN            0
#endif

/* ch3..ch8 默认未接(0xFF)；多通道排插按原理图逐通道覆盖(管脚+合闸电平)。 */
#ifndef SOCK_CH3_RELAY_PIN
#define SOCK_CH3_RELAY_PIN         0xFFu
#endif
#ifndef SOCK_CH3_RELAY_LEVEL
#define SOCK_CH3_RELAY_LEVEL       1u
#endif
#ifndef SOCK_CH4_RELAY_PIN
#define SOCK_CH4_RELAY_PIN         0xFFu
#endif
#ifndef SOCK_CH4_RELAY_LEVEL
#define SOCK_CH4_RELAY_LEVEL       1u
#endif
#ifndef SOCK_CH5_RELAY_PIN
#define SOCK_CH5_RELAY_PIN         0xFFu
#endif
#ifndef SOCK_CH5_RELAY_LEVEL
#define SOCK_CH5_RELAY_LEVEL       1u
#endif
#ifndef SOCK_CH6_RELAY_PIN
#define SOCK_CH6_RELAY_PIN         0xFFu
#endif
#ifndef SOCK_CH6_RELAY_LEVEL
#define SOCK_CH6_RELAY_LEVEL       1u
#endif
#ifndef SOCK_CH7_RELAY_PIN
#define SOCK_CH7_RELAY_PIN         0xFFu
#endif
#ifndef SOCK_CH7_RELAY_LEVEL
#define SOCK_CH7_RELAY_LEVEL       1u
#endif
#ifndef SOCK_CH8_RELAY_PIN
#define SOCK_CH8_RELAY_PIN         0xFFu
#endif
#ifndef SOCK_CH8_RELAY_LEVEL
#define SOCK_CH8_RELAY_LEVEL       1u
#endif

/* 总控防浪涌：ON 时分通道错峰合闸，避免多路同时合闸的浪涌电流。 */
#ifndef SOCK_SWITCH_STAGGER_EN
#define SOCK_SWITCH_STAGGER_EN     1
#endif
#ifndef SOCK_SWITCH_STAGGER_MS
#define SOCK_SWITCH_STAGGER_MS     100u     /* 前一通道合闸后多久合下一通道 */
#endif

/* 上电状态：0=断电记忆 1=常开 2=常关 */
#ifndef SOCK_POWER_ON_MODE
#define SOCK_POWER_ON_MODE         0
#endif

/* ======================================================================== */
/* 3. 按键                                                                    */
/* ======================================================================== */
#ifndef SOCK_KEY_NUM
#define SOCK_KEY_NUM               1u       /* 1..(当前实现为单按键状态机) */
#endif

/* 按键 0 */
#ifndef SOCK_KEY0_PIN
#define SOCK_KEY0_PIN              7u       /* PA7 */
#endif
#ifndef SOCK_KEY0_ACTIVE_LEVEL
#define SOCK_KEY0_ACTIVE_LEVEL     0        /* 0=低有效(下拉/接地按下) */
#endif
#ifndef SOCK_KEY0_DEBOUNCE_MS
#define SOCK_KEY0_DEBOUNCE_MS      50u
#endif
#ifndef SOCK_KEY0_LONG_MS
#define SOCK_KEY0_LONG_MS          2000u    /* 长按阈值 */
#endif
#ifndef SOCK_KEY0_MULTI_WIN_MS
#define SOCK_KEY0_MULTI_WIN_MS     400u     /* 连击窗口 */
#endif
#ifndef SOCK_KEY0_MULTI_MIN
#define SOCK_KEY0_MULTI_MIN        3u       /* 判定多击的最少次数 */
#endif

/* 按键 click→功能 映射(解耦按键识别与业务，借鉴涂鸦 app_elec_button)。
 * 功能码：0=无 1=全通道翻转 2..9=通道N翻转 10=本地复位配网 11=童锁解锁 */
#define SOCK_KEY_FUNC_NONE              0
#define SOCK_KEY_FUNC_ALL_TOGGLE        1
#define SOCK_KEY_FUNC_CH1_TOGGLE        2
#define SOCK_KEY_FUNC_CH2_TOGGLE        3
#define SOCK_KEY_FUNC_CH3_TOGGLE        4
#define SOCK_KEY_FUNC_CH4_TOGGLE        5
#define SOCK_KEY_FUNC_CH5_TOGGLE        6
#define SOCK_KEY_FUNC_CH6_TOGGLE        7
#define SOCK_KEY_FUNC_CH7_TOGGLE        8
#define SOCK_KEY_FUNC_CH8_TOGGLE        9
#define SOCK_KEY_FUNC_LOCAL_RESET       10
#define SOCK_KEY_FUNC_CHILD_LOCK_UNLOCK 11

#ifndef SOCK_KEY0_FUNC_SHORT
#define SOCK_KEY0_FUNC_SHORT        SOCK_KEY_FUNC_ALL_TOGGLE
#endif
#ifndef SOCK_KEY0_FUNC_LONG
#define SOCK_KEY0_FUNC_LONG         SOCK_KEY_FUNC_LOCAL_RESET
#endif
#ifndef SOCK_KEY0_FUNC_MULTI
#define SOCK_KEY0_FUNC_MULTI        SOCK_KEY_FUNC_CHILD_LOCK_UNLOCK
#endif

/* ======================================================================== */
/* 4. 指示灯                                                                  */
/* ======================================================================== */
#ifndef SOCK_LED_NET_EN
#define SOCK_LED_NET_EN             1
#endif
#ifndef SOCK_LED_NET_PIN
#define SOCK_LED_NET_PIN            6u       /* PA6 */
#endif
#ifndef SOCK_LED_NET_LEVEL
#define SOCK_LED_NET_LEVEL          0u
#endif
/* 网络灯与电源指示灯复用(单 LED 同时表达联网/继电器) */
#ifndef SOCK_LED_NET_MUX_POWER
#define SOCK_LED_NET_MUX_POWER      1
#endif
#ifndef SOCK_LED_OFFLINE_BLINK_MS
#define SOCK_LED_OFFLINE_BLINK_MS   1000u   /* 离线慢闪周期 */
#endif
/* light_mode：0=跟随继电器 1=反相 2=常关 3=常开 */
#ifndef SOCK_LIGHT_MODE_DEFAULT
#define SOCK_LIGHT_MODE_DEFAULT     0
#endif

/* ======================================================================== */
/* 5. 计量                                                                    */
/* ======================================================================== */
#ifndef SOCK_METER_ENABLE
#define SOCK_METER_ENABLE           1       /* 计量总开关；=0 时所有 hal_meter_*.c 均为空，socket_meter 会出现链接错误 */
#endif

/* 计量芯片选择(多选一)。对应 hal_meter_<chip>.c，由 CMake 按此选编。 */
#define SOCK_METER_CHIP_STUB        0       /* 模拟值(无硬件) */
#define SOCK_METER_CHIP_BL0942      1       /* UART */
#define SOCK_METER_CHIP_BL0937      2       /* CF/CF1 脉冲 */
#define SOCK_METER_CHIP_HLW8032     3       /* UART */
#ifndef SOCK_METER_CHIP
#define SOCK_METER_CHIP             SOCK_METER_CHIP_BL0937
#endif
#ifndef SOCK_METER_UART_ID
#define SOCK_METER_UART_ID          1u      /* 串口号：0=UART0(日志口勿用) 1=UART1(PA2/PA3) 2=UART2 */
#endif
/* BL0937 脉冲测频用的硬件定时器：TIMER0/1/2 可选(TIMER3 已被 ln_pm 电源管理占用)。 */
#ifndef SOCK_METER_BL0937_TIMER_ID
#define SOCK_METER_BL0937_TIMER_ID  1u
#endif
/* BL0942 片选地址(0~3，由芯片 A1/A2_NCS 管脚上/下拉决定，默认悬空=0)。 */
#ifndef SOCK_METER_BL0942_ADDR
#define SOCK_METER_BL0942_ADDR     0u
#endif

/* BL0937/HLW8012(CF/CF1 脉冲计量)管脚(自研板)。
 * 管脚号为 GPIO 顺序编号，换算在 socket_hal.c。 */
#ifndef SOCK_METER_BL0937_SEL_PIN
#define SOCK_METER_BL0937_SEL_PIN   22u      /* PB6：SEL=1 选电压 / 0 选电流(CF1 复用) */
#endif
#ifndef SOCK_METER_BL0937_SEL_LEVEL
#define SOCK_METER_BL0937_SEL_LEVEL 1u
#endif
#ifndef SOCK_METER_BL0937_CF1_PIN
#define SOCK_METER_BL0937_CF1_PIN   21u      /* PB5：电压/电流脉冲(由 SEL 选择) */
#endif
#ifndef SOCK_METER_BL0937_CF_PIN
#define SOCK_METER_BL0937_CF_PIN    20u      /* PB4：有功功率脉冲 */
#endif
/* CF/CF1 输入上下拉：0=下拉(涂鸦板有外部上拉时的参考配置)
 * 1=上拉(板卡 CF/CF1 为开漏输出且无外部上拉时用，否则管脚恒低无脉冲)。 */
#ifndef SOCK_METER_BL0937_INPUT_PULLUP
#define SOCK_METER_BL0937_INPUT_PULLUP 1
#endif
/* 产测校准基准(×10 定点；产测写入 KV 后可覆盖) */
#ifndef SOCK_METER_CAL_VOLTAGE
#define SOCK_METER_CAL_VOLTAGE      2200u
#endif
#ifndef SOCK_METER_CAL_CURRENT
#define SOCK_METER_CAL_CURRENT      392u
#endif
#ifndef SOCK_METER_CAL_POWER
#define SOCK_METER_CAL_POWER        864u
#endif

/* ---- 成品产测(计量校准，参考涂鸦 ty_app_elec_factory/trigger_factory) ---- */
/* 触发：上电扫描测试 AP(对照涂鸦 tuya_mdev_test1/2)，扫到且信号达标即进产测；
 * 未扫到则进入正常工作模式。校准标准负载即上面的 SOCK_METER_CAL_*。 */
#ifndef SOCK_FACTORY_EN
#define SOCK_FACTORY_EN            1
#endif
#ifndef SOCK_FACTORY_WIFI_SSID
#define SOCK_FACTORY_WIFI_SSID     "tuya_mdev_test1"   /* 产测上位机热点名 */
#endif
#ifndef SOCK_FACTORY_WIFI_RSSI_MIN
#define SOCK_FACTORY_WIFI_RSSI_MIN (-60)     /* dBm；低于该值视为信号不足，不触发 */
#endif
#ifndef SOCK_FACTORY_SCAN_TIMEOUT_MS
#define SOCK_FACTORY_SCAN_TIMEOUT_MS 8000u   /* 上电扫描等待上限 */
#endif
/* 防呆(参考涂鸦 ENABLE_CAL_FAILED_NOT_INIT_BUTTON)：使能计量且产测未通过(未校准)时，
 * 按键功能不生效；产测触发手势本身仍放行(否则无法进入校准解锁)。*/
#ifndef SOCK_FACTORY_KEY_GUARD_EN
#define SOCK_FACTORY_KEY_GUARD_EN  1
#endif

/* 上报策略：周期 OR 变化量(取先到者)，变化量触发有最小间隔地板 */
#ifndef SOCK_METER_REPORT_PERIOD_MS
#define SOCK_METER_REPORT_PERIOD_MS (30u * 1000u)
#endif
#ifndef SOCK_METER_REPORT_MIN_MS
#define SOCK_METER_REPORT_MIN_MS    (1u * 1000u)
#endif
#ifndef SOCK_METER_REPORT_DELTA_W
#define SOCK_METER_REPORT_DELTA_W   2.0f
#endif
#ifndef SOCK_METER_REPORT_DELTA_PCT
#define SOCK_METER_REPORT_DELTA_PCT 0.10f
#endif

/* ======================================================================== */
/* 6. 保护(过充 / 故障)                                                       */
/* ======================================================================== */
#ifndef SOCK_OVERCHARGE_EN
#define SOCK_OVERCHARGE_EN          0
#endif
#ifndef SOCK_OVERCHARGE_POWER_W
#define SOCK_OVERCHARGE_POWER_W     2.0f
#endif
#ifndef SOCK_OVERCHARGE_DUR_MS
#define SOCK_OVERCHARGE_DUR_MS      (60u * 1000u)
#endif

#ifndef SOCK_FAULT_EN
#define SOCK_FAULT_EN               1
#endif
#ifndef SOCK_FAULT_DEBOUNCE_MS
#define SOCK_FAULT_DEBOUNCE_MS      (3u * 1000u)
#endif
/* 故障锁定后的恢复去抖：电压/电流/功率全部回到正常范围并持续该时长 → 解锁
 * (重新武装故障检测，允许再开继电器)。锁定期内任何来源的开继电器请求被拒绝。 */
#ifndef SOCK_FAULT_RECOVER_MS
#define SOCK_FAULT_RECOVER_MS       (5u * 1000u)
#endif
#ifndef SOCK_FAULT_OV_CURR_A
#define SOCK_FAULT_OV_CURR_A        16.0f
#endif
#ifndef SOCK_FAULT_OV_VOL_V
#define SOCK_FAULT_OV_VOL_V         265.0f
#endif
#ifndef SOCK_FAULT_OV_PWR_W
#define SOCK_FAULT_OV_PWR_W         3680.0f
#endif
#ifndef SOCK_FAULT_LS_VOL_V
#define SOCK_FAULT_LS_VOL_V         125.0f
#endif

/* ======================================================================== */
/* 7. 定时(《timer_dp_protocol_v1.0.1.md》)                                    */
/*    标准定时 = 物模型 timer 属性(string,base64 N×9B/点，全量覆盖)；           */
/*    倒计时/循环/随机/点动为旧 BLE 单点结构实现，按宏裁剪，暂不打开。          */
/* ======================================================================== */
#ifndef SOCK_TIMER_STANDARD_EN
#define SOCK_TIMER_STANDARD_EN    1        /* 标准定时(DP44 格式, 0=整体裁剪) */
#endif
#ifndef SOCK_TIMER_TASK_MAX
#define SOCK_TIMER_TASK_MAX       20u      /* 标准定时点数上限(20×9B=180B→240B base64<256) */
#endif
#ifndef SOCK_TIMER_COUNTDOWN_EN
#define SOCK_TIMER_COUNTDOWN_EN   0
#endif
#ifndef SOCK_TIMER_CYCLE_EN
#define SOCK_TIMER_CYCLE_EN       0
#endif
#ifndef SOCK_TIMER_RANDOM_EN
#define SOCK_TIMER_RANDOM_EN      0
#endif
#ifndef SOCK_TIMER_INCHING_EN
#define SOCK_TIMER_INCHING_EN     0
#endif
#ifndef SOCK_RANDOM_TOGGLE_PROB
#define SOCK_RANDOM_TOGGLE_PROB     5u       /* 每分钟 1/N 概率评估翻转 */
#endif
#ifndef SOCK_RANDOM_MIN_DWELL_MIN
#define SOCK_RANDOM_MIN_DWELL_MIN   5u       /* 两次翻转最小间隔(分钟) */
#endif

/* ======================================================================== */
/* 8. 童锁                                                                    */
/* ======================================================================== */
#ifndef SOCK_CHILD_LOCK_EN
#define SOCK_CHILD_LOCK_EN          1
#endif
/* 童锁自动回锁(解锁后 N 秒自动加锁)，0=不自动回锁。当前未实现，预留。 */
#ifndef SOCK_CHILD_LOCK_AUTO_LOCK_EN
#define SOCK_CHILD_LOCK_AUTO_LOCK_EN 0
#endif
#ifndef SOCK_CHILD_LOCK_AUTO_LOCK_MS
#define SOCK_CHILD_LOCK_AUTO_LOCK_MS (5u * 1000u)
#endif

/* ======================================================================== */
/* 9. 云端属性名(对应涂鸦 DPID；OneNet 物模型标识符 model-18UjOqwFl6.json)     */
/*    除 switch_N 随通道数展开外，其余由物模型定义、固定。                   */
/* ======================================================================== */
#define SOCK_PROP_SWITCH_CH(n)     "switch_"#n   /* 相邻字符串拼接 → "switch_1" */
#define SOCK_PROP_VOLTAGE          "Voltage"
#define SOCK_PROP_CURRENT          "Current"
#define SOCK_PROP_POWER            "Power"
#define SOCK_PROP_ENERGY           "PowerConsumption"
#define SOCK_PROP_OVERCHARGE       "overcharge"    /* 过充保护(bool rw) */
#define SOCK_PROP_ALARM            "Alarm"         /* 故障告警(enum rw) 0=过流 1=过压 2=欠压 3=过载 */
#define SOCK_PROP_TIMER            "timer"         /* 标准定时(string rw, base64 N×9B) */
#define SOCK_PROP_MAC              "MAC"           /* 设备MAC(string r, 12位大写hex) */
#define SOCK_PROP_SN               "SN"            /* 设备SN(string r, 产测烧录前为空串) */
#define SOCK_PROP_VERSION          "Verison"       /* 固件版本(string r, 平台侧标识符原文) */

/* 固件版本字符串(物模型 Verison 属性上报值)。 */
#ifndef SOCK_FW_VERSION
#define SOCK_FW_VERSION            "1.0.1"
#endif

#define SOCK_PROP_SN_VALUE          "FGAETYVA001"
/* 旧物模型(MQTT-model-H8EAwfJ2a8.json)的属性集，新物模型已删除。功能仍保留在
 * 本地/BLE，如需恢复云端属性(配合平台重建物模型)置 1。默认 0。 */
#ifndef SOCK_TM_LEGACY_EN
#define SOCK_TM_LEGACY_EN          0
#endif
#define SOCK_PROP_SWITCH           "Switch"
#define SOCK_PROP_RELAY_STATUS     "relay_status"
#define SOCK_PROP_LIGHT_MODE       "light_mode"
#define SOCK_PROP_CHILD_LOCK       "child_lock"
#define SOCK_PROP_REMOTE           "remote_enable"
#define SOCK_PROP_CYCLE_TIMER      "cycle_timer"
#define SOCK_PROP_RANDOM_TIMER     "random_timer"
#define SOCK_PROP_INCHING          "switch_inching"
#define SOCK_PROP_FAULT            "fault"

/* ======================================================================== */
/* 10. BLE 广播包(《BLE通讯协议-电工类产品-融合版.md》第六节)                   */
/*     广播含 3 段：名称 "前缀_MAC低2字节" + 厂商数据(WiFi MAC+厂商码+PID)      */
/*     + 服务UUID 0xC5{PID}；GATT 服务仍为 0xE0{PID}(usr_ble_app.c)。         */
/* ======================================================================== */
#ifndef SOCK_BLE_ADV_NAME
#define SOCK_BLE_ADV_NAME          "WH"    /* 广播名前缀, 名称=前缀_%02X%02X */
#endif
#ifndef SOCK_BLE_MFR_CODE
#define SOCK_BLE_MFR_CODE          0x68u   /* 制造商代码(文汇) */
#endif
#ifndef SOCK_BLE_PID
#define SOCK_BLE_PID               0xEAu   /* 产品ID(0xEA=WH01ESK-EA 1路计量单插) */
#endif
#define SOCK_BLE_CAT_CODE          0xC5u   /* 品类代码(0xC5=电工), 广播服务UUID=0xC5{PID} */

/* ---- 应用层加密(融合版协议第八节) ----
 * 握手 0x00 下行带 nonce_app(8B) 且本宏=1 → 设备回 15B(含 nonce_dev)走加密模式，
 * 0x01 校验通过后双方 HKDF 派生 session_key，非白名单指令(0x00/0x01/0x0A 除外)
 * 走 AES-128-CTR 加密帧(明文 4B seq + 密文)。0x00 下行仅 "CCHIP"(5B) 则自动
 * 回退纯明文模式(兼容旧 APP)。 */
#ifndef SOCK_BLE_PSK_EN
#define SOCK_BLE_PSK_EN            1
#endif
/* 联调 PSK(一型一密，文档 8.1 联调值；正式版改为云端下发/产测烧录)。 */
#ifndef SOCK_BLE_PSK
#define SOCK_BLE_PSK               {0x00,0x11,0x22,0x33,0x44,0x55,0x66,0x77, \
                                     0x88,0x99,0xAA,0xBB,0xCC,0xDD,0xEE,0xFF}
#endif

/* ======================================================================== */
/* 11. OTA(云端下发固件升级,socket_ota 模块)                                */
/*     触发：OneNET 下发 $sys/{pid}/{dev}/ota/inform，params[0] = 固件包 URL。 */
/* ======================================================================== */
#ifndef SOCK_OTA_EN
#define SOCK_OTA_EN               1        /* 1=使能云端 OTA 0=禁用(接口空实现) */
#endif
#ifndef SOCK_OTA_URL_MAX
#define SOCK_OTA_URL_MAX          512      /* 升级包 URL 缓冲长度 */
#endif
#ifndef SOCK_OTA_TASK_STACK
#define SOCK_OTA_TASK_STACK       (4u*1024u) /* 下载任务栈(httpsclient 需要大栈) */
#endif
#ifndef SOCK_OTA_RETRY_MAX
#define SOCK_OTA_RETRY_MAX        3        /* 下载传输失败重试次数(镜像预检失败不重试) */
#endif

#ifdef __cplusplus
}
#endif

#endif /* __SOCKET_APP_CONFIG_H__ */

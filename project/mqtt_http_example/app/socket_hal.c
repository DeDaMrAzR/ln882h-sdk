/**
 * @file socket_hal.c
 * @brief 智能插座 HAL 桩实现 + 本地控制(按键状态机/LED 指示)。
 *
 * TODO(真实硬件)：替换下列桩为板级驱动：
 *   - 继电器/LED：GPIO 输出(查板子管脚表)。
 *   - 按键：hal_key_raw_pressed() 接真实 GPIO 输入电平。
 *   - 计量：BL0942/BL0937 等 UART 计量IC 的读寄存器解析。
 *   - 过零检测：GPIO 中断(50/60Hz 自适应)。
 */

#include "socket_hal.h"
#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/system_parameter.h"
#include "utils/reboot_trace/reboot_trace.h"

#include <math.h>

/*===========================================================================*/
/* 继电器                                                                     */
/*===========================================================================*/
static bool s_relay[HAL_RELAY_CH_MAX] = {false, false};

void hal_board_init(void)
{
    for (uint8_t i = 0; i < HAL_RELAY_CH_MAX; i++) {
        s_relay[i] = false;
        /* TODO: hal_gpio_init(relay_pin[i], OUTPUT); hal_gpio_write(relay_pin[i], 0); */
    }
    hal_led_set_net(false);
    hal_key_init();
    /* TODO: 计量IC UART 初始化 */
    LOG(LOG_LVL_INFO, "[hal] board init (stub)\r\n");
}

void hal_relay_set(uint8_t ch, bool on)
{
    if (ch >= HAL_RELAY_CH_MAX) {
        return;
    }
    s_relay[ch] = on;
    /* TODO: hal_gpio_write(relay_pin[ch], on); */
    LOG(LOG_LVL_INFO, "[hal] relay ch%d -> %s\r\n", ch + 1, on ? "ON" : "OFF");
}

bool hal_relay_get(uint8_t ch)
{
    if (ch >= HAL_RELAY_CH_MAX) {
        return false;
    }
    return s_relay[ch];
}

/*===========================================================================*/
/* 指示灯                                                                     */
/*===========================================================================*/
static bool     s_led_net_online   = false;
static uint32_t s_led_last_blink   = 0;
static bool     s_led_blink        = false;
static bool     s_led_last_output  = false;

void hal_led_set_net(bool online)
{
    if (s_led_net_online != online) {
        s_led_net_online = online;
        LOG(LOG_LVL_INFO, "[hal] net led -> %s\r\n", online ? "ONLINE" : "OFFLINE");
    }
}

void hal_led_tick(uint32_t now_ms, bool any_relay_on, uint8_t light_mode)
{
    bool target;

    if (!s_led_net_online) {
        /* 离线(MQTT/BLE 均未连)：慢闪 1Hz。 */
        if ((now_ms - s_led_last_blink) >= 1000u) {
            s_led_last_blink = now_ms;
            s_led_blink = !s_led_blink;
        }
        target = s_led_blink;
    } else {
        /* 在线：按 light_mode 决定。
         *   0=指示继电器 / 1=指示位置(相反) / 2=常关 / 3=常开 */
        switch (light_mode) {
            case 1:  target = !any_relay_on; break;
            case 2:  target = false;         break;
            case 3:  target = true;          break;
            default: target = any_relay_on;  break;
        }
    }

    if (target != s_led_last_output) {
        s_led_last_output = target;
        /* TODO: hal_gpio_write(led_pin, target); */
    }
}

/*===========================================================================*/
/* 按键(去抖 + 短/长/多击)                                                     */
/*===========================================================================*/
#define KEY_LONG_THRESH_MS      2000u   /* 长按阈值 */
#define KEY_MULTI_WINDOW_MS     400u    /* 多击连击窗口 */
#define KEY_MULTI_MIN_TIMES     3u      /* 判定为多击的最少次数 */

static bool     s_key_last_raw      = false;
static uint32_t s_key_press_tick    = 0;
static bool     s_key_long_fired    = false;
static uint8_t  s_key_short_cnt     = 0;
static uint32_t s_key_last_short    = 0;

void hal_key_init(void)
{
    s_key_last_raw   = false;
    s_key_press_tick = 0;
    s_key_long_fired = false;
    s_key_short_cnt  = 0;
    s_key_last_short = 0;
    /* TODO: hal_gpio_init(key_pin, INPUT_PULLUP); */
}

bool hal_key_raw_pressed(void)
{
    /* 桩：无实体按键，恒返回未按下。真实硬件在此读取 GPIO 输入电平(低有效/高有效按板子)。 */
    return false;
}

hal_key_evt_t hal_key_poll(uint32_t now_ms)
{
    bool raw = hal_key_raw_pressed();
    hal_key_evt_t evt = HAL_KEY_EVT_NONE;

    if (raw && !s_key_last_raw) {
        /* 按下沿 */
        s_key_press_tick = now_ms;
        s_key_long_fired = false;
    } else if (!raw && s_key_last_raw) {
        /* 释放沿 */
        uint32_t dur = now_ms - s_key_press_tick;
        if (dur < KEY_LONG_THRESH_MS) {
            s_key_short_cnt++;
            s_key_last_short = now_ms;
        } else {
            /* 长按在保持期间已在阈值处触发；此处兜底(未触发则补发)。 */
            if (!s_key_long_fired) {
                evt = HAL_KEY_EVT_LONG_PRESS;
                s_key_long_fired = true;
            }
            s_key_short_cnt = 0;
        }
    } else if (raw && s_key_last_raw) {
        /* 保持：达到长按阈值即触发(无需等释放)。 */
        if (!s_key_long_fired && ((now_ms - s_key_press_tick) >= KEY_LONG_THRESH_MS)) {
            evt = HAL_KEY_EVT_LONG_PRESS;
            s_key_long_fired = true;
        }
    }
    s_key_last_raw = raw;

    /* 短按/多击：连击窗口结束后判定。 */
    if ((s_key_short_cnt > 0u) && !raw &&
        ((now_ms - s_key_last_short) >= KEY_MULTI_WINDOW_MS)) {
        if (s_key_short_cnt >= KEY_MULTI_MIN_TIMES) {
            evt = HAL_KEY_EVT_MULTI_PRESS;
        } else {
            evt = HAL_KEY_EVT_SHORT_PRESS;
        }
        s_key_short_cnt = 0;
    }

    return evt;
}

/*===========================================================================*/
/* 计量(模拟值)                                                               */
/*===========================================================================*/
void hal_meter_read(float *voltage, float *current, float *power)
{
    /* 任意通道导通即视为带载。 */
    bool loaded = hal_relay_get(0) || hal_relay_get(1);

    float v = 220.0f;
    /* 用系统 tick 产生缓慢变化，模拟负载波动。 */
    uint32_t t = OS_GetTicks();
    float ripple = (loaded ? (0.45f + 0.10f * sinf((float)t / 3000.0f)) : 0.0f);

    if (voltage) {
        *voltage = v;
    }
    if (current) {
        *current = ripple;
    }
    if (power) {
        *power = v * ripple;
    }

    /* TODO: 真实计量 IC 读取，并按校准系数换算(产测校准值见需求文档 7.5/8)。 */
}

/*===========================================================================*/
/* 系统：重置配网                                                             */
/*===========================================================================*/
void hal_system_reset_pairing(void)
{
    LOG(LOG_LVL_WARN, "[hal] reset pairing: clear STA cred & reboot\r\n");
    /* 清除已存的 STA 连接配置(SSID/PSK 等)，使下次启动进入配网态。
     * 注：本示例 SSID 在 usr_app.c 写死，真实量产固件由 BLE 配网写入该参数。 */
    sysparam_sta_conn_cfg_factory_reset();
    OS_MsDelay(50);   /* 留点时间让日志/写 flash 落盘 */
    ln_chip_reboot(); /* 软重启，不返回 */
}

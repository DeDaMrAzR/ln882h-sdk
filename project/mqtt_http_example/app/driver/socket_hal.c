/**
 * @file socket_hal.c
 * @brief 智能插座 HAL：继电器/指示灯/按键的 LN882H GPIO 驱动 + 本地控制(按键状态机)。
 *
 * 管脚编号直接按 GPIO 顺序：0..15 = PA0..PA15，16..31 = PB0..PB15。
 * 管脚配 0xFF(板上未接)时对应 GPIO 操作自动跳过，仅记录状态。
 * 计量驱动按 SOCK_METER_CHIP 选编独立文件(hal_meter_stub/bl0942/bl0937.c)。
 * 过零检测(50/60Hz 自适应)待按 GPIO 中断 + 定时器实现，见需求分解 7.3。
 */

#include "socket_hal.h"
#include "socket_app_config.h"   /* 产品级配置(唯一真相源) */
#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/system_parameter.h"
#include "utils/reboot_trace/reboot_trace.h"

#include "hal/hal_gpio.h"

/*===========================================================================*/
/* 管脚编号 -> LN882H GPIOA/GPIOB 换算                                         */
/*   编号直接按 GPIO 顺序：0..15 = PA0..PA15，16..31 = PB0..PB15。            */
/*===========================================================================*/
#define SOCK_IO_NONE    0xFFu    /* 板上未接管脚 */

bool sock_io_lookup(uint8_t io, uint32_t *base, gpio_pin_t *pin)
{
    if (io == SOCK_IO_NONE) {
        return false;
    }
    if (io < 16u) {
        if (base) { *base = GPIOA_BASE; }
        if (pin)  { *pin  = (gpio_pin_t)((uint16_t)1u << io); }
        return true;
    }
    if (io < 32u) {
        if (base) { *base = GPIOB_BASE; }
        if (pin)  { *pin  = (gpio_pin_t)((uint16_t)1u << (io - 16u)); }
        return true;
    }
    return false;
}

/* 输出脚：初始化并输出指定电平。未接/不在映射表的管脚跳过(仅告警一次由调用方打印)。 */
static void sock_gpio_output_init(uint8_t io, uint8_t level)
{
    uint32_t base;
    gpio_pin_t pin;
    gpio_init_t_def cfg;

    if (!sock_io_lookup(io, &base, &pin)) {
        return;
    }
    cfg.pin   = pin;
    cfg.pull  = GPIO_PULL_NONE;
    cfg.speed = GPIO_HIGH_SPEED;
    cfg.mode  = GPIO_MODE_DIGITAL;
    cfg.dir   = GPIO_OUTPUT;
    hal_gpio_init(base, &cfg);
    if (level) {
        hal_gpio_pin_set(base, pin);
    } else {
        hal_gpio_pin_reset(base, pin);
    }
}

static void sock_gpio_output_write(uint8_t io, uint8_t level)
{
    uint32_t base;
    gpio_pin_t pin;

    if (!sock_io_lookup(io, &base, &pin)) {
        return;
    }
    if (level) {
        hal_gpio_pin_set(base, pin);
    } else {
        hal_gpio_pin_reset(base, pin);
    }
}

/* 输入脚：初始化(偏置随 active_level —— 低有效配上拉，高有效配下拉，悬空时电平确定)。 */
static void sock_gpio_input_init(uint8_t io, uint8_t active_level)
{
    uint32_t base;
    gpio_pin_t pin;
    gpio_init_t_def cfg;

    if (!sock_io_lookup(io, &base, &pin)) {
        return;
    }
    cfg.pin   = pin;
    cfg.pull  = active_level ? GPIO_PULL_DOWN : GPIO_PULL_UP;
    cfg.speed = GPIO_HIGH_SPEED;
    cfg.mode  = GPIO_MODE_DIGITAL;
    cfg.dir   = GPIO_INPUT;
    hal_gpio_init(base, &cfg);
}

static bool sock_gpio_input_read(uint8_t io)
{
    uint32_t base;
    gpio_pin_t pin;

    if (!sock_io_lookup(io, &base, &pin)) {
        return false;
    }
    return (hal_gpio_pin_input_read(base, pin) != 0u);
}

/*===========================================================================*/
/* 继电器                                                                     */
/*===========================================================================*/
static bool s_relay[HAL_RELAY_CH_MAX] = {false, false};

/* 每通道管脚/合闸电平(GPIO 顺序编号)，来自 socket_app_config.h。 */
static const uint8_t s_relay_io[HAL_RELAY_CH_MAX] = {
    SOCK_CH1_RELAY_PIN,
#if HAL_RELAY_CH_MAX >= 2
    SOCK_CH2_RELAY_PIN,
#endif
#if HAL_RELAY_CH_MAX >= 3
    SOCK_CH3_RELAY_PIN,
#endif
#if HAL_RELAY_CH_MAX >= 4
    SOCK_CH4_RELAY_PIN,
#endif
#if HAL_RELAY_CH_MAX >= 5
    SOCK_CH5_RELAY_PIN,
#endif
#if HAL_RELAY_CH_MAX >= 6
    SOCK_CH6_RELAY_PIN,
#endif
#if HAL_RELAY_CH_MAX >= 7
    SOCK_CH7_RELAY_PIN,
#endif
#if HAL_RELAY_CH_MAX >= 8
    SOCK_CH8_RELAY_PIN,
#endif
};

static const uint8_t s_relay_on_level[HAL_RELAY_CH_MAX] = {
    SOCK_CH1_RELAY_LEVEL,
#if HAL_RELAY_CH_MAX >= 2
    SOCK_CH2_RELAY_LEVEL,
#endif
#if HAL_RELAY_CH_MAX >= 3
    SOCK_CH3_RELAY_LEVEL,
#endif
#if HAL_RELAY_CH_MAX >= 4
    SOCK_CH4_RELAY_LEVEL,
#endif
#if HAL_RELAY_CH_MAX >= 5
    SOCK_CH5_RELAY_LEVEL,
#endif
#if HAL_RELAY_CH_MAX >= 6
    SOCK_CH6_RELAY_LEVEL,
#endif
#if HAL_RELAY_CH_MAX >= 7
    SOCK_CH7_RELAY_LEVEL,
#endif
#if HAL_RELAY_CH_MAX >= 8
    SOCK_CH8_RELAY_LEVEL,
#endif
};

void hal_board_init(void)
{
    uint8_t i;

    for (i = 0; i < HAL_RELAY_CH_MAX; i++) {
        s_relay[i] = false;
        /* 上电先输出"断开"电平(= 非合闸电平)，随后 socket_channel 恢复断电记忆。 */
        sock_gpio_output_init(s_relay_io[i], (uint8_t)!s_relay_on_level[i]);
        if (!sock_io_lookup(s_relay_io[i], NULL, NULL)) {
            LOG(LOG_LVL_WARN, "[hal] relay ch%d io=0x%02X not connected, skip\r\n",
                i + 1u, s_relay_io[i]);
        }
    }
#if SOCK_LED_NET_EN
    sock_gpio_output_init(SOCK_LED_NET_PIN, 0u);   /* 灯先灭，由 hal_led_tick 驱动 */
    if (!sock_io_lookup(SOCK_LED_NET_PIN, NULL, NULL)) {
        LOG(LOG_LVL_WARN, "[hal] net led io=%u not connected, skip\r\n",
            (unsigned)SOCK_LED_NET_PIN);
    }
#endif
    hal_key_init();
    /* 计量IC(UART/脉冲捕获)初始化在 hal_meter_<chip>.c 按芯片选编，此处不涉及。 */
    LOG(LOG_LVL_INFO, "[hal] board init: relay/led/key GPIO ready\r\n");
}

void hal_relay_set(uint8_t ch, bool on)
{
    if (ch >= HAL_RELAY_CH_MAX) {
        return;
    }
    s_relay[ch] = on;
    /* 电平映射：on -> 合闸电平；off -> 反相。磁保持继电器(SOCK_RELAY_TYPE_MAG)
     * 需改为双端脉冲驱动，当前仅支持电保持型。 */
    sock_gpio_output_write(s_relay_io[ch], on ? s_relay_on_level[ch]
                                              : (uint8_t)!s_relay_on_level[ch]);
    LOG(LOG_LVL_INFO, "[hal] relay ch%d -> %s\r\n", ch + 1u, on ? "ON" : "OFF");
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

/** 直接强控 LED 输出(产测等特殊灯效用)；同步内部状态，交还 hal_led_tick 后不跳变。 */
void hal_led_force(bool on)
{
#if SOCK_LED_NET_EN
    sock_gpio_output_write(SOCK_LED_NET_PIN,
                           on ? SOCK_LED_NET_LEVEL : (uint8_t)!SOCK_LED_NET_LEVEL);
#endif
    s_led_last_output = on;
}

void hal_led_tick(uint32_t now_ms, bool any_relay_on, uint8_t light_mode)
{
    bool target;

    if (!s_led_net_online) {
        /* 离线(MQTT/BLE 均未连)：慢闪 1Hz。 */
        if ((now_ms - s_led_last_blink) >= SOCK_LED_OFFLINE_BLINK_MS) {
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
#if SOCK_LED_NET_EN
        sock_gpio_output_write(SOCK_LED_NET_PIN,
                               target ? SOCK_LED_NET_LEVEL : (uint8_t)!SOCK_LED_NET_LEVEL);
#endif
    }
}

/*===========================================================================*/
/* 按键(去抖 + 短/长/多击)                                                     */
/*===========================================================================*/

static bool     s_key_last_raw      = false;
static uint32_t s_key_press_tick    = 0;
static bool     s_key_long_fired    = false;
static uint8_t  s_key_short_cnt     = 0;
static uint32_t s_key_last_short    = 0;

/* 采样去抖状态(独立于上层状态机，消 SOCK_KEY0_DEBOUNCE_MS 内的抖动)。 */
static bool     s_key_db_sample     = false;
static bool     s_key_db_stable     = false;
static uint32_t s_key_db_change_ms  = 0;

void hal_key_init(void)
{
    s_key_last_raw   = false;
    s_key_press_tick = 0;
    s_key_long_fired = false;
    s_key_short_cnt  = 0;
    s_key_last_short = 0;
    s_key_db_sample  = false;
    s_key_db_stable  = false;
    s_key_db_change_ms = 0;
    sock_gpio_input_init(SOCK_KEY0_PIN, (uint8_t)SOCK_KEY0_ACTIVE_LEVEL);
    if (!sock_io_lookup(SOCK_KEY0_PIN, NULL, NULL)) {
        LOG(LOG_LVL_WARN, "[hal] key0 io=%u not connected, always released\r\n",
            (unsigned)SOCK_KEY0_PIN);
    }
}

bool hal_key_raw_pressed(void)
{
    bool raw = (sock_gpio_input_read(SOCK_KEY0_PIN) ==
                (SOCK_KEY0_ACTIVE_LEVEL ? true : false));
    uint32_t now_ms = (uint32_t)OS_GetTicks() * (uint32_t)portTICK_PERIOD_MS;

    if (raw != s_key_db_sample) {
        s_key_db_sample    = raw;
        s_key_db_change_ms = now_ms;
    }
    if ((s_key_db_sample != s_key_db_stable) &&
        ((now_ms - s_key_db_change_ms) >= SOCK_KEY0_DEBOUNCE_MS)) {
        s_key_db_stable = s_key_db_sample;
    }
    return s_key_db_stable;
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
        if (dur < SOCK_KEY0_LONG_MS) {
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
        if (!s_key_long_fired && ((now_ms - s_key_press_tick) >= SOCK_KEY0_LONG_MS)) {
            evt = HAL_KEY_EVT_LONG_PRESS;
            s_key_long_fired = true;
        }
    }
    s_key_last_raw = raw;

    /* 短按/多击：连击窗口结束后判定。 */
    if ((s_key_short_cnt > 0u) && !raw &&
        ((now_ms - s_key_last_short) >= SOCK_KEY0_MULTI_WIN_MS)) {
        if (s_key_short_cnt >= SOCK_KEY0_MULTI_MIN) {
            evt = HAL_KEY_EVT_MULTI_PRESS;
        } else {
            evt = HAL_KEY_EVT_SHORT_PRESS;
        }
        s_key_short_cnt = 0;
    }

    return evt;
}

/* 计量驱动按 SOCK_METER_CHIP 选编独立文件：hal_meter_stub.c / hal_meter_bl0942.c /
 * hal_meter_bl0937.c(均实现 hal_meter_init/read/calibrate)。本文件不再含计量实现。 */

#if !SOCK_METER_ENABLE
/* 计量关闭(SOCK_METER_ENABLE=0)时的兜底实现：所有 hal_meter_*.c 均编译为空，
 * 这里提供零值实现避免 socket_meter 链接错误。上报的 V/I/P 恒为 0。 */
void hal_meter_init(void)
{
    LOG(LOG_LVL_WARN, "[hal] meter disabled (SOCK_METER_ENABLE=0), readings = 0\r\n");
}

void hal_meter_read(float *voltage, float *current, float *power)
{
    if (voltage) { *voltage = 0.0f; }
    if (current) { *current = 0.0f; }
    if (power)   { *power   = 0.0f; }
}

int hal_meter_calibrate(uint32_t v_x10, uint32_t i_ma, uint32_t p_x10)
{
    (void)v_x10; (void)i_ma; (void)p_x10;
    return -1;
}
#endif /* !SOCK_METER_ENABLE */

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

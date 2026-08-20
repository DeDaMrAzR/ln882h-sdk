/**
 * @file socket_factory.c
 * @brief 成品产测实现：按键触发 → 计量校准 → 状态/系数 KV 持久化 → LED 结果指示。
 *
 * 校准本体在 hal_meter_calibrate()(hal_meter_bl0937/bl0942.c，系数写
 * STORE_KEY_METERCAL)；本模块负责触发、流程编排、产测结果(STORE_KEY_MFSTAT)
 * 与灯效。流程对照涂鸦 EVT_ELEC_PROD_TEST: 全ON→快闪→校准→结果灯→全OFF。
 */

#include "socket_factory.h"
#include "socket_app_config.h"   /* SOCK_FACTORY_* / SOCK_METER_CAL_* */
#include "socket_store.h"
#include "socket_channel.h"      /* 通道开关 */
#include "socket_hal.h"          /* hal_led_force / hal_meter_calibrate */

#include "osal/osal.h"
#include "utils/debug/log.h"
#include "ln_utils.h"

#include "wifi.h"
#include "wifi_manager.h"

#include <string.h>

/*===========================================================================*/
/* 产测 LED 时序                                                              */
/*===========================================================================*/
#define FACTORY_LED_FAST_MS      250u    /* 快闪半周期(产测中) */
#define FACTORY_LED_RESULT_MS    3000u   /* 结果指示时长(成功常亮/失败常灭) */
#define FACTORY_SETTLE_MS        1500u   /* 通道合闸后稳定等待(对照涂鸦) */

#define FACTORY_TASK_STACK       (2u * 1024u)

/*===========================================================================*/
/* 状态                                                                       */
/*===========================================================================*/
static volatile uint8_t  s_status = SOCK_FACTORY_NOT_TESTED;  /* socket_factory_status_t */
static volatile uint8_t  s_led_mode = 0u;   /* 0=正常 1=快闪 2=常亮 3=常灭 */
static uint32_t          s_led_until_ms = 0u;
static uint32_t          s_led_last_toggle = 0u;
static bool              s_led_on = false;

static bool              s_task_started = false;
static volatile bool     s_mode_active = false;   /* 产测模式驻留：命中后置位，直到复位 */

/* 上电产测扫描结果(扫描回调置位，boot_check 等待)。 */
static volatile bool     s_scan_done = false;
static volatile bool     s_scan_hit  = false;
static volatile int8_t   s_scan_rssi = 0;

static OS_Thread_t       s_task;

static void socket_factory_task_entry(void *arg);

/*===========================================================================*/
/* 对外接口                                                                   */
/*===========================================================================*/
void socket_factory_init(void)
{
    uint8_t v = (uint8_t)SOCK_FACTORY_NOT_TESTED;

    store_get_u8(STORE_KEY_MFSTAT, &v, (uint8_t)SOCK_FACTORY_NOT_TESTED);
    s_status = ((v >= (uint8_t)SOCK_FACTORY_NOT_TESTED) &&
                (v <= (uint8_t)SOCK_FACTORY_FAIL))
               ? v : (uint8_t)SOCK_FACTORY_NOT_TESTED;
    /* 上次产测中断(只留 TESTING)按失败处理 */
    if (s_status == (uint8_t)SOCK_FACTORY_TESTING) {
        s_status = (uint8_t)SOCK_FACTORY_FAIL;
        store_set_u8(STORE_KEY_MFSTAT, s_status);
    }

    s_task_started = false;
    s_led_mode     = 0u;

    LOG(LOG_LVL_INFO, "[factory] init: status=%u\r\n", (unsigned)s_status);

    if (socket_factory_key_blocked()) {
        LOG(LOG_LVL_WARN, "[factory] not calibrated: BUTTON DISABLED until factory test pass\r\n");
    }
}

socket_factory_status_t socket_factory_status(void)
{
    return (socket_factory_status_t)s_status;
}

bool socket_factory_mode_active(void)
{
    return s_mode_active;
}

bool socket_factory_tested_ok(void)
{
    return (s_status == (uint8_t)SOCK_FACTORY_SUCCESS);
}

bool socket_factory_key_blocked(void)
{
#if SOCK_FACTORY_KEY_GUARD_EN && SOCK_METER_ENABLE
    return !socket_factory_tested_ok();
#else
    return false;
#endif
}

/*===========================================================================*/
/* 上电产测判定：扫描测试 AP                                                  */
/*===========================================================================*/
static void factory_scan_complete_cb(void *arg)
{
    ln_list_t *list = NULL;
    uint8_t node_count = 0u;
    ap_info_node_t *pnode;

    LN_UNUSED(arg);

    wifi_manager_ap_list_update_enable(LN_FALSE);
    wifi_manager_get_ap_list(&list, &node_count);

    LN_LIST_FOR_EACH_ENTRY(pnode, ap_info_node_t, list, list)
    {
        if (strcmp(pnode->info.ssid, SOCK_FACTORY_WIFI_SSID) == 0) {
            s_scan_hit  = true;
            s_scan_rssi = pnode->info.rssi;
            break;
        }
    }

    wifi_manager_ap_list_update_enable(LN_TRUE);
    s_scan_done = true;
}

bool socket_factory_boot_check(void)
{
    static wifi_scan_cfg_t scan_cfg = {
        .channel   = 0,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time = 20,
    };
    uint32_t waited = 0u;

    if (!SOCK_FACTORY_EN || s_task_started) {
        return false;
    }

    /* 1. 触发扫描并阻塞等待(回调在 wifi_manager 上下文置位)。 */
    s_scan_done = false;
    s_scan_hit  = false;
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_SCAN_COMPLETE, factory_scan_complete_cb);
    LOG(LOG_LVL_INFO, "[factory] boot scan for \"%s\"...\r\n", SOCK_FACTORY_WIFI_SSID);
    wifi_sta_scan(&scan_cfg);

    while (!s_scan_done && (waited < SOCK_FACTORY_SCAN_TIMEOUT_MS)) {
        OS_MsDelay(50u);
        waited += 50u;
    }
    if (!s_scan_done) {
        LOG(LOG_LVL_WARN, "[factory] scan timeout, normal mode\r\n");
        return false;
    }

    /* 2. 判定：未扫到 → 正常模式；信号不足 → 正常模式(对照涂鸦 PROD_TEST_WEAK_SIGNAL)。 */
    if (!s_scan_hit) {
        LOG(LOG_LVL_INFO, "[factory] test wifi not found, normal mode\r\n");
        return false;
    }
    if (s_scan_rssi < SOCK_FACTORY_WIFI_RSSI_MIN) {
        LOG(LOG_LVL_WARN, "[factory] weak signal %d dBm (< %d), normal mode\r\n",
            (int)s_scan_rssi, (int)SOCK_FACTORY_WIFI_RSSI_MIN);
        return false;
    }

    /* 3. 命中：启动产测任务；主流程停在产测驻留循环(不配网/不联网，复位才回正常模式)。 */
    LOG(LOG_LVL_WARN, "[factory] test wifi found (rssi %d), enter factory mode\r\n",
        (int)s_scan_rssi);
    s_task_started = true;
    s_mode_active  = true;
    if (OS_OK != OS_ThreadCreate(&s_task, "Factory", socket_factory_task_entry, NULL,
                                 OS_PRIORITY_BELOW_NORMAL, FACTORY_TASK_STACK)) {
        s_task_started = false;
        LOG(LOG_LVL_ERROR, "[factory] task create fail\r\n");
        return false;
    }
    return true;
}

/*===========================================================================*/
/* 产测 LED 驱动(优先于正常灯效)                                                */
/*===========================================================================*/
bool socket_factory_led_tick(uint32_t now_ms)
{
    if ((s_led_mode == 0u) || ((int32_t)(now_ms - s_led_until_ms) >= 0)) {
        if (s_led_mode != 0u) {
            s_led_mode = 0u;
            hal_led_force(false);   /* 交还前先灭，恢复正常指示接管 */
        }
        return false;
    }

    switch (s_led_mode) {
        case 1u:   /* 快闪(产测中) */
            if ((now_ms - s_led_last_toggle) >= FACTORY_LED_FAST_MS) {
                s_led_last_toggle = now_ms;
                s_led_on = !s_led_on;
                hal_led_force(s_led_on);
            }
            break;
        case 2u:   /* 常亮(成功) */
            hal_led_force(true);
            break;
        case 3u:   /* 常灭(失败) */
            hal_led_force(false);
            break;
        default:
            break;
    }
    return true;
}

/*===========================================================================*/
/* 产测任务                                                                   */
/*===========================================================================*/
static void socket_factory_task_entry(void *arg)
{
    int ret;

    (void)arg;

    LOG(LOG_LVL_WARN, "[factory] >>> enter, relay ALL-ON for standard load <<<\r\n");
    s_status = (uint8_t)SOCK_FACTORY_TESTING;
    store_set_u8(STORE_KEY_MFSTAT, s_status);

    s_led_on = false;
    s_led_last_toggle = (uint32_t)OS_GetTicks() * (uint32_t)portTICK_PERIOD_MS;
    s_led_until_ms    = s_led_last_toggle + FACTORY_SETTLE_MS + 15000u;  /* 覆盖整个采样期 */
    s_led_mode = 1u;   /* 快闪=产测中 */

    /* 1. 全通道 ON：接通标准负载(校准台 220V/0.392A/86.4W)。 */
    socket_channel_set_switch(true, SOCK_SRC_LOCAL);
    OS_MsDelay(FACTORY_SETTLE_MS);

    /* 2. 计量校准(阻塞 ~7s；系数由驱动写入 KV=STORE_KEY_METERCAL)。 */
    ret = hal_meter_calibrate(SOCK_METER_CAL_VOLTAGE,
                              SOCK_METER_CAL_CURRENT,
                              SOCK_METER_CAL_POWER);

    /* 3. 结果：状态写 KV + 灯效(成功常亮 3s / 失败常灭 3s)。 */
    {
        uint32_t now = (uint32_t)OS_GetTicks() * (uint32_t)portTICK_PERIOD_MS;
        s_status = (ret == 0) ? (uint8_t)SOCK_FACTORY_SUCCESS : (uint8_t)SOCK_FACTORY_FAIL;
        store_set_u8(STORE_KEY_MFSTAT, s_status);
        s_led_on         = false;
        s_led_last_toggle = now;
        s_led_until_ms   = now + FACTORY_LED_RESULT_MS;
        s_led_mode = (ret == 0) ? 2u : 3u;
    }

    /* 4. 全通道 OFF。 */
    socket_channel_set_switch(false, SOCK_SRC_LOCAL);

    if (ret == 0) {
        LOG(LOG_LVL_WARN, "[factory] <<< PASS (cal saved), relay ALL-OFF <<<\r\n");
    } else {
        LOG(LOG_LVL_ERROR, "[factory] <<< FAIL (ret=%d), relay ALL-OFF <<<\r\n", ret);
    }

    /* 灯效到时由 socket_factory_led_tick 自动交还正常指示。 */
    s_task_started = false;   /* 允许重新触发(重测) */
}

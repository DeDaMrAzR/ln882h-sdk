#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "utils/power_mgmt/ln_pm.h"
#include "wifi.h"
#include "wifi_port.h"
#include "hal/hal_adc.h"
#include "drv_adc_measure.h"
#include "ln_nvds.h"
#include "ln882h.h"

#include <stdio.h>
#include <string.h>

#include "utils/system_parameter.h"
#include "usr_app.h"
#include "app_core.h"
#include "app_config.h"
#include "app_wifi.h"

static OS_Thread_t g_usr_app_thread;
#define USR_APP_TASK_STACK_SIZE    (8 * 256)

#define WIFI_TEMP_CALIBRATE        (1)
#if WIFI_TEMP_CALIBRATE
static OS_Thread_t g_temp_cal_thread;
#define TEMP_APP_TASK_STACK_SIZE   (4 * 256)
#endif

static void usr_app_task_entry(void *params)
{
    (void)params;

    if (APP_ERR_NONE != app_core_init()) {
        LOG(LOG_LVL_ERROR, "[APP] app_core_init failed\r\n");
        return;
    }
    app_core_task_entry(NULL);   /* never returns */
}

#if WIFI_TEMP_CALIBRATE
static void temp_cal_app_task_entry(void *params)
{
    int8_t   cap_comp = 0;
    uint16_t adc_val  = 0;
    int16_t  curr_adc = 0;
    uint8_t  cnt      = 0;

    (void)params;

    if (NVDS_ERR_OK == ln_nvds_get_xtal_comp_val((uint8_t *)&cap_comp)) {
        if ((uint8_t)cap_comp == 0xFF) {
            cap_comp = 0;
        }
    }

    drv_adc_init();
    wifi_temp_cal_init(drv_adc_read(ADC_CH0), cap_comp);

    while (1) {
        OS_MsDelay(1000);
        adc_val = drv_adc_read(ADC_CH0);
        wifi_do_temp_cal_period(adc_val);
        curr_adc = (int16_t)(adc_val & 0xFFF);
        cnt++;
        if ((cnt % 60) == 0) {
            LOG(LOG_LVL_INFO, "adc raw: %4d, temp_IC: %4d, heap free: %ld\r\n",
                curr_adc, (int16_t)(25 + (curr_adc - 770) / 2.54f),
                OS_GetFreeHeapSize());
        }
    }
}
#endif

/* ------------------------------------------------------------------------- *
 * SDK AT compatibility bridge.
 * components/ln_at_cmd/wifi/ln_at_cmd_wifi.c declares these symbols extern
 * and calls them from AT+CWMODE / AT+CWJAP / AT+CWSAP. The stock usr_app.c
 * (wifi_mcu_basic_example) defined them; this project uses app_core/app_wifi
 * instead, so provide a thin adapter rather than importing the whole
 * APSTA supervisor.
 * ------------------------------------------------------------------------- */
int usr_app_wifi_mode_bringup(wifi_mode_t mode)
{
    /* AT+CWMODE has already called wifi_stop() and put both netifs down. */
    /* Pure AP origin (no-cred boot portal): the FW is still running the */
    /* pure-AP image - stop it before the new mode's bring-up.           */
    if (WIFI_MODE_AP == wifi_current_mode_get()) {
        wifi_stop();
    }
    app_wifi_reset_runtime_state();

    if (WIFI_MODE_STATION == mode) {
        /* fw56: real STA-only bring-up. Until now only APSTA was wired
         * here, so AT+CWMODE=1 re-brought APSTA up and still returned -1
         * (bench 15:14/15:19: "ERROR"). Mirrors the reference bring-up
         * (wifi_mcu_basic_example): KV MAC + powersave, wifi_sta_start,
         * idle - AT+CWJAP (which rebuilds the STA role itself in
         * non-APSTA modes) owns the connect. */
        uint8_t sta_mac[6] = {0};
        sta_ps_mode_t ps_mode = WIFI_NO_POWERSAVE;

        if (SYSPARAM_ERR_NONE != sysparam_sta_mac_get(sta_mac)) {
            LOG(LOG_LVL_ERROR, "[APP] CWMODE=1: no STA MAC in KV\r\n");
            return -1;
        }
        (void)sysparam_sta_powersave_get(&ps_mode);
        if (WIFI_ERR_NONE != wifi_sta_start(sta_mac, ps_mode)) {
            LOG(LOG_LVL_ERROR, "[APP] CWMODE=1: wifi_sta_start failed\r\n");
            return -1;
        }
        LOG(LOG_LVL_INFO, "[APP] STA-only mode up (CWJAP owns the join)\r\n");
        return 0;
    }

    if (WIFI_MODE_AP == mode) {
        /* fw56: pure-AP mode - the open portal BSS only (same path the
         * no-cred boot uses). */
        if (APP_ERR_NONE != app_wifi_start_ap_only()) {
            LOG(LOG_LVL_ERROR, "[APP] CWMODE=2: AP-only bring-up failed\r\n");
            return -1;
        }
        return 0;
    }

    if (APP_ERR_NONE != app_wifi_start_apsta() ||
        APP_ERR_NONE != app_wifi_start_softap()) {
        LOG(LOG_LVL_ERROR, "[APP] APSTA re-bringup failed\r\n");
        return -1;
    }
    return 0;
}

void usr_app_apsta_sta_cfg_refresh(void)
{
    wifi_sta_connect_t conn = {0};
    app_wifi_cred_t cred = {0};
    char ssid[SSID_MAX_LEN]      = {0};
    char pwd[PASSWORD_MAX_LEN]   = {0};
    uint8_t bssid[BSSID_LEN]     = {0};

    /* AT+CWJAP already issued wifi_sta_connect_v2() itself, so do NOT start
     * a second join here. Only mirror its freshly stored sysparam credentials
     * into our KV and core context so later reconnects use them. */
    conn.ssid  = ssid;
    conn.pwd   = pwd;
    conn.bssid = bssid;
    if (SYSPARAM_ERR_NONE != sysparam_sta_conn_cfg_get(&conn) || ssid[0] == '\0') {
        return;
    }
    snprintf(cred.ssid, sizeof(cred.ssid), "%s", ssid);
    snprintf(cred.pwd,  sizeof(cred.pwd),  "%s", pwd);
    (void)app_config_set_cred(&cred);
    (void)app_core_set_cred(&cred);
}

void creat_usr_app_task(void)
{
    ln_pm_sleep_mode_set(ACTIVE);
    ln_pm_always_clk_disable_select(CLK_G_AES);

    if (OS_OK != OS_ThreadCreate(&g_usr_app_thread, "WifiUsrAPP",
                                 usr_app_task_entry, NULL,
                                 OS_PRIORITY_BELOW_NORMAL,
                                 USR_APP_TASK_STACK_SIZE)) {
        LN_ASSERT(1);
    }

#if WIFI_TEMP_CALIBRATE
    if (OS_OK != OS_ThreadCreate(&g_temp_cal_thread, "TempAPP",
                                 temp_cal_app_task_entry, NULL,
                                 OS_PRIORITY_BELOW_NORMAL,
                                 TEMP_APP_TASK_STACK_SIZE)) {
        LN_ASSERT(1);
    }
#endif

    LOG(LOG_LVL_INFO, "LN882H SDK Ver: %s [build time:%s][0x%08x]\r\n",
        LN882H_SDK_VERSION_STRING, LN882H_SDK_BUILD_DATE_TIME,
        LN882H_SDK_VERSION);
}

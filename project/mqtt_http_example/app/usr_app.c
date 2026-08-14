#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "utils/system_parameter.h"
#include "utils/ln_psk_calc.h"
#include "utils/power_mgmt/ln_pm.h"
#include "utils/sysparam_factory_setting.h"
#include "wifi.h"
#include "wifi_port.h"
#include "netif/ethernetif.h"
#include "wifi_manager.h"
#include "lwip/tcpip.h"
#include "drv_adc_measure.h"
#include "hal/hal_adc.h"
#include "ln_nvds.h"
#include "ln_wifi_err.h"
#include "ln_misc.h"
#include "ln882h.h"
#include "hal/hal_flash.h"

#include "usr_app.h"
#include "usr_ble_app.h"

static OS_Thread_t g_usr_app_thread;
#define USR_APP_TASK_STACK_SIZE   8*256 //Byte
#define WIFI_TEMP_CALIBRATE             1//1


#if WIFI_TEMP_CALIBRATE
static OS_Thread_t g_temp_cal_thread;
#define TEMP_APP_TASK_STACK_SIZE   4*256 //Byte
#endif

/* declaration */
static void wifi_init_sta(void);
static void usr_app_task_entry(void *params);
static void temp_cal_app_task_entry(void *params);

static uint8_t mac_addr[6]   = {0x00, 0x50, 0xC2, 0x5E, 0xAA, 0xDA};
static uint8_t psk_value[40] = {0x0};

wifi_sta_connect_t connect = {
    .ssid    = "yl123",
    .pwd     = "ln123456",
    .bssid   = NULL,
    .psk_value = NULL,
};

wifi_scan_cfg_t scan_cfg = {
        .channel   = 0,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time = 20,
};

static uint32_t djb_hash_hexdata(const char *input, uint32_t len)
{
    uint32_t hash = 5381;
    int c = *input;

    for (uint32_t i = 0; i < len; i++)
    {
        hash = ((hash << 5) + hash) + c; /* hash * 33 + c */
        input++;
        c = *input;
    }
    return hash;
}

static void chip_uuid_generate_mac(uint8_t mac[6])
{
    uint8_t chip_uid[16] = {0};
    uint32_t hash = 0;
    hal_flash_read_unique_id(chip_uid);
    hash = djb_hash_hexdata((const char *)chip_uid, sizeof(chip_uid));
    mac[0] = 0x00;
    mac[1] = 0x50;
    mac[2] = (uint8_t)((hash) & 0xFF);
    mac[3] = (uint8_t)((hash >> 8) & 0xFF);
    mac[4] = (uint8_t)((hash >> 16) & 0xFF);
    mac[5] = (uint8_t)((hash >> 24) & 0xFF);
}

static void wifi_scan_complete_cb(void * arg)
{
    LN_UNUSED(arg);

    ln_list_t *list;
    uint8_t node_count = 0;
    ap_info_node_t *pnode;

    wifi_manager_ap_list_update_enable(LN_FALSE);

    // 1.get ap info list.
    wifi_manager_get_ap_list(&list, &node_count);

    // 2.print all ap info in the list.
    LN_LIST_FOR_EACH_ENTRY(pnode, ap_info_node_t, list,list)
    {
        uint8_t * mac = (uint8_t*)pnode->info.bssid;
        ap_info_t *ap_info = &pnode->info;

        LOG(LOG_LVL_INFO, "\tCH=%2d,RSSI= %3d,", ap_info->channel, ap_info->rssi);
        LOG(LOG_LVL_INFO, "BSSID:[%02X:%02X:%02X:%02X:%02X:%02X],SSID:\"%s\"\r\n", \
                           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], ap_info->ssid);
    }

    wifi_manager_ap_list_update_enable(LN_TRUE);
}

static void wifi_init_sta(void)
{
    //1. generate mac
    //ln_generate_random_mac(mac_addr);
    chip_uuid_generate_mac(mac_addr);
    sysparam_sta_mac_update((const uint8_t *)mac_addr);

    //2. net device(lwip)
    netdev_set_mac_addr(NETIF_IDX_STA, mac_addr);
    netdev_set_active(NETIF_IDX_STA);
    sysparam_sta_mac_update((const uint8_t *)mac_addr);

    //3. wifi start
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_SCAN_COMPLETE, &wifi_scan_complete_cb);

    if(WIFI_ERR_NONE != wifi_sta_start(mac_addr, WIFI_NO_POWERSAVE)){
        LOG(LOG_LVL_ERROR, "[%s]wifi sta start filed!!!\r\n", __func__);
    }

    connect.psk_value = NULL;
    if (strlen(connect.pwd) != 0) {
        if (0 == ln_psk_calc(connect.ssid, connect.pwd, psk_value, sizeof (psk_value))) {
            connect.psk_value = psk_value;
            hexdump(LOG_LVL_INFO, "psk value ", psk_value, sizeof(psk_value));
        }
    }

    //4. wifi sta connect
    wifi_sta_connect(&connect, &scan_cfg);
}

#include "onenet.h"
#include "onenet_token.h"
#include "usr_onenet_tm_user.h"
#include "socket_channel.h"
#include "socket_meter.h"
#include "socket_timer.h"
#include "socket_clock.h"
#include "socket_param.h"

/* ===== OneNET 设备凭据(请填入真实值后烧录) ===== */
#ifndef ONENET_PRODUCT_ID
#define ONENET_PRODUCT_ID   "18UjOqwFl6"
#endif
#ifndef ONENET_DEVICE_NAME
#define ONENET_DEVICE_NAME  "SmartPlug001"
#endif
#ifndef ONENET_ACCESS_KEY
#define ONENET_ACCESS_KEY   "/aujU92hBY21AUFhR98HI5VnC6HPOTUjsXc/t7cFp0c="   /* 产品/设备 AccessKey(Base64 字符串) */
#endif
#ifndef ONENET_EXPIRE_TIME
#define ONENET_EXPIRE_TIME  1924833600u  /* 2030-12 左右，与 SDK 示例一致 */
#endif

/* 主循环周期(毫秒)：本地 UI(按键/LED) 需 ~50ms 粒度；计量/定时内部按时间门控 */
#define SOCK_APP_TICK_MS   50

static void usr_app_task_entry(void *params)
{
    bool last_mqtt = false;
    uint32_t now_ms;

    LN_UNUSED(params);

    /* 1. 设备状态/持久化/HAL 初始化(在上电即恢复继电器位置) */
    socket_channel_init();
    socket_meter_init();
    socket_timer_init();

    /* 2. WiFi 联网 */
    wifi_manager_init();
    wifi_init_sta();
    while (!netdev_got_ip()) {
        OS_MsDelay(1000);
    }

    /* 3. NTP 墙钟(后台任务，供循环/随机定时) */
    socket_clock_init();

    /* 4. OneNET MQTTS 接入(下行 property/set/get 由 usr_onenet_tm_user 表 -> socket_dev) */
    onenet_devinfo_t dev_info = {
        .product_id  = ONENET_PRODUCT_ID,
        .device_name = ONENET_DEVICE_NAME,
        .access_key  = ONENET_ACCESS_KEY,
        .expire_time = ONENET_EXPIRE_TIME,
        .sig_method  = ONENET_SIG_SHA256,
    };

    if ((ONENET_PRODUCT_ID[0] == '\0') || (ONENET_DEVICE_NAME[0] == '\0') || (ONENET_ACCESS_KEY[0] == '\0')) {
        LOG(LOG_LVL_ERROR, "[onenet] 请先在 usr_app.c 填入 ONENET_PRODUCT_ID/DEVICE_NAME/ACCESS_KEY!\r\n");
    }
    onenet_start(&dev_info);

    /* 5. 主循环：计量采样 + 定时引擎 + MQTT 连接状态同步 */
    while (1)
    {
        now_ms = (uint32_t)OS_GetTicks() * (uint32_t)portTICK_PERIOD_MS;

        param_tick(now_ms);             /* 冲刷到期的防抖参数写(继电器等) */
        socket_channel_ui_tick(now_ms);  /* 按键 + 指示灯(~50ms) */
        socket_meter_tick(now_ms);       /* 计量/电量/上报(内部按 5s/60s 门控) */
        socket_timer_tick(now_ms);       /* 倒计时/循环/随机(内部按分钟门控) */

        bool mqtt = (onenet_is_connected() != 0);
        if (mqtt != last_mqtt) {
            last_mqtt = mqtt;
            socket_channel_set_mqtt_connected(mqtt);
        }

        OS_MsDelay(SOCK_APP_TICK_MS);
    }
}

static void temp_cal_app_task_entry(void *params)
{
    LN_UNUSED(params);

    int8_t cap_comp = 0;
    uint16_t adc_val = 0;
    int16_t curr_adc = 0;
    uint8_t cnt = 0;

    if (NVDS_ERR_OK == ln_nvds_get_xtal_comp_val((uint8_t *)&cap_comp)) {
        if ((uint8_t)cap_comp == 0xFF) {
            cap_comp = 0;
        }
    }

    drv_adc_init();

    wifi_temp_cal_init(drv_adc_read(ADC_CH0), cap_comp);

    while (1)
    {
        OS_MsDelay(1000);

        adc_val = drv_adc_read(ADC_CH0);
        wifi_do_temp_cal_period(adc_val);

        curr_adc = (adc_val & 0xFFF);

        cnt++;
        if ((cnt % 60) == 0) {
            LOG(LOG_LVL_INFO, "adc raw: %4d, temp_IC: %4d\r\n", curr_adc, (int16_t)(25 + (curr_adc - 770) / 2.54f));
            LOG(LOG_LVL_INFO, "Total:%d; Free:%ld;\r\n",  OS_HeapSizeGet(), OS_GetFreeHeapSize());
        }
    }
}

void creat_usr_app_task(void)
{
    ln_pm_sleep_mode_set(ACTIVE);
    ln_pm_always_clk_disable_select(CLK_G_AES);

    if(OS_OK != OS_ThreadCreate(&g_usr_app_thread, "WifiUsrAPP", usr_app_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, USR_APP_TASK_STACK_SIZE)) {
        LN_ASSERT(1);
    }

    ble_creat_usr_app_task();

#if  WIFI_TEMP_CALIBRATE
    if(OS_OK != OS_ThreadCreate(&g_temp_cal_thread, "TempAPP", temp_cal_app_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, TEMP_APP_TASK_STACK_SIZE)) {
        LN_ASSERT(1);
    }
#endif

    /* print sdk version */
    {
        LOG(LOG_LVL_INFO, "LN882H SDK Ver: %s [build time:%s][0x%08x]\r\n", LN882H_SDK_VERSION_STRING, LN882H_SDK_BUILD_DATE_TIME, LN882H_SDK_VERSION);
    }
}

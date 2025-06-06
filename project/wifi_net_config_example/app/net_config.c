#include "net_config.h"
#include "utils/reboot_trace/reboot_trace.h"
#include "utils/system_parameter.h"
#include "utils/sysparam_factory_setting.h"
#include "utils/ln_psk_calc.h"
#include "utils/debug/log.h"

#include "hal/hal_gpio.h"
#include "osal/osal.h"
#include "wifi.h"
#include "cJSON.h"
//#include "smartbot/smartbot.h"
//#include "audio/audio_buffer.h"
#include "usr_ble_app.h"
#include "wifi_manager.h"
#include "ln_ble_connection_manager.h"
#include "ln_ble_advertising.h"
#include "ln_at.h"

#define WIFI_AP_CONFIG_ENABLE             (1)
#define NETCFG_KEY_LONG_PRESS_MS          (5000)
#define NETCFG_KEY_PRESS_CHECK_MS         (100)

enum netcfg_msg_type {
    NETCFG_ID_WAIT_NET_CONFIG = 0,
    NETCFG_ID_GOT_NET_INFO,
    NETCFG_ID_WIFI_CONNECTED,
    NETCFG_ID_DEV_ACTIVATED,
    NETCFG_ID_NO_ACTIVATED,
    NETCFG_ID_SUCCESSFUL,
};

typedef enum 
{
    NETCFG_WAIT_NET_CONFIG  = 0, //未配网状态
    NETCFG_GOT_NET_INFO     = 1, //获取到ssid/pwd
    NETCFG_WIFI_CONNECTED   = 2, //连接路由器 got_ip
    NETCFG_DEV_ACTIVATED    = 3, 
    NETCFG_DEV_NO_ACTIVATED = 4,
    NETCFG_SUCCESSFUL       = 5, //配网成功（连接云端成功）
}net_cfg_state_code_t;

static OS_Timer_t g_net_config_timer;

static char g_sta_ssid[SSID_MAX_LEN]    = {0};
static char g_sta_pwd[PASSWORD_MAX_LEN] = {0};
static uint8_t psk_value[40] = {0x0};
static uint8_t g_sta_bssid[BSSID_LEN] = {0};
uint8_t netcfg_mode = 0;

wifi_sta_connect_t g_connect = {
#if WIFI_AP_CONFIG_ENABLE
    .ssid    = g_sta_ssid,
    .pwd     = g_sta_pwd,
#else
//    .ssid    = "TP-LINK_2F08",
    .ssid    = "TP-LINK_C0DE",
    .pwd     = "12345678",
#endif
    .bssid   = g_sta_bssid,
    .psk_value = NULL,
};

typedef struct {
    uint16_t  id;
    uint16_t  len;
    void     *msg;
} ncfg_msg_t;
#define NETCFG_MSG_QUEUE_SIZE    (24)
static OS_Queue_t _msg_queue;

static void netdev_get_ip_callback(struct netif *nif);

void _msg_queue_send(uint16_t id, uint16_t length, void *msg) {
    ncfg_msg_t _msg;
    _msg.id = id;
    _msg.len = length;
    _msg.msg = msg;
    if (_msg_queue.handle != NULL) {
        OS_QueueSend(&_msg_queue, &_msg, OS_WAIT_FOREVER);
    }
}

void wifi_sta_connect_route(void)
{
    wifi_sta_connect_t *conn = &g_connect;
    wifi_scan_cfg_t scan_cfg = {
        .channel   = 0,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time = 20,
    };
    
    conn->psk_value = NULL;
    if (strlen(conn->pwd) != 0) {
        if (0 == ln_psk_calc(conn->ssid, conn->pwd, psk_value, sizeof (psk_value))) {
            conn->psk_value = psk_value;
            hexdump(LOG_LVL_INFO, "psk value ", psk_value, sizeof(psk_value));
        }
    }
    netdev_get_ip_cb_set(netdev_get_ip_callback);

    wifi_sta_connect_v2(conn, &scan_cfg, 60);
}

bool is_net_config_ok(wifi_sta_connect_t *conn_cfg)
{
    int ret = sysparam_sta_conn_cfg_get(conn_cfg);
    if (ret != SYSPARAM_ERR_NONE) {
        LOG(LOG_LVL_ERROR, "[%s:%d]sysparam_sta_conn_cfg_get failed!\r\n", __func__, __LINE__);
        return false;
    }
    if (0 == strlen(conn_cfg->ssid)) {
        LOG(LOG_LVL_INFO, "[%s:%d]ssid is null !\r\n", __func__, __LINE__);
        return false;
    }

    return true;
}

static void usr_net_config_button_init(void)
{
    gpio_init_t_def gpio_init = {
        .pin = GPIO_PIN_9,
    };
    hal_gpio_init(GPIOA_BASE, &gpio_init);
}

static void usr_net_config_button_check(void *parameter)
{
    (void)(parameter);
    static int net_config_gpio_sta = 0;
    if (hal_gpio_pin_read(GPIOA_BASE, GPIO_PIN_9) == 0)
    {
        // LOG(LOG_LVL_INFO, "[user] net config pin pressed %d times\r\n", net_config_gpio_sta);
        net_config_gpio_sta++;
        if (net_config_gpio_sta >= (NETCFG_KEY_LONG_PRESS_MS / NETCFG_KEY_PRESS_CHECK_MS)) {
            sysparam_sta_conn_cfg_factory_reset();
            LOG(LOG_LVL_INFO, "[user] net config start, system reboot...\r\n");
            ln_chip_reboot();
            while(1);
        }
    }
    else
    {
        if (net_config_gpio_sta >= 2 && net_config_gpio_sta <= 10) {
            //smartbot_external_wakeup();
        }
        net_config_gpio_sta = 0;
    }
}

static void ble_send_wifi_ap_list(void)
{
    ln_list_t *list;
    uint8_t node_count = 0;
    ap_info_node_t *pnode;
    char json_str_buf[88] = {0};
    #define AP_STR "{\"rssi\":%d,\"mac\":\"%02X%02X%02X%02X%02X%02X\",\"ssid\":\"%s\"}\r\n"
    int8_t ap_max = 30;

    #define SEND_WIFI_LIST_TIME_MIN  3000
    static uint32_t last_tick = 0;
    if ((OS_GetTicks() - last_tick) < SEND_WIFI_LIST_TIME_MIN) {
        last_tick = OS_GetTicks();
        return;
    }
    last_tick = OS_GetTicks();    

    wifi_manager_ap_list_update_enable(LN_FALSE);
    // 1.get ap info list.
    wifi_manager_get_ap_list(&list, &node_count);
    // 2.print all ap info in the list.
    LN_LIST_FOR_EACH_ENTRY(pnode, ap_info_node_t, list,list)
    {
        uint8_t * m = (uint8_t*)pnode->info.bssid;
        ap_info_t *ap_info = &pnode->info;

        if ((strlen(ap_info->ssid) > 0) && (ap_max--)) {
            snprintf(json_str_buf, sizeof(json_str_buf), AP_STR, ap_info->rssi, m[0],m[1],m[2],m[3],m[4],m[5], ap_info->ssid);
            ble_trans_svr_notify_send(json_str_buf, strlen(json_str_buf));
            LOG(LOG_LVL_INFO, "\t%s", (char *)json_str_buf);
        }
    }
    LOG(LOG_LVL_INFO, "=====================>\r\n");
    wifi_manager_ap_list_update_enable(LN_TRUE);
}

void netconfig_info_parser(char *data, uint16_t data_len)
{
    //{"ForceGetSSID":"true"}
    //{"ssid":"tplink","password":"12345678"}
    cJSON *root = cJSON_Parse((char*)data);
    if (root != NULL) {
        cJSON *ssid = cJSON_GetObjectItem(root, "ssid");
        cJSON *password = cJSON_GetObjectItem(root, "password");
        cJSON *force_get_ssid = cJSON_GetObjectItem(root, "ForceGetSSID");

        if (ssid && cJSON_IsString(ssid) && password && cJSON_IsString(password)) {
            LOG(LOG_LVL_INFO, "ssid:%s\r\n",ssid->valuestring);
            LOG(LOG_LVL_INFO, "password:%s\r\n",password->valuestring);
            strcpy(g_connect.ssid, ssid->valuestring);
            strcpy(g_connect.pwd, password->valuestring);
            _msg_queue_send(NETCFG_ID_GOT_NET_INFO, 0, NULL);
        }

        if (force_get_ssid && cJSON_IsString(force_get_ssid)) {
            _msg_queue_send(NETCFG_ID_WAIT_NET_CONFIG, 0, NULL);
        }
    }
}

static void ble_send_netcfg_state(int netcfg_state)
{
    char json_str_buf[60] = {0};
    snprintf(json_str_buf, sizeof(json_str_buf), "{\"sta_code\":\"%d\"}\r\n", netcfg_state);
    ble_trans_svr_notify_send(json_str_buf, strlen(json_str_buf));
    LOG(LOG_LVL_INFO, "\t%s", (char *)json_str_buf);
}

static void ble_send_activation_code(char *act_code)
{
    char json_str_buf[60] = {0}; 
    snprintf(json_str_buf, sizeof(json_str_buf), "{\"act_code\":\"%s\"}\r\n", act_code);
    ble_trans_svr_notify_send(json_str_buf, strlen(json_str_buf));
    LOG(LOG_LVL_INFO, "\t%s", (char *)json_str_buf);
}

void wifi_connected_callback(void * arg) {
}

void wifi_disconnected_callback(void * arg) {
}

static void netdev_get_ip_callback(struct netif *nif) {
    _msg_queue_send(NETCFG_ID_WIFI_CONNECTED, 0, NULL);
}

//TODO:
// _msg_queue_send(NETCFG_ID_DEV_ACTIVATED, 0, NULL);
// _msg_queue_send(NETCFG_ID_NO_ACTIVATED, 0, NULL);



void netcfg_app_task_entry(void *params)
{
    ncfg_msg_t _msg;
    while (1)
    {
        if(OS_OK == OS_QueueReceive(&_msg_queue, (void *)&_msg, OS_WAIT_FOREVER))
        {
            LOG(LOG_LVL_INFO, "netcfg_app_task_entry msg id %d\r\n", _msg.id);
            switch(_msg.id)
            {
                case NETCFG_ID_WAIT_NET_CONFIG:
                    ble_send_wifi_ap_list();
                    break;
                case NETCFG_ID_GOT_NET_INFO:
                    ble_send_netcfg_state(NETCFG_GOT_NET_INFO);
                    wifi_sta_connect_route();
                    break;
                case NETCFG_ID_WIFI_CONNECTED:
                    sysparam_sta_conn_cfg_update((const wifi_sta_connect_t *)&g_connect);
                    ble_send_netcfg_state(NETCFG_WIFI_CONNECTED);
                    _msg_queue_send(NETCFG_ID_SUCCESSFUL, 0, NULL);
                    break;
                case NETCFG_ID_DEV_ACTIVATED:
                    ble_send_netcfg_state(NETCFG_DEV_ACTIVATED);
                    break;
                case NETCFG_ID_NO_ACTIVATED:
                    ble_send_netcfg_state(NETCFG_DEV_NO_ACTIVATED);
                    ble_send_activation_code("123456");
                    break;
                case NETCFG_ID_SUCCESSFUL:
                    ble_send_netcfg_state(NETCFG_DEV_ACTIVATED); // TODO: remove
                    ble_send_netcfg_state(NETCFG_SUCCESSFUL);
                    netcfg_mode = 0;
                    break;
                
                default:
                    break;
            }
        }
    }
}

void netconfig_task_creat(void)
{
    static OS_Thread_t g_netcfg_app_thread;
    #define _TASK_STACK_SIZE    (2*1024)

    OS_QueueCreate(&_msg_queue, NETCFG_MSG_QUEUE_SIZE, sizeof(ncfg_msg_t));
    OS_ThreadCreate(&g_netcfg_app_thread, "netcfg", netcfg_app_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, _TASK_STACK_SIZE);
}

void key_service_init(void)
{
    usr_net_config_button_init();
    OS_TimerCreate(&g_net_config_timer, OS_TIMER_PERIODIC, (OS_TimerCallback_t)usr_net_config_button_check, NULL, NETCFG_KEY_PRESS_CHECK_MS);
    OS_TimerStart(&g_net_config_timer);
}

void netconfig_manager(void)
{
#if 1
    ble_app_task_creat();   //BLE task
    netconfig_task_creat(); //net config task
#else

    if (is_net_config_ok(&g_connect)) {
        wifi_sta_connect_route();
    } else {
        netcfg_mode = 1;
        //smartbot_audio_play_local(SBOT_AUDIO_RES_NETCFG);
        ble_app_task_creat();   //BLE task
        netconfig_task_creat(); //net config task
    }

    key_service_init();
#endif
}
#if 0
void netconfig_send_successful(void)
{
    if (netcfg_mode) {
        _msg_queue_send(NETCFG_ID_SUCCESSFUL, 0, NULL);
    }
}
#endif

static ln_at_err_t ln_at_exec_ble_pair_start(const char *name) 
{
    if(0 == netcfg_mode)
    {
        netcfg_mode = 1;
        ln_ble_adv_start();
        ln_at_printf(LN_AT_RET_OK_STR);
        return LN_AT_ERR_NONE;
    }
    else
    {
        ln_at_printf(LN_AT_RET_ERR_STR);
        return LN_AT_ERR_COMMON;
    }
}

static ln_at_err_t ln_at_exec_ble_pair_stop(const char *name)
{
    if(1 == netcfg_mode)
    {
        netcfg_mode = 0;
        ln_ble_disc_req(0);
        ln_ble_adv_stop();
        ln_at_printf(LN_AT_RET_OK_STR);
        return LN_AT_ERR_NONE;
    }
    else
    {
        ln_at_printf(LN_AT_RET_ERR_STR);
        return LN_AT_ERR_COMMON;
    }
}


LN_AT_CMD_REG(BLEPAIRSTART, NULL, NULL, NULL, ln_at_exec_ble_pair_start);

LN_AT_CMD_REG(BLEPAIRSTOP, NULL, NULL, NULL, ln_at_exec_ble_pair_stop);


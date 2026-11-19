#include "utils/debug/log.h"
#include "utils/ln_psk_calc.h"

#include "ln_at.h"
#include "ln_kv_api.h"
#include "ln882h.h"
#include <lwip/sockets.h>
#include "lwip/inet.h"
#include "utils/system_parameter.h"

#include "wifi_port.h"
#include "wifi_manager.h"
#include "ln_drv_bl0937.h"

#include "colink_factory_test.h"
#include "colink_light_control.h"
#include "colink_define.h"
#include "colink_wifi_driver_port.h"
#include "colink_plug_control.h"
#include "colink_user_config.h"


#define DEFAULT_SCAN_TIMES       (3)
#define SCAN_TIMEOUT             (1500)

static char g_fac_tst_ssid[] = "8DB0839D";
static char g_fac_tst_pwd[] = "094FAFE8";
//static OS_Timer_t g_colink_mdev_timer;
//static struct mdev_config_t g_mdev_cfg = {0};


static gpio_config_t waterlamp_pio_cfg_arr[20] = {0};

static void  colink_factory_test_scan_complete_cb(void * arg);
static void colink_factory_test_connect_failed_cb(void * arg);
static int colink_factory_check_enter(void);
static int colink_factory_test_init(void);
static int colink_factory_test_deinit(void);
static int colink_factory_waterlamp_init(void);
static int colink_factory_waterlamp_deinit(void);
static int8_t colink_factory_test_get_rssi(char *ssid);

static int colink_mdev_test_check(void);
static int colink_mdev_bl0937_verify(void);


static COLINK_FACTORY_TEST_DRIVER_ADAPTER s_colinkfactoryTestAdapter = {
    .init = colink_factory_test_init,
    .deinit = colink_factory_test_deinit,
    .waterlamp_init = colink_factory_waterlamp_init,
    .waterlamp_deinit = colink_factory_waterlamp_deinit,
    .check_factory_enter = colink_factory_check_enter,
    .check_mdev_enter = colink_mdev_test_check,

    .ssid = g_fac_tst_ssid,
    .pwd = g_fac_tst_pwd,
    .rssi_thd = -60,
    .get_id_info = 0,
    .enable = 0,
    .bl0937_verify = 0,
    .waterlamp_enable = 0,
    .normal_mode = 0,
};


COLINK_FACTORY_TEST_DRIVER_ADAPTER* get_colink_factory_test_handle(void)
{
    return &s_colinkfactoryTestAdapter;
}

static void  colink_factory_test_scan_complete_cb(void * arg)
{
    LN_UNUSED(arg);
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();

    if (p_fact->scan_sem) {
        ln_at_sem_release(p_fact->scan_sem);
    }
}

static void colink_factory_test_connect_failed_cb(void * arg)
{
    wifi_sta_connect_failed_reason_t reason = *(wifi_sta_connect_failed_reason_t*)arg;
    LOG(LOG_LVL_INFO, "############ wifi_connect_failed!, reason = %d, please retry. ############\r\n", reason);
}

static int colink_factory_test_wifi_conn(char *ssid_p, char *pwd_p)
{
    //wifi_mode_t mode;
    sta_ps_mode_t ps_mode;
    wifi_scan_cfg_t scan_cfg = {0, WIFI_SCAN_TYPE_ACTIVE, 20};
    wifi_sta_connect_t conn = {0};
    uint8_t psk_value[40] = {0x0};
    uint8_t mac_addr[MAC_ADDRESS_LEN] = {0};
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();

    LOG(LOG_LVL_INFO, "AT CWJAP:[ssid:%s; pwd:%s]\r\n", ssid_p, pwd_p);

    conn.ssid = ssid_p;
    conn.pwd = pwd_p;
    conn.bssid = NULL;
    conn.psk_value = NULL;

    if (SYSPARAM_ERR_NONE != sysparam_sta_scan_cfg_get(&scan_cfg))
    {
        goto __exit;
    }
    if (SYSPARAM_ERR_NONE != sysparam_sta_mac_get(mac_addr))
    {
        goto __exit;
    }
    if (SYSPARAM_ERR_NONE != sysparam_sta_powersave_get(&ps_mode))
    {
        goto __exit;
    }

    if (strlen(conn.pwd) != 0) {
        if (0 == ln_psk_calc(conn.ssid, conn.pwd, psk_value, sizeof (psk_value))) {
            conn.psk_value = psk_value;
            hexdump(LOG_LVL_INFO, "psk value ", psk_value, sizeof(psk_value));
        }
        else
        {
            goto __exit;
        }
    }

    wifi_sta_disconnect();
    wifi_stop();
    netdev_set_state(NETIF_IDX_STA, NETDEV_DOWN);

    netdev_set_mac_addr(NETIF_IDX_STA, mac_addr);
    netdev_set_active(NETIF_IDX_STA);
    wifi_sta_start(mac_addr, WIFI_NO_POWERSAVE);
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_CONNECT_FAILED, &colink_factory_test_connect_failed_cb);

    if (wifi_sta_connect_v2(&conn, &scan_cfg, 30) != 0)
    {
        LOG(LOG_LVL_ERROR, "Join failed! ssid:%s, pwd:%s\r\n",
                conn.ssid, conn.pwd);
        goto __exit;
    }

__exit:
    return 0;
}

static void colink_factory_uart_en(bool en)
{
    if(!en) {
        //解除A2，A3对外的一切复用功能映射
        hal_gpio_pin_afio_en(GPIOA_BASE,GPIO_PIN_2,HAL_DISABLE);
        hal_gpio_pin_afio_en(GPIOA_BASE,GPIO_PIN_3,HAL_DISABLE);
    } else {
        //把串口UART1这个外设实体，复用映射到A2/A3（先选择，再使能）
        hal_gpio_pin_afio_select(GPIOA_BASE,GPIO_PIN_2,UART1_TX);
        hal_gpio_pin_afio_select(GPIOA_BASE,GPIO_PIN_3,UART1_RX);
        hal_gpio_pin_afio_en(GPIOA_BASE,GPIO_PIN_2,HAL_ENABLE);
        hal_gpio_pin_afio_en(GPIOA_BASE,GPIO_PIN_3,HAL_ENABLE);
    }
}
static int colink_factory_check_enter(void)
{
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();

#ifndef COLINK_DEVELOP_MODE
    int has_devid = ln_kv_has_key((const char *)DEVICE_COLINK_ID);
    int has_apikey = ln_kv_has_key((const char *)DEVICE_COLINK_APIKEY);
    int has_model = ln_kv_has_key((const char *)DEVICE_COLINK_MODEL);
    int has_uiid = ln_kv_has_key((const char *)DEVICE_COLINK_UIID);

    //没有licence 直接进入工厂模式
    if(!has_apikey || !has_devid || !has_model || !has_uiid) {
        p_fact->init();
        return 1;
    }
#endif

    //检查at指令进入工厂模式
    for(int i=0;i<3;i++) {
        ln_at_printf("factory?\r\n");
        OS_MsDelay(20);
        if(p_fact->enable)
            return 1;
    }
    OS_MsDelay(200);//wait mcu cmd
    if(p_fact->enable)
        return 1;

    for(int i=0;i<3;i++) {
        OS_MsDelay(20);
        if(!p_fact->enable)
            ln_at_printf("normal mode\r\n");
        else
            return 1;
    }

    OS_MsDelay(50);

    if(!p_fact->enable) {
        p_fact->normal_mode = 1;
        colink_factory_uart_en(0);
    }

    return 0;
}

static void factory_get_id_info(void)
{
    int has_devid = ln_kv_has_key((const char *)DEVICE_COLINK_ID);
    int has_apikey = ln_kv_has_key((const char *)DEVICE_COLINK_APIKEY);
    int has_chipid = ln_kv_has_key((const char *)DEVICE_COLINK_CHIPID);
    int has_model = ln_kv_has_key((const char *)DEVICE_COLINK_MODEL);
    int has_uiid = ln_kv_has_key((const char *)DEVICE_COLINK_UIID);
    COLINK_XCRYPT_DRIVER_ADAPTER *p_xcrypt = get_colink_xcrypt_handle();

    if(has_apikey && has_devid && has_model && has_uiid)
    {
        size_t r_len = 0;

        Log_i("factory store key\n");
        //read deviceId
        ln_kv_get((const char *)DEVICE_COLINK_ID, (void *)(p_xcrypt->colinkId), COLINK_ID_LEN, &r_len);
        Log_i("DeviceId: %s", p_xcrypt->colinkId);
        ln_kv_get((const char *)DEVICE_COLINK_APIKEY, (void *)(p_xcrypt->colinkApikey), COLINK_APIKEY_LEN, &r_len);
        Log_i("Apikey: %s", p_xcrypt->colinkApikey);

        ln_kv_get((const char *)DEVICE_COLINK_MODEL, (void *)(p_xcrypt->colinkModel), COLINK_MODEL_LEN, &r_len);
        ln_kv_get((const char *)DEVICE_COLINK_UIID, (void *)(&p_xcrypt->colinkUiid), sizeof(int), &r_len);

        if(has_chipid)
        {
            ln_kv_get((const char *)DEVICE_COLINK_CHIPID, (void *)(p_xcrypt->colinkChipid), COLINK_CHIPID_LEN, &r_len);
        }

        Log_i("colinkModel: %s", p_xcrypt->colinkModel);
        Log_i("colinkUiid: %d", p_xcrypt->colinkUiid);
        //Log_i("ChipID: %s", p_xcrypt->colinkChipid);
    }
}

static void colink_factory_test_task(void *params)
{
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();
    //char ip_str[16] = {0};
    //tcpip_ip_info_t  ip_info = {0};

    p_fact->ip_got = 0;

    p_fact->rssi = colink_factory_test_get_rssi(g_fac_tst_ssid);
    if(0x7f != p_fact->rssi)
        p_fact->ip_got = 1;
    else
        p_fact->ip_got = 0;
#if 0
    while(1)
    {
        colink_factory_test_wifi_conn(p_fact->ssid, p_fact->pwd);
        wifi_sta_get_rssi(&p_fact->rssi);
        LOG(LOG_LVL_INFO, "factory test wait ip...\r\n");
        for(int i=0;i<40;i++) {
            p_fact->ip_got = netdev_got_ip();
            if(p_fact->ip_got)
                break;
            OS_MsDelay(500);
        }
        if(p_fact->ip_got)
            break;
    }
    //ln_at_printf("ap connected\r\n");
    LOG(LOG_LVL_INFO, "connected test ap\r\n");
    netdev_get_ip_info(netdev_get_active(), &ip_info);
    memset(p_fact->ip_str, 0, 20);
    inet_ntop(AF_INET, &ip_info.ip, p_fact->ip_str, 20);
    wifi_sta_get_rssi(&p_fact->rssi);
    p_fact->conn_time_count = 0;
    wifi_sta_disconnect();
#endif
    while(1)
    {
        OS_Delay(1);
        //p_fact->ip_got = netdev_got_ip();
        if(p_fact->ip_got) {
            //wifi_sta_get_rssi(&p_fact->rssi);
            p_fact->conn_time_count++;
        }

        LOG(LOG_LVL_INFO, "ip_got %d,rssi %d, conn count %d...\r\n", p_fact->ip_got, p_fact->rssi, p_fact->conn_time_count);
    }
}

static int colink_factory_test_init(void)
{
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();
    if(p_fact->enable)
        return -1;
    p_fact->rssi = 0x7f;
    p_fact->enable = 1;
    factory_get_id_info();
    colink_factory_uart_en(1);

    p_fact->thread = ln_at_task_create("colinkFactTst", colink_factory_test_task,  NULL, OS_PRIORITY_BELOW_NORMAL, 1024*3);

    colink_light_set_mode(COLINK_LIGHT_MODE_FACTORY);

    for(int i=0;i<3;i++) {
        ln_at_printf("factory mode\r\n");
        OS_MsDelay(20);
    }

    return 0;
}

static int colink_factory_test_deinit(void)
{
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();

    if(!p_fact->enable)
        return -1;

    p_fact->enable = 0;
    ln_at_task_delete(p_fact->thread);

    return 0;
}

static void colink_factory_waterlamp_task(void *params)
{
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();
    colink_usr_config *usr_cfg = get_colink_usr_cfg();
    gpio_config_t *wl_cfg = waterlamp_pio_cfg_arr;
    uint8_t wl_cfg_num = 0;
    LOG(LOG_LVL_INFO, "colink_factory_test_task...\r\n");

    memset(waterlamp_pio_cfg_arr, 0, sizeof(waterlamp_pio_cfg_arr));
    wl_cfg_num = 0;

    if(usr_cfg->key_en) {
        memcpy(&wl_cfg[wl_cfg_num], &usr_cfg->key, sizeof(gpio_config_t));
        wl_cfg_num++;
    }

    if(usr_cfg->led_en) {
        memcpy(&wl_cfg[wl_cfg_num], &usr_cfg->led, sizeof(gpio_config_t));
        wl_cfg_num++;
    }

    if(COLINK_DEV_TYPE_MPS == usr_cfg->type) {
        memcpy(&wl_cfg[wl_cfg_num], usr_cfg->mps, sizeof(gpio_config_t) * COLINK_MPS_PIN_MAX);
        wl_cfg_num += COLINK_MPS_PIN_MAX;
    }

    if(usr_cfg->switch_num) {
        memcpy(&wl_cfg[wl_cfg_num], usr_cfg->sw, sizeof(gpio_config_t) * usr_cfg->switch_num);
        wl_cfg_num += usr_cfg->switch_num;
    }

    if(usr_cfg->relay_num) {
        memcpy(&wl_cfg[wl_cfg_num], usr_cfg->relay, sizeof(gpio_config_t) * usr_cfg->relay_num);
        wl_cfg_num += usr_cfg->relay_num;
}

    gpio_init_t_def gpio_init;
    for(int i=0;i<wl_cfg_num;i++) {
        if(GPIOA_BASE == wl_cfg[i].port \
                    && (GPIO_PIN_2== wl_cfg[i].pin || GPIO_PIN_3 == wl_cfg[i].pin)) {
            continue;
        }
        memset(&gpio_init, 0, sizeof(gpio_init));
        gpio_init.dir   = GPIO_OUTPUT;
        gpio_init.speed = GPIO_NORMAL_SPEED;
        gpio_init.mode  = GPIO_MODE_DIGITAL;
        gpio_init.pull  = GPIO_PULL_DOWN;
        gpio_init.pin   = wl_cfg[i].pin;
        hal_gpio_init(wl_cfg[i].port, &gpio_init);
        //hal_gpio_pin_set(plug_outlet_config_arr[i].port,plug_outlet_config_arr[i].pin);
    }

    while(1)
    {
        for(int i=0;i<wl_cfg_num;i++) {
            if(GPIOA_BASE == wl_cfg[i].port \
                        && (GPIO_PIN_2== wl_cfg[i].pin || GPIO_PIN_3 == wl_cfg[i].pin)) {
                continue;
            }
            hal_gpio_pin_set(waterlamp_pio_cfg_arr[i].port, waterlamp_pio_cfg_arr[i].pin);
            OS_MsDelay(50);
            hal_gpio_pin_reset(waterlamp_pio_cfg_arr[i].port,waterlamp_pio_cfg_arr[i].pin);
            OS_MsDelay(51);
        }
    }
}

static int colink_factory_waterlamp_init(void)
{
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();

    if(p_fact->waterlamp_enable)
        return -1;

    p_fact->waterlamp_thread = ln_at_task_create("colinkwaterlamp", colink_factory_waterlamp_task,  NULL, OS_PRIORITY_BELOW_NORMAL, 512);
    p_fact->waterlamp_enable = 1;


    return 0;
}

static int colink_factory_waterlamp_deinit(void)
{
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();
    if(!p_fact->waterlamp_enable)
        return -1;

    ln_at_task_delete(p_fact->waterlamp_thread);

    get_colink_mcu_handle()->key_gpio_init();
    p_fact->waterlamp_enable = 0;

    return 0;
}

static int8_t colink_factory_test_get_rssi(char *ssid)
{
    int8_t scan_cnt = 6;
    //wifi_sta_status_t sta_status = WIFI_STA_STATUS_STARTUP;
    wifi_scan_cfg_t   scan_cfg   = {0, WIFI_SCAN_TYPE_ACTIVE, 50};
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();
    wifi_mode_t mode = wifi_current_mode_get();

    int8_t rssi  = 0x7f;

    if (mode != WIFI_MODE_STATION)
    {
        return rssi;
    }

    get_colink_wifi_handle()->init_sta();
    sysparam_sta_scan_cfg_get(&scan_cfg);

    //1. creat sem, reg scan complete callback.
    p_fact->scan_sem = ln_at_sem_create(0, 1);
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_SCAN_COMPLETE, &colink_factory_test_scan_complete_cb);

    LOG(LOG_LVL_INFO, "Scan cnt:%d; scan timeout:%d\r\n", scan_cnt, SCAN_TIMEOUT);
    wifi_manager_cleanup_scan_results();

    for (; scan_cnt > 0; scan_cnt--)
    {
        wifi_sta_scan(&scan_cfg);
        ln_at_sem_wait(p_fact->scan_sem, SCAN_TIMEOUT);
    }

    //3. scan complete,output ap list.
    {
        ln_list_t *list;
        uint8_t node_count = 0;
        ap_info_node_t *pnode;

        wifi_manager_ap_list_update_enable(LN_FALSE);
        wifi_manager_get_ap_list(&list, &node_count);

        LN_LIST_FOR_EACH_ENTRY(pnode, ap_info_node_t, list,list)
        {
            ap_info_t *info = &pnode->info;
            LOG(LOG_LVL_INFO, "Scan ssid:%s,rssi:%d\r\n", info->ssid, info->rssi);

            if(!strncmp(info->ssid, ssid, strlen(ssid)))
            {
                rssi = info->rssi;
                break;
            }
        }
        wifi_manager_ap_list_update_enable(LN_TRUE);
    }

    //4. delete sem, callback
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_SCAN_COMPLETE, NULL);
    ln_at_sem_delete(p_fact->scan_sem);
    wifi_manager_cleanup_scan_results();
    get_colink_wifi_handle()->stop();

    return rssi;
}

static uint8_t colink_mdev_get_mode(void)
{
    int8_t scan_cnt = 4;
    //wifi_sta_status_t sta_status = WIFI_STA_STATUS_STARTUP;
    wifi_scan_cfg_t   scan_cfg   = {0, WIFI_SCAN_TYPE_ACTIVE, 50};
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();
    wifi_mode_t mode = wifi_current_mode_get();
    //char *test_ssid1 = "8HB0839D";
    //char *test_ssid2 = "8IB0839D";
    char *test_ssid1 = "tuya_mdev_test1";
    char *test_ssid2 = "tuya_mdev_test2";
    uint8_t test_evt = COLINK_MDEV_TEST_NULL;

    if (mode != WIFI_MODE_STATION)
    {
        return 0;
    }

    get_colink_wifi_handle()->init_sta();
    sysparam_sta_scan_cfg_get(&scan_cfg);

    //1. creat sem, reg scan complete callback.
    p_fact->scan_sem = ln_at_sem_create(0, 1);
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_SCAN_COMPLETE, &colink_factory_test_scan_complete_cb);

    LOG(LOG_LVL_INFO, "Scan cnt:%d; scan timeout:%d\r\n", scan_cnt, SCAN_TIMEOUT);
    wifi_manager_cleanup_scan_results();

    for (; scan_cnt > 0; scan_cnt--)
    {
        wifi_sta_scan(&scan_cfg);
        ln_at_sem_wait(p_fact->scan_sem, SCAN_TIMEOUT);
    }

    //3. scan complete,output ap list.
    {
        ln_list_t *list;
        uint8_t node_count = 0;
        ap_info_node_t *pnode;

        wifi_manager_ap_list_update_enable(LN_FALSE);
        wifi_manager_get_ap_list(&list, &node_count);

        LN_LIST_FOR_EACH_ENTRY(pnode, ap_info_node_t, list,list)
        {
            ap_info_t *info = &pnode->info;
            LOG(LOG_LVL_INFO, "Scan ssid:%s,rssi:%d\r\n", info->ssid, info->rssi);

            if(!strncmp(info->ssid, test_ssid1, strlen(test_ssid1)))
            {
                if(info->rssi >= -55)
                    test_evt |= COLINK_MDEV_TEST1;
            }

            if(!strncmp(info->ssid, test_ssid2, strlen(test_ssid2)))
            {
                if(info->rssi >= -55)
                    test_evt |= COLINK_MDEV_TEST2;
            }
        }
        wifi_manager_ap_list_update_enable(LN_TRUE);
    }

    //4. delete sem, callback
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_SCAN_COMPLETE, NULL);
    ln_at_sem_delete(p_fact->scan_sem);
    wifi_manager_cleanup_scan_results();
    get_colink_wifi_handle()->stop();

    return test_evt;
}

static int colink_mdev_test_check(void)
{
    uint8_t mdev_mode = 0;
    size_t r_len = 0;

#ifdef COLINK_DEVELOP_MODE
    if(!ln_kv_has_key(DEVICE_COLINK_BL_RATIO))
    {
        bl0937_ratio_t ratio;
        bl0937_ratio_get(&ratio);
        ln_kv_set((const char *)DEVICE_COLINK_BL_RATIO, (void *)&ratio, sizeof(ratio));
        get_colink_mcu_handle()->bl0937_verified = 1;
    }

    return 0;
#else
    if (ln_kv_has_key(DEVICE_CONFIG_PARA))
        return 0;
#endif

    mdev_mode = colink_mdev_get_mode();
    if(mdev_mode)
    {
        if((mdev_mode & COLINK_MDEV_TEST1) ) {
            if (!ln_kv_has_key(DEVICE_COLINK_BL_RATIO)) {
                LOG(LOG_LVL_INFO, "COLINK_MDEV_TEST1...\r\n");
                colink_mdev_bl0937_verify();
                return 1;
            }
        }
        if((mdev_mode & COLINK_MDEV_TEST2)) {
            LOG(LOG_LVL_INFO, "COLINK_MDEV_TEST2...\r\n");
            colink_mdev_bl0937_verify();
            return 1;
        }
    }
    return 0;
}

static int colink_mdev_bl0937_check(void)
{
    bool result = true;
    float current = 0;
    float voltage = 0;
    float power   = 0;

    LOG(LOG_LVL_INFO, "check start...\r\n");
    //for(int j=0;j < 2;j++) {
    {
        current = bl0937_getCurrent(); //(ma)
        voltage = bl0937_getVoltage() / 1000.0; //(V)
        power   = bl0937_getActivePower() / 1000.0; //(W)

        if(current > 510 || current < 274)
            result = false;
        if(voltage > 225 || voltage < 215)
            result = false;
        if(power > 92 || power < 82)
            result = false;

        //if(j<1)
            //OS_MsDelay(250);
    }
    return result;
}

static int colink_mdev_wait_start(void)
{
    bool result = true;
    float current = 0;
    float voltage = 0;
    float power   = 0;
    float err_percent   = 0;

    LOG(LOG_LVL_INFO, "wait start...\r\n");
    for(int j=0;j< 7;j++) {
        current = bl0937_getCurrent(); //(ma)
        voltage = bl0937_getVoltage() / 1000.0; //(V)
        power   = bl0937_getActivePower() / 1000.0; //(W)

        if(current > 0.1 && voltage > 1 && power > 1)
            break;
        else
            OS_Delay(1);
    }
    LOG(LOG_LVL_INFO, "get mdev value %f %f %f\r\n", current, voltage, power);
    if(current < 0.1 || voltage < 1 || power < 1)
        result =  false;

    //偏差大于30%，直接校准失败
    err_percent = (current > 395.0f ? (current-395.0f): (395.0f-current))/395.0f;
    if(err_percent > 0.3f) {
        LOG(LOG_LVL_INFO, "current err_percent %d\r\n", err_percent*100);
        result = false;
    }
    err_percent = (voltage > 220.0f ? (voltage-220.0f): (220.0f-voltage))/220.0f;
    if(err_percent > 0.3f) {
        LOG(LOG_LVL_INFO, "voltage err_percent %d\r\n", err_percent*100);
        result = false;
    }
    err_percent = (power > 86.4f ? (power-86.4f): (86.4f-power))/86.4f;
    if(err_percent > 0.3f) {
        LOG(LOG_LVL_INFO, "power err_percent %d\r\n", err_percent*100);
        result = false;
    }

    return result;
}
static int colink_mdev_bl0937_verify(void)
{
    bool result = true;
    uint8_t on[6]={0,0,1,1,1,1};
    uint8_t off[6]={0,0,0,0,0,0};

    get_colink_factory_test_handle()->bl0937_verify = 1;

    colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, on, MAX_PLUG_OUTLET_NUM+2);
    colink_light_set_mode(COLINK_LIGHT_MODE_NO_SERVER);

    //OS_MsDelay(3000);
    if(!colink_mdev_wait_start()) {
        result = false;
        goto __exit;
    }
    /*result = colink_mdev_bl0937_check();
    LOG(LOG_LVL_INFO, "colink_mdev_bl0937_check1=%d\r\n", result);
    if(result) {
        goto __exit;
    }*/

#if 1
    for(int i=0;i< 3;i++) {
        if(bl0937_ratio_check()) {
            LOG(LOG_LVL_INFO, "bl0937 verify retry...\r\n");
            OS_Delay(1);
            continue;
        }
        for(int k=0;k<5;k++) {
            bl0937_getActivePower();
        }
        result = colink_mdev_bl0937_check();

        if(result) {
            goto __exit;
        }
    }
#endif

__exit:
    colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, off, MAX_PLUG_OUTLET_NUM+2);
    OS_MsDelay(500);

    LOG(LOG_LVL_INFO, "colink_mdev_bl0937_check=%d\r\n", result);
    if(result) {
        bl0937_ratio_t ratio;
        bl0937_ratio_get(&ratio);
        ln_kv_set((const char *)DEVICE_COLINK_BL_RATIO, (void *)&ratio, sizeof(ratio));
        colink_light_set_mode(COLINK_LIGHT_MODE_POWER_VERIFY_OK);
        get_colink_factory_test_handle()->bl0937_verify = 2;
        get_colink_mcu_handle()->bl0937_verified = 1;

        return 0;
    } else {
        colink_light_set_mode(COLINK_LIGHT_MODE_POWER_VERIFY_FAIL);

        return -1;
    }
}


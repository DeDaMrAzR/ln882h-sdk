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


#define DEFAULT_SCAN_TIMES       (3)
#define SCAN_TIMEOUT             (1500)

static char g_fac_tst_ssid[] = "8DB0839D";
static char g_fac_tst_pwd[] = "094FAFE8";
static OS_Timer_t g_colink_mdev_timer;
static struct mdev_config_t g_mdev_cfg = {0};

static int8_t colink_factory_test_get_ap_rssi(char *ssid);
static void  colink_factory_test_scan_complete_cb(void * arg);
static void colink_factory_test_connect_failed_cb(void * arg);
static int colink_factory_check_enter(void);
static int colink_factory_test_init(void);
static int colink_factory_test_deinit(void);
static int colink_factory_bl0937_verify(void);


static COLINK_FACTORY_TEST_DRIVER_ADAPTER s_colinkfactoryTestAdapter = {
    .init = colink_factory_test_init,
    .deinit = colink_factory_test_deinit,
    .get_rssi = colink_factory_test_get_ap_rssi,
    .check_factory_enter = colink_factory_check_enter,
    .ssid = g_fac_tst_ssid,
    .pwd = g_fac_tst_pwd,
    .rssi_thd = -55,
    .get_id_info = 0,
    .enable = 0,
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

static int8_t colink_factory_test_get_ap_rssi(char *ssid)
{
    int8_t scan_cnt = DEFAULT_SCAN_TIMES;
    int8_t rssi = 0x7f;
    //wifi_sta_status_t sta_status = WIFI_STA_STATUS_STARTUP;
    wifi_scan_cfg_t   scan_cfg   = {0, WIFI_SCAN_TYPE_ACTIVE, 50};
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();
    wifi_mode_t mode = wifi_current_mode_get();

    if (mode != WIFI_MODE_STATION || !ssid || !strlen(ssid))
    {
        return rssi;
    }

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
        //uint8_t test_result = 0;

        wifi_manager_ap_list_update_enable(LN_FALSE);
        wifi_manager_get_ap_list(&list, &node_count);

        LN_LIST_FOR_EACH_ENTRY(pnode, ap_info_node_t, list,list)
        {
            ap_info_t *info = &pnode->info;
            LOG(LOG_LVL_INFO, "Scan ssid:%s\r\n", info->ssid);

            if(!strncmp(info->ssid, ssid, strlen(ssid))) {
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

    return rssi;
}

static uint8_t colink_factory_test_get_mode(void)
{
    int8_t scan_cnt = 4;
    //wifi_sta_status_t sta_status = WIFI_STA_STATUS_STARTUP;
    wifi_scan_cfg_t   scan_cfg   = {0, WIFI_SCAN_TYPE_ACTIVE, 50};
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();
    wifi_mode_t mode = wifi_current_mode_get();
    char *test_ssid1 = "8HB0839D";
    char *test_ssid2 = "8IB0839D";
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

static void colink_mdev_tmr_cb(void *arg)
{
    //static uint32_t timer_count = 0;
    g_mdev_cfg.age_test_timer++;
    LOG(LOG_LVL_INFO, "age_test_timer %d...\r\n", g_mdev_cfg.age_test_timer);

    if(g_mdev_cfg.age_test_timer == 2*60) {
        g_mdev_cfg.age_test_en = 1;
    } else if(g_mdev_cfg.age_test_timer > (51*60)) {
        g_mdev_cfg.process1_finished = 1;
        g_mdev_cfg.age_test_en = 0;
        g_mdev_cfg.age_test_timer = 0;
        OS_TimerStop(&g_colink_mdev_timer);
    }
    if(!(g_mdev_cfg.age_test_timer % 10)) {
        LOG(LOG_LVL_INFO, "save age_test_timer\r\n");
        ln_kv_set((const char *)DEVICE_COLINK_MDEV_CONFIG, (void *)(&g_mdev_cfg), sizeof(g_mdev_cfg));
    }
    //Log_e("colink_mdev_tmr_cb");
}

static int colink_mdev_test_check(void)
{
    uint8_t mdev_mode = 0;
    //struct mdev_config_t mdev_cfg;
    size_t r_len = 0;

    if (ln_kv_has_key(DEVICE_CONFIG_PARA))
        return 0;

    mdev_mode = colink_factory_test_get_mode();
    if(mdev_mode)
    {
        if((mdev_mode & COLINK_MDEV_TEST1) ) {
            if (!ln_kv_has_key(DEVICE_COLINK_BL_RATIO)) {
                LOG(LOG_LVL_INFO, "COLINK_MDEV_TEST1...\r\n");
                colink_factory_bl0937_verify();
                return 1;
            }
        }
        if((mdev_mode & COLINK_MDEV_TEST2)) {
            LOG(LOG_LVL_INFO, "COLINK_MDEV_TEST2...\r\n");
            colink_factory_bl0937_verify();
            return 1;
        }
    }
    return 0;
}

static int colink_factory_check_enter(void)
{
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();

    for(int i=0;i<3;i++) {
        ln_at_printf("factory?\r\n");
        OS_MsDelay(20);
        if(p_fact->enable)
            return 0;
    }
    OS_MsDelay(200);//wait mcu cmd
    if(p_fact->enable)
        return 0;

    for(int i=0;i<3;i++) {
        OS_MsDelay(20);
        if(!p_fact->enable)
            ln_at_printf("normal mode\r\n");
        else
            return 0;
    }

    OS_MsDelay(50);
    if(!p_fact->enable && colink_mdev_test_check()) {
        p_fact->enable = 1;
    }
    if(!p_fact->enable)
        p_fact->normal_mode = 1;
    return 0;
}

static void colink_factory_test_task(void *params)
{
    //int timeout = 0;
    //int ret = 0;
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();

    p_fact->ip_got = 0;

    get_colink_wifi_handle()->init_sta();

    while(1)
    {
        p_fact->rssi = colink_factory_test_get_ap_rssi(p_fact->ssid);
        //ln_at_printf("scan rssi %d\r\n", p_fact->rssi);
        if(0x7f != p_fact->rssi && p_fact->rssi >= p_fact->rssi_thd)
            break;
    }
    LOG(LOG_LVL_INFO, "connected test ap rssi %d\r\n", p_fact->rssi);
    get_colink_wifi_handle()->stop();

    while(1)
    {
        colink_factory_test_wifi_conn(p_fact->ssid, p_fact->pwd);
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

    p_fact->conn_time_count = 0;

    while(1)
    {
        OS_Delay(1);
        p_fact->ip_got = netdev_got_ip();
        p_fact->conn_time_count++;
        LOG(LOG_LVL_INFO, "factory test mode...\r\n");
    }
}

static int colink_factory_test_init(void)
{
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();
    if(p_fact->enable)
        return -1;
    p_fact->rssi = 0x7f;
    p_fact->enable = 1;

    p_fact->thread = ln_at_task_create("colinkFactTst", colink_factory_test_task,  NULL, OS_PRIORITY_BELOW_NORMAL, 1024*3);

    colink_light_set_mode(COLINK_LIGHT_MODE_FACTORY);

    for(int i=0;i<3;i++) {
        ln_at_printf("factory mode\r\n");
        OS_MsDelay(20);
    }

    return 0;
}

static int colink_factory_bl0937_check_val(void)
{
    bool result = true;

    for(int j=0;j< 3;j++) {
        float current = bl0937_getCurrent(); //(ma)
        float voltage = bl0937_getVoltage() / 1000.0; //(V)
        float power   = bl0937_getActivePower() / 1000.0; //(W)

        if(current > 510 || current < 274)
            result = false;
        if(voltage > 286 || voltage < 154)
            result = false;
        if(power > 102 || power < 72)
            result = false;

        if(j < 2)
            OS_MsDelay(500);
    }
    return result;
}
static int colink_factory_bl0937_verify(void)
{
    bool result = true;
    uint8_t on[6]={0,0,1,1,1,1};
    uint8_t off[6]={0,0,0,0,0,0};

    colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, on, MAX_PLUG_OUTLET_NUM+2);
    colink_light_set_mode(COLINK_LIGHT_MODE_NO_SERVER);

    OS_MsDelay(3000);
    result = colink_factory_bl0937_check_val();
    LOG(LOG_LVL_INFO, "bl0937 verify result=%d\r\n", result);
    if(result) {
        goto __exit;
    }

#if 0
    for(int i=0;i< 3;i++) {
        if(bl0937_ratio_check()) {
            LOG(LOG_LVL_INFO, "bl0937 verify retry...\r\n");
            OS_Delay(1);
            continue;
        }
        result = colink_factory_bl0937_check_val();

        LOG(LOG_LVL_INFO, "bl0937 verify result=%d\r\n", result);
        if(result) {
            goto __exit;
        }
    }
#endif

__exit:
    colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, off, MAX_PLUG_OUTLET_NUM+2);

    if(result) {
        bl0937_ratio_t ratio;
        bl0937_ratio_get(&ratio);
        ln_kv_set((const char *)DEVICE_COLINK_BL_RATIO, (void *)&ratio, sizeof(ratio));
        colink_light_set_mode(COLINK_LIGHT_MODE_POWER_VERIFY_OK);

        return 0;
    } else {
        colink_light_set_mode(COLINK_LIGHT_MODE_NORMAL);

        return -1;
    }
}


static int colink_factory_test_deinit(void)
{
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();

    if(!p_fact->enable)
        return -1;

    p_fact->enable = 0;
    ln_at_task_delete(p_fact->scan_sem);

    return 0;
}

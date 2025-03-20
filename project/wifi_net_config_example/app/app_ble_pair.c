#include "app_ble_pair.h"

static void init_ble_pair_manage(void);
static void deinit_ble_pair_manage(void);
static void ble_start_adv(uint8_t *adv_name, uint8_t len);
static void ble_response_link_info(void);
static void ble_stop_adv(void);
static ln_at_err_t ln_at_exec_ble_pair_start(const char *name); 
static void ble_pair_thread_entry(void * param);
static OS_Status Semaphore_Reset(OS_Semaphore_t *sem);
static OS_Status Semaphore_Wait(OS_Semaphore_t *sem, uint32_t timeout);

extern ln_ble_adv_manager_t ble_adv_mgr;
extern ble_dev_conn_manager_t ble_conn_mgr;
extern struct user_svc_desc g_user_svc_desc_tab;

//static uint8_t ble_name[] = {'L', 'N', '_', 'B', 'L', 'E', '_', 'N', 'E', 'T', '_', 'C', 'O', 'N', 'F', 'I', 'G'};
static uint8_t ble_name[] = "LN_BLE_NET_CONFIG";
//static uint8_t ble_name[] = "FEITIAN_BLE";
at_ble_pair_manage_t g_ble_mgr = {
    0
};

static at_ble_pair_manage_t *ble_mgr_get_handle(void)
{
    return &g_ble_mgr;
}

static void wifi_sta_release_ip_sem(void)
{
    OS_SemaphoreRelease(&g_ble_mgr.s_ipGot);
}

static int wifi_sta_wait_for_ip(int _ms)
{
    if (OS_OK == OS_SemaphoreWait(&g_ble_mgr.s_ipGot, _ms))
    {
        return 0;
    }

    return -1;
}

static void at_wifi_sta_reset_ip_sem(void)
{
    wifi_sta_wait_for_ip(0);
}
static void netdev_get_ip_callback(struct netif *nif)
{
    wifi_sta_release_ip_sem();

    LOG(LOG_LVL_INFO,"IP get success ip!");
}
static int app_wifi_connect()
{
    wifi_mode_t mode;
    sta_ps_mode_t ps_mode;
    wifi_scan_cfg_t scan_cfg = {0};
    wifi_sta_connect_t conn = {0};
    uint8_t psk_value[40] = {0x0};
    uint8_t mac_addr[MAC_ADDRESS_LEN] = {0};

    char *ssid_p = NULL;
    char *pwd_p = NULL;
    char *bssid_p = NULL;

    uint8_t bssid_hex[BSSID_LEN];

    if (SYSPARAM_ERR_NONE != sysparam_sta_mac_get(mac_addr))
    {
        goto __exit;
    }

    if (SYSPARAM_ERR_NONE != sysparam_sta_powersave_get(&ps_mode))
    {
        goto __exit;
    }

    conn.ssid = g_ble_mgr.ssid;
    conn.pwd = g_ble_mgr.pwd;
    conn.bssid = ((bssid_p != NULL) ? bssid_hex : NULL);
    conn.psk_value = NULL;

    if (SYSPARAM_ERR_NONE != sysparam_sta_scan_cfg_get(&scan_cfg))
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
    netdev_get_ip_cb_set(netdev_get_ip_callback);
    wifi_sta_start(mac_addr, ps_mode);

    LOG(LOG_LVL_ERROR, "ssid:%s, pwd:%s\r\n",conn.ssid, conn.pwd);

    if (wifi_sta_connect_v2(&conn, &scan_cfg, 30) != 0)
    {
        LOG(LOG_LVL_ERROR, "Join failed! ssid:%s, pwd:%s\r\n",
                conn.ssid, conn.pwd);
        goto __exit;
    }

    return 0;
__exit:
    
    return -1;
}
static void init_ble_pair_manage(void)
{
    at_ble_pair_manage_t *p = ble_mgr_get_handle();

    p->ble_pair_start_flag = true;

    p->func.start_adv = ble_start_adv;
    p->func.response_get_link_info = ble_response_link_info;
    p->func.stop_adv = ble_stop_adv;

    OS_SemaphoreCreateBinary(&p->sem.connect_sem);
    OS_SemaphoreCreateBinary(&p->sem.get_pwd_sem);
    OS_SemaphoreCreateBinary(&p->s_ipGot);
    OS_MutexCreate(&p->mutex);

    memset(p->ssid, 0, AT_BLE_SSID_LEN);
    memset(p->pwd, 0, AT_BLE_PWD_LEN);
}

static void deinit_ble_pair_manage(void)
{
    at_ble_pair_manage_t *p = ble_mgr_get_handle();

    p->ble_pair_start_flag = false;

    if(ln_ble_is_connected())
        ln_ble_disc_req(0);

    OS_SemaphoreDelete(&p->sem.connect_sem);
    OS_SemaphoreDelete(&p->sem.get_pwd_sem);
    OS_SemaphoreDelete(&p->s_ipGot);
    OS_MutexDelete(&p->mutex);
    OS_ThreadDelete(&p->thread);
}

static void ble_start_adv(uint8_t *adv_name, uint8_t len)
{
    //adv data: adv length--adv type--adv string ASCII
    uint8_t adv_data_len = 0;
    uint8_t adv_data[ADV_DATA_LEGACY_MAX] = {0};
    ln_adv_data_t adv_data_param;

    uint16_t name_len = len;
    uint8_t *name = adv_name;

    if(name_len)
    {
        if(name_len > (ADV_DATA_LEGACY_MAX-2))
            name_len = ADV_DATA_LEGACY_MAX-2;
        /*add item ble_name*/
        adv_data[0] = name_len + 1;
        adv_data[1] = GAP_AD_TYPE_COMPLETE_NAME;  //adv type :local name
        adv_data_len += 2;
        memcpy(&adv_data[2], name, name_len);
        adv_data_len += name_len;
    }

    adv_data_param.length = adv_data_len;
    adv_data_param.data = adv_data;

    ln_ble_adv_data_set(&adv_data_param);
    //start adv
    ln_ble_adv_start();
}

static void ble_response_link_info(void)
{
    ln_trans_svr_send_t svc_send_cmd;
    char response_data[20] = {0};

    memcpy(response_data, AT_BLE_RESPONSE_DATA, strlen(AT_BLE_RESPONSE_DATA));
    svc_send_cmd.conn_idx = 0;
    svc_send_cmd.data = (uint8_t *)response_data;
    svc_send_cmd.len = strlen(response_data);
    svc_send_cmd.hdl = ble_svr_get_start_hdl() + DATA_TRANS_DECL_CHAR_TX_VAL;
    ln_ble_trans_svr_ntf(&svc_send_cmd);
}

static void ble_stop_adv(void)
{
    ln_ble_adv_stop();
}

static OS_Status Semaphore_Reset(OS_Semaphore_t *sem)
{
    return OS_SemaphoreWait(sem, 0);
}

static OS_Status Semaphore_Wait(OS_Semaphore_t *sem, uint32_t timeout)
{
    return OS_SemaphoreWait(sem, timeout);
}

static OS_Status Semaphore_Release(OS_Semaphore_t *sem)
{
    return OS_SemaphoreRelease(sem);
}

static void ble_connected_cb(void *arg)
{
    at_ble_pair_manage_t *p = ble_mgr_get_handle();

    Semaphore_Release(&p->sem.connect_sem);
}

static void ble_recv_pair_info_cb(void *arg)
{
    ble_evt_gatt_write_req_t *p = (ble_evt_gatt_write_req_t *)arg;
    at_ble_pair_manage_t *p_ble_mgr = ble_mgr_get_handle();
    hexdump(LOG_LVL_INFO, "[recv data]", (void *)p->value, p->length);

    //recv ssid
    if(0 == memcmp(p->value, "ssid=", strlen("ssid=")))
    {
        memcpy(p_ble_mgr->ssid, p->value + strlen("ssid="), p->length - strlen("ssid="));
        LOG(LOG_LVL_INFO, "ssid : %s\r\n", p_ble_mgr->ssid);
    }
    else if(0 == memcmp(p->value, "pwd=", strlen("pwd=")))
    {
        memcpy(p_ble_mgr->pwd, p->value + strlen("pwd="), p->length - strlen("pwd="));
        LOG(LOG_LVL_INFO, "pwd : %s\r\n", p_ble_mgr->pwd);
        Semaphore_Release(&p_ble_mgr->sem.get_pwd_sem);
    }
}

static void ble_pair_thread_entry(void * param)
{
    wifi_mode_t wifi_mode = WIFI_MODE_MAX;
    wifi_sta_connect_t conn = {0};
    wifi_sta_status_t wifi_conn_status = 0;
    at_ble_pair_manage_t *p = ble_mgr_get_handle();

    uint8_t role = ln_kv_ble_usr_data_get()->ble_role;
    uint16_t name_len = 0;
    uint8_t *ble_name = ln_kv_ble_dev_name_get(&name_len);

    //init pair_manage
    init_ble_pair_manage(); 

    //check system ble status
    OS_MutexLock(&p->mutex,OS_WAIT_FOREVER);
    if(!(BLE_ROLE_PERIPHERAL & role))
    {
        goto __err;
    }
    /*TO-DO*/
    //need check ble stack init status & adv status & connecting status
    if(ln_ble_is_connected())
    {
        goto __err;
    }
    OS_MutexUnlock(&p->mutex);

    //ble write cb regist
    ln_ble_evt_mgr_reg_evt(BLE_EVT_ID_GATT_WRITE_REQ, ble_recv_pair_info_cb);
    //stop adv
    p->func.stop_adv();
    //start adv
    p->func.start_adv(ble_name, name_len);

    //ln_at_printf("Start to BLE Pair Mode.\r\n");

    //wait 30s, if not get_pwd, pair fail
    if(OS_OK != Semaphore_Wait(&p->sem.get_pwd_sem, 30000))
    {
        goto __err;
    }

    //check if exec AT-BLEPAIRSTOP
    if(!p->ble_pair_start_flag)
    {
        goto __err;
    }
    //check wifi status
    //check wifi mode
    if(WIFI_MODE_STATION == (wifi_mode = wifi_current_mode_get()))
        wifi_get_sta_status(&wifi_conn_status);


    if(0!= app_wifi_connect())
        goto __err;
    if (0 != wifi_sta_wait_for_ip(20000))
    {
        goto __err;
    }
    //check if exec AT-BLEPAIRSTOP
    if(!p->ble_pair_start_flag)
    {
        goto __err;
    }

    //ble send response
    p->func.response_get_link_info();
    OS_MsDelay(20);

    //sysparam restore
    conn.ssid = p->ssid;
    conn.pwd = p->pwd;
    conn.psk_value = NULL;
    conn.bssid = NULL;
    sysparam_sta_conn_cfg_update(&conn);

    //deinit ble pair manage
    deinit_ble_pair_manage();
    return ;
__err:
    //restore sys param
    ln_at_printf("+CWJAP:4\r\n");
    ln_at_printf(LN_AT_RET_ERR_STR);

    //delete thread
    deinit_ble_pair_manage();
}

int ble_pair_function(int enable)
{
    at_ble_pair_manage_t *p = ble_mgr_get_handle();

    if(p->ble_pair_start_flag == enable) {
        LOG(LOG_LVL_INFO, "don't need enbale %d\r\n", enable);
        return -1;
    }

    LOG(LOG_LVL_INFO, "ble_pair_function enable %d\r\n", p->ble_pair_start_flag);
    if(enable)
    {
        if(OS_OK != OS_ThreadCreate(&p->thread, "ble_pair", ble_pair_thread_entry, NULL, OS_PRIORITY_BELOW_NORMAL, BLE_PAIR_TASK_STACK_SIZE))
        {
            LOG(LOG_LVL_ERROR, "create thread fail...\r\n");
            return -1;
        }
    }
    else
    {
        Semaphore_Release(&p->sem.get_pwd_sem);
        Semaphore_Release(&p->s_ipGot);
        //OS_ThreadDelete(&p->thread);
        //deinit_ble_pair_manage();
        ble_stop_adv();
    }

    return 0;
}

static ln_at_err_t ln_at_exec_ble_pair_start(const char *name) 
{
    if(0 == ble_pair_function(1))
    {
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
    if(0 == ble_pair_function(0))
    {
        return LN_AT_ERR_NONE;
        ln_at_printf(LN_AT_RET_OK_STR);
    }
    else
    {
        ln_at_printf(LN_AT_RET_ERR_STR);
        return LN_AT_ERR_COMMON;
    }
}

LN_AT_CMD_REG(BLEPAIRSTART, NULL, NULL, NULL, ln_at_exec_ble_pair_start);

LN_AT_CMD_REG(BLEPAIRSTOP, NULL, NULL, NULL, ln_at_exec_ble_pair_stop);

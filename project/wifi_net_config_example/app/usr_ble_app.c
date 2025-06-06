#include "rwip_config.h"    // RW SW configuration TASK_APP
#include "ke_task.h"        // Kernel Task

#include "osal/osal.h"
#include "utils/debug/ln_assert.h"
#include "utils/debug/log.h"
#include "ln_utils.h"
#include "ln_misc.h"
#include "gapm_task.h"
#include "gapc_task.h"
#include "gattc_task.h"
#include "gattm_task.h"
#include "gap.h"

#include "ln_ble_gap.h"
#include "ln_ble_gatt.h"
#include "ln_ble_advertising.h"
#include "ln_ble_scan.h"
#include "ln_ble_rw_app_task.h"
#include "ln_ble_app_kv.h"
#include "ln_ble_connection_manager.h"
#include "ln_ble_event_manager.h"
#include "ln_ble_smp.h"
#include "usr_ble_app.h"
#include "ln_ble_app_default_cfg.h"
#include "net_config.h"
#include "cJSON.h"

extern uint8_t *get_mac_addr(void);
static bd_addr_t g_ble_addr = {0};

enum ble_usr_msg_type
{
    BLE_MSG_CONN_IND,
    BLE_MSG_DISCONN_IND,
    BLE_MSG_SCAN_REPORT,
    BLE_MSG_GATT_READ_REQ,
    BLE_MSG_GATT_WRITE_DATA,
    BLE_MSG_GATT_READ_RSP,
    BLE_MSG_GATT_NOTIFY,
    BLE_MSG_GATT_INDICATION,
};

#if (BLE_DATA_TRANS_SERVER)
struct user_svc_desc {
    ln_trans_svr_desc_t desc;
    uint8_t ccc;//character client config
};
#endif

typedef struct
{
    uint16_t  id;
    uint16_t  len;
    void     *msg;
} ble_usr_msg_t;

#define BLE_USR_MSG_QUEUE_SIZE          (96)
#define BLE_USR_APP_TASK_STACK_SIZE     (1024)
#define DATA_TRANS_SVR_MAX              (1)

static OS_Thread_t ble_g_usr_app_thread;
static OS_Queue_t ble_usr_queue;
static OS_Timer_t ble_usr_timer;
uint8_t g_ble_connected = 0;

#define DATA_TRANS_1ST_SVR_UUID     {0x85,0x41,0xDC,0x24,0x0E,0xE5,0xA9,0xE0,0x93,0xF3,0xA3,0xB5,0x01,0x00,0x40,0x6E}
#define DATA_TRANS_1ST_RX_UUID      {0xff,0xcc,0xdb,0xe2,0x2a,0x2a,0x32,0xa3,0xe9,0x11,0x67,0xcd,0x4a,0x4a,0xbe,0x28} //28be4a4a-cd67-11e9-a32f-2a2ae2dbcce4
#define DATA_TRANS_1ST_TX_UUID      {0xee,0xcc,0xdb,0xe2,0x2a,0x2a,0x23,0xa3,0xe9,0x11,0x67,0xcd,0xb6,0x4c,0xbe,0x28}//28be4cb6-cd67-11e9-a32f-2a2ae2dbcce4

#if (BLE_DATA_TRANS_SERVER)
static const ln_attm_desc_t data_trans_1st_atts_db[] = {
    [DATA_TRANS_DECL_SVC] = {
        .uuid = {0x00, 0x28},
        .perm = PERM_MASK_RD,
        .ext_perm = (0 << PERM_POS_UUID_LEN),
        .max_size = 0,
    },
    [DATA_TRANS_DECL_CHAR_RX] = {
        .uuid = {0x03, 0x28},
        .perm = PERM_MASK_RD,
        .ext_perm = 0,
        .max_size = 0,
    },
    [DATA_TRANS_DECL_CHAR_RX_VAL] = {
        .uuid = DATA_TRANS_1ST_RX_UUID,
        .perm = PERM_MASK_WRITE_REQ | PERM_MASK_WRITE_COMMAND | PERM_MASK_RD,
        .ext_perm = (2 << PERM_POS_UUID_LEN) | (1 << PERM_POS_RI),
        .max_size = CHAR_VAL_MAX_LEN,
    },
    [DATA_TRANS_DECL_CHAR_TX] = {
        .uuid       = {0x03, 0x28},
        .perm       = PERM_MASK_RD,
        .ext_perm   = 0,
        .max_size   = 0,
    },
    [DATA_TRANS_DECL_CHAR_TX_VAL] = {
        .uuid       = DATA_TRANS_1ST_TX_UUID,
        .perm       = PERM_MASK_NTF | PERM_MASK_RD,
        .ext_perm   = (2 << PERM_POS_UUID_LEN) | (1 << PERM_POS_RI),
        .max_size   = CHAR_VAL_MAX_LEN,
    },
    [DATA_TRANS_DECL_CHAR_TX_CCC] = {
        .uuid       = {0x02, 0x29},
        .perm       = PERM_MASK_WRITE_REQ | PERM_MASK_RD,
        .ext_perm    = 0,
        .max_size    = 0,
    },
};

struct user_svc_desc g_user_svc_desc_tab[DATA_TRANS_SVR_MAX] = {
    {
        .desc = {
            .start_handle   = LN_ATT_INVALID_HANDLE,
            .svr_uuid_len   = 16,
            .svr_uuid       = DATA_TRANS_1ST_SVR_UUID,
            .att_count      = sizeof(data_trans_1st_atts_db)/sizeof(data_trans_1st_atts_db[0]),
            .att_desc       = (ln_attm_desc_t *)&data_trans_1st_atts_db,
        },
        .ccc = 0,
    },
};
#endif

static void usr_queue_creat(void) {
    if(OS_OK != OS_QueueCreate(&ble_usr_queue, BLE_USR_MSG_QUEUE_SIZE, sizeof(ble_usr_msg_t))) {
        LOG(LOG_LVL_INFO, "usr QueueCreate rw_queue failed!!!\r\n");
    }
}

void usr_queue_msg_send(uint16_t id, uint16_t length, void *msg) {
    ble_usr_msg_t usr_msg;
    usr_msg.id = id;
    usr_msg.len = length;
    usr_msg.msg = msg;
    OS_QueueSend(&ble_usr_queue, &usr_msg, OS_WAIT_FOREVER);
}

int usr_queue_msg_recv(void *msg, uint32_t timeout) {
    return OS_QueueReceive(&ble_usr_queue, msg, timeout);
}

#ifdef BLE_USE_LEGACY_ADV
static void app_set_adv_data(void)
{
    //adv data: adv length--adv type--adv string ASCII
    uint8_t adv_data_len = 0;
    uint8_t adv_data[ADV_DATA_LEGACY_MAX] = {0};
    ln_adv_data_t adv_data_param;

    //set ble adv name
    char ble_name[BLE_DEV_NAME_MAX_LEN];
    snprintf(ble_name, BLE_DEV_NAME_MAX_LEN, "XiaoZhi-%X%X", g_ble_addr.addr[1], g_ble_addr.addr[0]);
    uint16_t name_len = strlen(ble_name);

    if(name_len)
    {
        if(name_len > (ADV_DATA_LEGACY_MAX-2))
            name_len = ADV_DATA_LEGACY_MAX-2;
        /*add item ble_name*/
        adv_data[0] = name_len + 1;
        adv_data[1] = GAP_AD_TYPE_COMPLETE_NAME;  //adv type :local name
        adv_data_len += 2;
        memcpy(&adv_data[2], ble_name, name_len);
        adv_data_len += name_len;
    }

    // add custrom data
    uint8_t manu_data[] = {0xFF, 0xFF, 0x02, 0x00, 0x01}; //FF FF:Company Identifier Code, 02:chip id, 00 01,device id.
    uint8_t manu_len = sizeof(manu_data);
    if (adv_data_len + manu_len + 2 <= ADV_DATA_LEGACY_MAX) {
        adv_data[adv_data_len] = manu_len + 1;
        adv_data[adv_data_len + 1] = 0xFF;
        memcpy(&adv_data[adv_data_len + 2], manu_data, manu_len);
        adv_data_len += manu_len + 2;
    }

    adv_data_param.length = adv_data_len;
    adv_data_param.data = adv_data;
    ln_ble_adv_data_set(&adv_data_param);
    
    hexdump(LOG_LVL_INFO, (const char *)"legacy_adv", adv_data, adv_data_len);
}

static void app_set_scan_resp_data(void)
{
    //adv data: adv length--adv type--adv string ASCII
    uint8_t adv_data_len = 0;
    uint8_t adv_data[ADV_DATA_LEGACY_MAX] = {0};
    ln_adv_data_t adv_data_param;
    
    /*add item ble_addr*/
    adv_data[0] = BD_ADDR_LEN + 1;
    adv_data[1] = GAP_AD_TYPE_LE_BT_ADDR;
    adv_data_len += 2;
    memcpy(&adv_data[2], g_ble_addr.addr, BD_ADDR_LEN);
    adv_data_len += BD_ADDR_LEN;

    adv_data_param.length = adv_data_len;
    adv_data_param.data = adv_data;
    ln_ble_adv_scan_rsp_data_set(&adv_data_param);
    
    hexdump(LOG_LVL_INFO, (const char *)"legacy_scan_rsp", adv_data, adv_data_len);
}
#endif

static void ln_ble_connect_cb(void *arg)
{
    ble_evt_connected_t * evt_conn = (ble_evt_connected_t *)arg;
    uint8_t conn_idx = evt_conn->conn_idx;
    LOG(LOG_LVL_INFO, "ln_ble_connect conn_id=%d\r\n", conn_idx);

    ble_evt_connected_t *data = blib_malloc(sizeof(ble_evt_connected_t));
    memcpy(data, evt_conn, sizeof(ble_evt_connected_t));
    usr_queue_msg_send(BLE_MSG_CONN_IND, sizeof(ble_evt_connected_t), data);
}

static void ln_ble_disconnect_cb(void *arg)
{
    ble_evt_disconnected_t *evt_disconn = (ble_evt_disconnected_t *)arg;
    uint8_t ble_role = ln_kv_ble_usr_data_get()->ble_role;
    LOG(LOG_LVL_INFO, "ln_ble_disconnect conn_id=%d\r\n", evt_disconn->conn_idx);

    if((ble_role & BLE_ROLE_PERIPHERAL)) {
        if(BLE_CONFIG_AUTO_ADV && LE_ADV_STATE_STOPED == le_adv_state_get()) {
            ln_ble_adv_start();
        }
        g_user_svc_desc_tab[0].ccc = 0;
    }

    ble_evt_disconnected_t *data = blib_malloc(sizeof(ble_evt_disconnected_t));
    memcpy(data, evt_disconn, sizeof(ble_evt_disconnected_t));
    usr_queue_msg_send(BLE_MSG_DISCONN_IND, sizeof(ble_evt_disconnected_t), data);
}

#if (BLE_DATA_TRANS_SERVER)
static void ln_ble_gatt_read_req_cb(void *arg)
{
}

static void ln_ble_gatt_write_req_cb(void *arg)
{
    ble_evt_gatt_write_req_t *p_gatt_write = (ble_evt_gatt_write_req_t *)arg;

    hexdump(LOG_LVL_INFO, "[recv data]", (void *)p_gatt_write->value, p_gatt_write->length);
    
    uint8_t ccc_handle = g_user_svc_desc_tab[0].desc.start_handle + DATA_TRANS_DECL_CHAR_TX_CCC;
    if(ccc_handle == p_gatt_write->handle) {
        g_user_svc_desc_tab[0].ccc = *((uint16_t *)p_gatt_write->value);
        return;
    }
    
    uint8_t *value = blib_malloc(p_gatt_write->length);
	if (value == NULL) {
		LOG(LOG_LVL_ERROR, "gatt_write_req malloc failed\r\n");
		return;
	}
    memcpy(value, p_gatt_write->value, p_gatt_write->length);
    usr_queue_msg_send(BLE_MSG_GATT_WRITE_DATA, p_gatt_write->length, value);
}
#endif

static void ln_ble_stack_init(void)
{
    //1.controller init
    uint8_t _mac[6];
    ln_generate_random_mac(_mac);
    g_ble_addr.addr[0] = _mac[5];
    g_ble_addr.addr[1] = _mac[4];
    g_ble_addr.addr[2] = _mac[3];
    g_ble_addr.addr[3] = _mac[2];
    g_ble_addr.addr[4] = _mac[1];
    g_ble_addr.addr[5] = _mac[0] | 0xC0; //Static Random Address

    extern void rw_init(uint8_t mac[6]);
    rw_init(g_ble_addr.addr);

    //2.host init
    ln_gap_app_init();
    ln_gatt_app_init();

    //3.app component init
    ln_ble_conn_mgr_init();
    ln_ble_evt_mgr_init();
    ln_ble_smp_init();

    uint8_t role = ln_kv_ble_usr_data_get()->ble_role;

    if(role & BLE_ROLE_PERIPHERAL) {
        ln_ble_adv_mgr_init();
    }

    if((role & BLE_ROLE_CENTRAL)) {
        ln_ble_scan_mgr_init();
    }

#if (BLE_DATA_TRANS_SERVER)
    ln_ble_trans_svr_init();
#endif

    ln_rw_app_task_init();

    //4.stack start
    ln_gap_reset();
    
    uint8_t *mac = g_ble_addr.addr;
    LOG(LOG_LVL_INFO, "+--------------- ble stack init ok -----------+\r\n");
    LOG(LOG_LVL_INFO, "|ble role : %-22d            |\r\n",  role);
    LOG(LOG_LVL_INFO, "|ble mac  : [%02X:%02X:%02X:%02X:%02X:%02X] %-13s |\r\n", mac[5], mac[4], mac[3], mac[2], mac[1], mac[0], "");
    LOG(LOG_LVL_INFO, "+---------------------------------------------+\r\n");
}

static void ln_ble_app_init(void)
{
    //full stack init
    ln_ble_stack_init();

    uint8_t role = ln_kv_ble_usr_data_get()->ble_role;
    LOG(LOG_LVL_TRACE, "ble_app_init role=%d\r\n", role);

    ln_ble_evt_mgr_reg_evt(BLE_EVT_ID_CONNECTED,    ln_ble_connect_cb);
    ln_ble_evt_mgr_reg_evt(BLE_EVT_ID_DISCONNECTED, ln_ble_disconnect_cb);

    if(role & BLE_ROLE_PERIPHERAL)
    {
#if (BLE_DATA_TRANS_SERVER)
        for(int i = 0; i<DATA_TRANS_SVR_MAX; i++) {
            ln_ble_trans_svr_add(&g_user_svc_desc_tab[i].desc);
        }
        ln_ble_evt_mgr_reg_evt(BLE_EVT_ID_GATT_READ_REQ,  ln_ble_gatt_read_req_cb);
        ln_ble_evt_mgr_reg_evt(BLE_EVT_ID_GATT_WRITE_REQ, ln_ble_gatt_write_req_cb);
#endif
        /*advertising activity init*/
        adv_param_t *adv_param = &le_adv_mgr_info_get()->adv_param;

        adv_param->adv_type = GAPM_ADV_TYPE_LEGACY;
        adv_param->adv_prop = GAPM_ADV_PROP_UNDIR_CONN_MASK;
        ln_ble_adv_actv_creat(adv_param);
        /*set advertising data*/
        app_set_adv_data();
        /*set scan respond data*/
        app_set_scan_resp_data();

        /*start advertising*/
        //ln_ble_adv_start();
    }
}


void ble_trans_svr_notify_send(char *data, uint16_t data_len)
{
    ln_trans_svr_send_t send_info;
    uint8_t send_len = 0;

    send_len = (data_len >= 128) ? 128 : data_len;
    send_info.conn_idx = 0;
    send_info.hdl  = ble_get_notify_handle(0);
    send_info.len  = send_len;
    send_info.data = (uint8_t *)data;
    ln_ble_trans_svr_ntf(&send_info);
    OS_MsDelay(3);

    // int16_t data_str_len = data_len;
    // char * data_str = data;
    // ln_trans_svr_send_t send_info;
    // uint8_t send_len = 0;
    // do{
    //     send_len = (data_str_len >= 20) ? 20 : data_str_len;
    //     send_info.conn_idx = 0;
    //     send_info.hdl  = ble_get_notify_handle(0);
    //     send_info.len  = send_len;
    //     send_info.data = (uint8_t *)data_str;
    //     ln_ble_trans_svr_ntf(&send_info);
    //     OS_MsDelay(2);
    //     // LOG(LOG_LVL_INFO, "notify send:%d\r\n", send_len);
    //     data_str_len -= send_len;
    //     data_str     += send_len;
    // } while(data_str_len > 0);
}

extern void _msg_queue_send(uint16_t id, uint16_t length, void *msg);

void ble_app_task_entry(void *params)
{
    #define BLE_RECV_LEN (80)
    static char recv_data[BLE_RECV_LEN + 1] = {0};
    static uint16_t recv_index = 0;
    uint16_t len = 0;
    
    ble_usr_msg_t usr_msg;
    ble_evt_connected_t *p_param = NULL;

    ln_kv_ble_app_init();
    usr_queue_creat();
    ln_ble_app_init();

    while(1)
    {
        if(OS_OK == usr_queue_msg_recv((void *)&usr_msg, OS_WAIT_FOREVER))
        {
            switch(usr_msg.id)
            {
                case BLE_MSG_CONN_IND:
                    g_ble_connected = 1;
                    // p_param = (ble_evt_connected_t *)(usr_msg.msg);
                    // ln_gatt_exc_mtu(p_param->conn_idx);

                    // OS_MsDelay(800);
                    // ln_ble_conn_param_t conn_param;
                    // conn_param.intv_min = 80;
                    // conn_param.intv_max = 90;
                    // conn_param.latency  = 0;
                    // conn_param.time_out = 3000;
                    // ln_ble_conn_param_update(p_param->conn_idx, &conn_param);
                    break;

                case BLE_MSG_DISCONN_IND:
                    g_ble_connected = 0;
                    break;

                case BLE_MSG_GATT_WRITE_DATA:
                    len = usr_msg.len > BLE_RECV_LEN ? BLE_RECV_LEN : usr_msg.len;
                    if ((recv_index + len) > BLE_RECV_LEN) {
                        recv_index = 0;
                    }
                    memcpy(&recv_data[recv_index], usr_msg.msg, len);
                    recv_index += len;
                    recv_data[recv_index + 1] = '\0';

                    if (strstr(recv_data, "\r\n")) {
                        netconfig_info_parser(recv_data, strlen(recv_data));
                        recv_data[0] = '\0';
                        recv_index = 0;
                    }
                    break;

                default:
                    break;
            }
            blib_free(usr_msg.msg);
        }
    }
}

void ble_app_task_creat(void) {
    OS_ThreadCreate(&ble_g_usr_app_thread, "BleUsrAPP", ble_app_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, BLE_USR_APP_TASK_STACK_SIZE);
}

uint16_t ble_get_notify_handle(int index) {
    return g_user_svc_desc_tab[index].desc.start_handle + DATA_TRANS_DECL_CHAR_TX_VAL;
}


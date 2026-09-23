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
#include "socket_app_config.h"  /* SOCK_BLE_ADV_NAME/MFR_CODE/PID/CAT_CODE */
#include "socket_proto.h"
#include "socket_channel.h"
#include "usr_app.h"            /* usr_app_wifi_mac_get(广播厂商数据) */

#include <stdio.h>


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

#define BLE_USR_MSG_QUEUE_SIZE          (24)
#define BLE_USR_APP_TASK_STACK_SIZE     (1024*2)
#define DATA_TRANS_SVR_MAX              (1)

static OS_Thread_t ble_g_usr_app_thread;
static OS_Queue_t ble_usr_queue;
static OS_Timer_t ble_usr_timer;
static OS_Semaphore_t  ble_trans_sem;

#define DATA_TRANS_2ND_SVR_UUID   {0xea, 0xe0}
#define DATA_TRANS_2ND_RX_UUID    {0xea, 0xa0}
#define DATA_TRANS_2ND_TX_UUID    {0xea, 0xf0}

#if (BLE_DATA_TRANS_SERVER)
static const ln_attm_desc_t data_trans_2nd_atts_db[] = {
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
        .uuid = DATA_TRANS_2ND_RX_UUID,
        .perm = PERM_MASK_WRITE_REQ | PERM_MASK_WRITE_COMMAND | PERM_MASK_RD,
        .ext_perm = (1 << PERM_POS_RI),
        .max_size = CHAR_VAL_MAX_LEN,
    },
    [DATA_TRANS_DECL_CHAR_TX] = {
        .uuid       = {0x03, 0x28},
        .perm       = PERM_MASK_RD,
        .ext_perm   = 0,
        .max_size   = 0,
    },
    [DATA_TRANS_DECL_CHAR_TX_VAL] = {
        .uuid       = DATA_TRANS_2ND_TX_UUID,
        .perm       = PERM_MASK_NTF | PERM_MASK_RD,
        .ext_perm   = (1 << PERM_POS_RI),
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
            .svr_uuid_len   = 2,
            .svr_uuid       = DATA_TRANS_2ND_SVR_UUID,
            .att_count      = sizeof(data_trans_2nd_atts_db)/sizeof(data_trans_2nd_atts_db[0]),
            .att_desc        = (ln_attm_desc_t *)&data_trans_2nd_atts_db,
        },
        .ccc = 0
    }
};
#endif


static void usr_queue_creat(void)
{
    if(OS_OK != OS_QueueCreate(&ble_usr_queue, BLE_USR_MSG_QUEUE_SIZE, sizeof(ble_usr_msg_t)))
    {
        LOG(LOG_LVL_INFO, "usr QueueCreate rw_queue failed!!!\r\n");
    }
}

void usr_queue_msg_send(uint16_t id, uint16_t length, void *msg)
{
    ble_usr_msg_t usr_msg;
    usr_msg.id = id;
    usr_msg.len = length;
    usr_msg.msg = msg;
    OS_QueueSend(&ble_usr_queue, &usr_msg, OS_WAIT_FOREVER);
}

int usr_queue_msg_recv(void *msg, uint32_t timeout)
{
    return OS_QueueReceive(&ble_usr_queue, msg, timeout);
}

static int usr_ble_send_data(uint16_t hdl, uint8_t *data, uint16_t len)
{
    ln_trans_svr_send_t send;
    uint16_t offset = 0;
    hexdump(LOG_LVL_INFO, "[COLINK_SEND_DATA]", (void *)data, len);

    while(offset < len)
    {
        OS_SemaphoreWait(&ble_trans_sem, OS_WAIT_FOREVER);
        LOG(LOG_LVL_INFO, "OS_SemaphoreWait %d,%d\r\n", OS_SemaphoreGetCount(&ble_trans_sem),ln_gatt_get_mtu());
        send.len  = (len - offset) > ln_gatt_get_mtu() ? ln_gatt_get_mtu() : (len - offset);
        send.data = OS_Malloc(send.len);
        send.hdl  = hdl;
        send.conn_idx = 0;

        memcpy(send.data, data+offset, send.len);
        offset += send.len;

        LOG(LOG_LVL_INFO, "usr_ble_send_data %d\r\n", send.len);

        ln_ble_trans_svr_ntf(&send);

        OS_Free(send.data);
    }

    return 0;
}
/* 把整帧字节通过 TX(Notify)特征发出；无订阅者(CCC 未开)或未连接时丢弃。 */
void usr_ble_send(const uint8_t *data, uint16_t len)
{
    if ((data == NULL) || (len == 0u)) {
        return;
    }
    if (ln_kv_ble_usr_data_get()->ble_role & BLE_ROLE_PERIPHERAL) {
#if (BLE_DATA_TRANS_SERVER)
        ln_trans_svr_send_t svc_send_cmd;
        for (int i = 0; i < DATA_TRANS_SVR_MAX; i++) {
            if (g_user_svc_desc_tab[i].ccc &&
                    LN_ATT_INVALID_HANDLE != g_user_svc_desc_tab[i].desc.start_handle) {
                uint16_t m_hdl      = g_user_svc_desc_tab[i].desc.start_handle + DATA_TRANS_DECL_CHAR_TX_VAL;
                usr_ble_send_data(m_hdl, data, len);
            }
        }
#endif
    }
}

#ifdef BLE_USE_LEGACY_ADV
static void app_set_adv_data(void)
{
    /* 《BLE通讯协议-电工类产品-融合版》第六节：3 段 AD Structure。
     *   1) Complete Local Name: "<NAME>_<MAC1>_<MAC0>"(BLE MAC 低 2 字节，如 WH_3456)
     *   2) Manufacturer Specific Data: WiFi MAC(6B) + 厂商代码(0x68) + 产品ID(0xEA)
     *   3) Complete List of 16-bit Service UUID: 0xC5{PID}(小端，仅扫描过滤用)
     * 共 23B ≤ ADV_DATA_LEGACY_MAX(28)。 */
    uint8_t adv_data_len = 0;
    uint8_t adv_data[ADV_DATA_LEGACY_MAX] = {0};
    ln_adv_data_t adv_data_param;
    char name[16];
    int name_len;

    /* 1) Complete Local Name */
    {
        ln_bd_addr_t *kv_addr = ln_kv_ble_pub_addr_get();
        name_len = snprintf(name, sizeof(name), "%s_%02X%02X",
                            SOCK_BLE_ADV_NAME, kv_addr->addr[1], kv_addr->addr[0]);
        if ((name_len <= 0) || (name_len > 9)) {   /* 协议约束 name_len <= 9 */
            name_len = snprintf(name, sizeof(name), "%s_0000", SOCK_BLE_ADV_NAME);
        }
        adv_data[adv_data_len++] = (uint8_t)(name_len + 1);
        adv_data[adv_data_len++] = GAP_AD_TYPE_COMPLETE_NAME;
        memcpy(&adv_data[adv_data_len], name, (size_t)name_len);
        adv_data_len += (uint8_t)name_len;
    }

    /* 2) Manufacturer Specific Data: Length 固定 9(1B Type + 8B 数据) */
    {
        uint8_t wmac[6];
        adv_data[adv_data_len++] = 8u + 1u;
        adv_data[adv_data_len++] = GAP_AD_TYPE_MANU_SPECIFIC_DATA;
        usr_app_wifi_mac_get(wmac);
        memcpy(&adv_data[adv_data_len], wmac, 6u);
        adv_data_len += 6u;
        adv_data[adv_data_len++] = (uint8_t)SOCK_BLE_MFR_CODE;
        adv_data[adv_data_len++] = (uint8_t)SOCK_BLE_PID;
    }

    /* 3) Complete List of 16-bit Service UUID(小端：PID 字节在前) */
    adv_data[adv_data_len++] = 2u + 1u;
    adv_data[adv_data_len++] = GAP_AD_TYPE_COMPLETE_LIST_16_BIT_UUID;
    adv_data[adv_data_len++] = (uint8_t)SOCK_BLE_PID;
    adv_data[adv_data_len++] = (uint8_t)SOCK_BLE_CAT_CODE;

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
    bd_addr_t addr = {0};

    ln_bd_addr_t *kv_addr = ln_kv_ble_pub_addr_get();
    memcpy(addr.addr, kv_addr->addr, 6);
    
    /*add item ble_addr*/
    adv_data[0] = BD_ADDR_LEN + 1;
    adv_data[1] = GAP_AD_TYPE_LE_BT_ADDR;
    adv_data_len += 2;
    memcpy(&adv_data[2], addr.addr, BD_ADDR_LEN);
    adv_data_len += BD_ADDR_LEN;

    adv_data_param.length = adv_data_len;
    adv_data_param.data = adv_data;
    ln_ble_adv_scan_rsp_data_set(&adv_data_param);
    
    hexdump(LOG_LVL_INFO, (const char *)"legacy_scan_rsp", adv_data, adv_data_len);
}
#else
#endif

static void ln_ble_connect_cb(void *arg)
{
    ble_evt_connected_t * evt_conn = (ble_evt_connected_t *)arg;

    uint8_t conn_idx = evt_conn->conn_idx;
    LOG(LOG_LVL_TRACE, "ln_ble_connect conn_id=%d\r\n", conn_idx);

    ble_evt_connected_t *data = blib_malloc(sizeof(ble_evt_connected_t));
    memcpy(data, evt_conn, sizeof(ble_evt_connected_t));
    usr_queue_msg_send(BLE_MSG_CONN_IND, sizeof(ble_evt_connected_t), data);
}

static void ln_ble_disconnect_cb(void *arg)
{
    ble_evt_disconnected_t *evt_disconn = (ble_evt_disconnected_t *)arg;
    uint8_t ble_role = ln_kv_ble_usr_data_get()->ble_role;
    LOG(LOG_LVL_TRACE, "ln_ble_disconnect conn_id=%d\r\n", evt_disconn->conn_idx);

    if((ble_role & BLE_ROLE_PERIPHERAL)) {
        if(BLE_CONFIG_AUTO_ADV && LE_ADV_STATE_STOPED == le_adv_state_get())
        {
            ln_ble_adv_start();
        }
#if (BLE_DATA_TRANS_SERVER)
        for(int i=0;i<DATA_TRANS_SVR_MAX;i++)
            g_user_svc_desc_tab[i].ccc = 0;
#endif
    }
}

static void ln_ble_op_ack_cb(void *arg)
{
    ble_evt_gatt_op_rsp_t *op_rsp = (ble_evt_gatt_op_rsp_t *)arg;
    LOG(LOG_LVL_TRACE, "ln_ble_op_ack_cb conidx=%d\r\n", op_rsp->conidx);

    if(GATT_OP_TYPE_UNKONWN != op_rsp)
        OS_SemaphoreRelease(&ble_trans_sem);
}

static void ln_ble_scan_report_cb(void *arg)
{
    ble_evt_scan_report_t *p_scan_rpt = (ble_evt_scan_report_t *)arg;
    adv_data_item_t *name_item = NULL;

    LOG(LOG_LVL_TRACE, "\r\n--------------adv_report-------------\r\n");
    //hexdump(LOG_LVL_INFO, "adv data: ", (void *)p_scan_rpt->data, p_scan_rpt->length);
    LOG(LOG_LVL_TRACE, "\r\n\r\n");
}

#if (BLE_DATA_TRANS_SERVER)
static void ln_ble_gatt_read_req_cb(void *arg)
{
    ble_evt_gatt_read_req_t *p_gatt_read = (ble_evt_gatt_read_req_t *)arg;
    uint8_t send_data[] = {0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37};

    LOG(LOG_LVL_TRACE, "ln_ble_gatt_read conn_id=%d,handle=%d",p_gatt_read->conidx, p_gatt_read->handle);

    p_gatt_read->length = sizeof(send_data);
    p_gatt_read->value = blib_malloc(p_gatt_read->length);
    if(NULL != p_gatt_read->value && p_gatt_read->length)
    {
        memcpy(p_gatt_read->value, send_data, p_gatt_read->length);
    }
}

static void ln_ble_gatt_write_req_cb(void *arg)
{
    ble_evt_gatt_write_req_t *p_gatt_write = (ble_evt_gatt_write_req_t *)arg;
    LOG(LOG_LVL_TRACE, "ln_ble_gatt_write conn_id=%d,handle=%d\r\n",p_gatt_write->conidx,p_gatt_write->handle);
    hexdump(LOG_LVL_INFO, "[recv data]", (void *)p_gatt_write->value, p_gatt_write->length);
    uint16_t len = sizeof(ble_evt_gatt_write_req_t) +  p_gatt_write->length;
    ble_evt_gatt_write_req_t *data = blib_malloc(len);
	if (data == NULL) {
		LOG(LOG_LVL_ERROR, "gatt_write_req malloc fail\r\n");
		return;
	}
    memcpy(data, p_gatt_write, len);
    usr_queue_msg_send(BLE_MSG_GATT_WRITE_DATA, len, data);
}
#endif


static void ln_ble_stack_init(void)
{
    //1.controller init
    ln_bd_addr_t bt_addr = {0};
#ifdef BLE_USE_STATIC_PUBLIC_ADDR
    ln_bd_addr_t *kv_addr = ln_kv_ble_pub_addr_get();
    memcpy(&bt_addr, kv_addr, sizeof(ln_bd_addr_t));
#else
    ln_bd_addr_t *kv_addr = ln_kv_ble_pub_addr_get();
    memcpy(&bt_addr, kv_addr, sizeof(ln_bd_addr_t));
    ln_bd_addr_t static_addr = {BLE_DEFAULT_PUBLIC_ADDR};

    if(!memcmp(kv_addr->addr, static_addr.addr, LN_BD_ADDR_LEN)) {
        ln_generate_random_mac(bt_addr.addr);
        bt_addr.addr[5] |= 0xC0; // This address is random generated, so assign 0x11 => Static Random Address
        ln_kv_ble_addr_store(bt_addr);
    }
#endif
    extern void rw_init(uint8_t mac[6]);
    rw_init(bt_addr.addr);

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
    
    uint8_t *mac = bt_addr.addr;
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
    ln_ble_evt_mgr_reg_evt(BLE_EVT_ID_GATT_OPR_ACK, ln_ble_op_ack_cb);

    if(role & BLE_ROLE_PERIPHERAL)
    {
#if (BLE_DATA_TRANS_SERVER)
        for(int i = 0;i<DATA_TRANS_SVR_MAX;i++) {
            ln_ble_trans_svr_add(&g_user_svc_desc_tab[i].desc);
        }
        ln_ble_evt_mgr_reg_evt(BLE_EVT_ID_GATT_READ_REQ,  ln_ble_gatt_read_req_cb);
        ln_ble_evt_mgr_reg_evt(BLE_EVT_ID_GATT_WRITE_REQ, ln_ble_gatt_write_req_cb);
#endif
        /*advertising activity init*/
        adv_param_t *adv_param = &le_adv_mgr_info_get()->adv_param;
#ifdef BLE_USE_LEGACY_ADV
        adv_param->adv_type = GAPM_ADV_TYPE_LEGACY;
        adv_param->adv_prop = GAPM_ADV_PROP_UNDIR_CONN_MASK;
        ln_ble_adv_actv_creat(adv_param);
        /*set advertising data*/
        app_set_adv_data();
        /*set scan respond data*/
        app_set_scan_resp_data();
#else
#endif
        /*start advertising*/
        ln_ble_adv_start();
    }

    if((role & BLE_ROLE_CENTRAL))
    {
        ln_ble_evt_mgr_reg_evt(BLE_EVT_ID_SCAN_REPORT, ln_ble_scan_report_cb);

        /*scan activity init*/
        ln_ble_scan_actv_creat();
        /*start scan*/
        ln_ble_scan_start(&le_scan_mgr_info_get()->scan_param);
        /*connect activity init*/
        ln_ble_init_actv_creat();
    }
}

void ble_app_task_entry(void *params)
{
    ble_usr_msg_t usr_msg;

    ln_kv_ble_app_init();

    usr_queue_creat();
    ln_ble_app_init();

    if (0 != OS_SemaphoreCreate(&ble_trans_sem, 5, 5)) {
        LOG(LOG_LVL_ERROR, "ble_trans_sem create err\r\n");
    }

    while(1)
    {
        if(OS_OK == usr_queue_msg_recv((void *)&usr_msg, OS_WAIT_FOREVER))
        {
            switch(usr_msg.id)
            {
                case BLE_MSG_CONN_IND:
                {
                    ble_evt_connected_t *p_param = (ble_evt_connected_t *)(usr_msg.msg);
                    ln_gatt_exc_mtu(p_param->conn_idx);

                    ln_gap_set_le_pkt_size_t pkt_size;
                    pkt_size.tx_octets = 251;
                    pkt_size.tx_time   = 2120;
                    ln_gap_set_le_pkt_size(p_param->conn_idx,  &pkt_size);

                    if(!p_param->role)
                        OS_MsDelay(100);
                    else
                        OS_MsDelay(1000);
                    ln_ble_conn_param_t conn_param;
                    conn_param.intv_min = 80;
                    conn_param.intv_max = 90;
                    conn_param.latency = 0;
                    conn_param.time_out = 3000;
                    ln_ble_conn_param_update(p_param->conn_idx, &conn_param);
                    socket_channel_set_ble_connected(true);
                }
                    break;

                case BLE_MSG_DISCONN_IND:
                    socket_channel_set_ble_connected(false);
                    socket_proto_on_ble_disconnected();   /* 销毁加密会话(§8.7) */
                    break;

                case BLE_MSG_SCAN_REPORT:
                    break;

                case BLE_MSG_GATT_READ_REQ:
                    break;

                case BLE_MSG_GATT_WRITE_DATA:
                {
#if (BLE_DATA_TRANS_SERVER)
                    ble_evt_gatt_write_req_t *p_param = (ble_evt_gatt_write_req_t *)(usr_msg.msg);
                    for(int i = 0;i<DATA_TRANS_SVR_MAX;i++) {
                        uint8_t ccc_handle = g_user_svc_desc_tab[i].desc.start_handle+DATA_TRANS_DECL_CHAR_TX_CCC;
                        if(ccc_handle == p_param->handle) {
                            g_user_svc_desc_tab[i].ccc = *((uint16_t *)p_param->value);
                        }
                    }
                    /* RX 特征(手机写指令) -> 协议层解析+分发到 socket_dev */
                    if (p_param->length > 0) {
                        for(int i = 0;i<DATA_TRANS_SVR_MAX;i++) {
                            uint8_t rx_handle = g_user_svc_desc_tab[i].desc.start_handle+DATA_TRANS_DECL_CHAR_RX_VAL;
                            if(rx_handle == p_param->handle) {
                                socket_proto_on_ble_rx(p_param->value, p_param->length);
                                break;
                            }
                        }
                    }
#endif
                }
                    break;

                case BLE_MSG_GATT_READ_RSP:
                break;

                case BLE_MSG_GATT_NOTIFY:
                break;

                case BLE_MSG_GATT_INDICATION:
                break;

                default:
                    break;
            }
            blib_free(usr_msg.msg);
        }
    }
}

void ble_creat_usr_app_task(void)
{
    if(OS_OK != OS_ThreadCreate(&ble_g_usr_app_thread, "BleUsrAPP", ble_app_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, BLE_USR_APP_TASK_STACK_SIZE)) 
    {
        LN_ASSERT(1);
    }
}


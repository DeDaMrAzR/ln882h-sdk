#include "colink_ble_driver_port.h"
#include "colink_wifi_driver_port.h"
#include "colink_light_control.h"
#include "colink_net_proto.h"
#include "colink_mcu_driver_port.h"

#include "usr_app.h"
#include "ble_port.h"
#include "usr_ble_app.h"

#include "lwip/netif.h"
#include "lwip/netifapi.h"
#include "netif/ethernetif.h"

#include "rwip_config.h"    // RW SW configuration TASK_APP
#include "ke_task.h"        // Kernel Task

#include "osal/osal.h"
#include "utils/debug/ln_assert.h"
#include "utils/debug/log.h"
#include "ln_utils.h"
#include "ln_misc.h"

#include "ln_ble_advertising.h"
#include "usr_ble_app.h"
#include "ln_ble_app_default_cfg.h"
#include "usr_ctrl.h"

#include "wifi.h"


typedef struct
{
    uint16_t  id;
    uint16_t  len;
    void     *msg;
} colink_ble_msg_t;


static void colink_ble_auth_response(uint8_t *pDta, uint16_t len);
static void colink_ble_token_response(uint8_t *pDta, uint16_t len);
static void colink_ble_scan_start(uint8_t *pDta, uint16_t len);
static void colink_ble_scan_response_end(uint8_t *pDta, uint16_t len);
static void colink_ble_connect_response(uint8_t *pDta, uint16_t len);
static void colink_ble_connect_hidden_ap_response(uint8_t *pDta, uint16_t len);
static void colink_ble_get_ip_response(uint8_t *pDta, uint16_t len);
static void colink_ble_device_info_response(uint8_t *pDta, uint16_t len);
static void colink_ble_server_info_response(uint8_t *pDta, uint16_t len);


static void ln_ble_adapter_init(void);
static void ln_ble_start(void);
static void ln_ble_stop(void);
static int ln_ble_receive_colink_msg(const uint8_t*_src, int _len);
static void ln_ble_send_colink_msg(const uint8_t _cmd, const uint8_t _len, const uint8_t *_dta, const uint32_t _dtaLen);

static COLINK_BLE_DRIVER_ADAPTER s_colinkBleDrvAdapter = {
    .stat = WAIT_FOR_CMD,
    .pKeyMd5 = NULL,
    .pAppSrcCode = NULL,
    .pDeviceSrcCode = NULL,
    .pDeviceSecretCode = NULL,
    .pAuthSrcCode = NULL,

    .init = ln_ble_adapter_init,
    .start = ln_ble_start,
    .stop = ln_ble_stop,
    .receive = ln_ble_receive_colink_msg,
    .send = ln_ble_send_colink_msg,
};

COLINK_BLE_DRIVER_ADAPTER* get_colink_ble_handle()
{
    return &s_colinkBleDrvAdapter;
}

static void ln_ble_start(void)
{
    //fix bug, so need to start wifi
    get_colink_wifi_handle()->init_sta();

    get_colink_ble_handle()->pair_en = 1;

    //start ble usr app
    //ble_creat_usr_app_task();
    colink_ble_adv_start();

    {
        serial_attribute_t attrs;
        uint8_t attr_count = 1;
        attrs.attr_id = ATTR_PAIR_NETWORK;
        attrs.param_len = 0x03;
        attrs.param[0] = 1;
        attrs.param[1] = 0;
        attrs.param[3] = 0;
        colink_uart_send_set_attrs(&attrs, attr_count, COLINK_CMD_SRC_NET_UPD);
    }
}

static void ln_ble_stop(void)
{
    s_colinkBleDrvAdapter.pair_en = 0;

#ifdef COLINK_BLE_CTRL_EN
    colink_ble_adv_start();
#else
    ln_ble_adv_stop();
#endif
}

static unsigned char* ln_get_ble_send_buf()
{
    return get_colink_ble_handle()->sendBuf.cmd;
}

static size_t ln_get_ble_send_buf_len()
{
    short *len = (short *)get_colink_ble_handle()->sendBuf.len;
    return *len + 4;
}

static void ln_calc_colink_apikey_md5()
{
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();

    memset(p->pKeyMd5, 0, AES_CBC_KEY_MD5_LENGTH);
    p->pXcrypt->md5(get_colink_xcrypt_handle()->colinkApikey, p->pKeyMd5);
}

static void ln_calc_colink_device_secret_code()
{
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();

    memset(p->pDeviceSrcCode, 0, AES_CBC_DEVICE_SRC_CODE_LENGTH);
    p->pXcrypt->uuid((char *)p->pDeviceSrcCode);
    //strcpy(p->pDeviceSrcCode, "31b913db-5b9a-4168-b4a3-9ee7714ceef9");
    p->pXcrypt->encrypt(p->pDeviceSrcCode, p->iv, p->pKeyMd5, p->pDeviceSecretCode);
}

static void ln_ble_send(void)
{
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();
    uint16_t hdl = ble_usr_svc_get_handle()->desc.start_handle + DATA_TRANS_DECL_CHAR_TX_VAL;

    usr_ble_send_data(hdl, ln_get_ble_send_buf(), ln_get_ble_send_buf_len());
    Log_i("ln_get_ble_send_buf_len == %d", ln_get_ble_send_buf_len());
}

static int ln_ble_parse_colink_cmd(const uint8_t*_src, int _len)
{
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();
    short *_cmd = (short *)p->recvBuf.cmd;
    Log_i("cmd == %d", *_cmd);
    short *pDtaLen = NULL;

    switch(*_cmd)
    {
        case COLINK_BLE_EVENT_REQ_AUTH:
        case COLINK_BLE_EVENT_AUTH_TOKEN:
        case COLINK_BLE_EVENT_REQ_CONNECT:
        case COLINK_BLE_EVENT_REQ_HIDDEN_AP_CONNECT:
        case COLINK_BLE_EVENT_SERVER_INFO_REQUEST:
        case COLINK_BLE_EVENT_REQ_SCAN:
        case COLINK_BLE_EVENT_DEVICE_INFO_REQUEST:
            p->stat = PARSE_DATA;
            if(_len) {
                memcpy(p->recvBuf.dta + p->recvBuf.offset, _src, _len);
                p->recvBuf.offset += _len;
            }

            pDtaLen = (short *)p->recvBuf.len;
            if (p->recvBuf.offset == *pDtaLen)
            {
                colink_ble_msg_send(*_cmd, p->recvBuf.dta, *pDtaLen);
                p->stat = WAIT_FOR_CMD;
                p->recvBuf.offset = 0;
                Log_i("ble receive all data, size == %d", *pDtaLen);
                return 1;
            }
            break;

        default:
            p->stat = WAIT_FOR_CMD;
            p->recvBuf.offset = 0;
            Log_i("Unknow cmd:%d", *_cmd);
            break;
    }

    return 0;
}

static int ln_ble_receive_colink_msg(const uint8_t*_src, int _len)
{
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();
    Log_i("_len == %d,state %d", _len, p->stat);

    switch(p->stat)
    {
        case WAIT_FOR_CMD:
            if (_len < 4) return 0;

            p->recvBuf.offset = 0;
            memcpy(p->recvBuf.cmd, _src, 2);
            memcpy(p->recvBuf.len, _src + 2, 2);
            ln_ble_parse_colink_cmd(_src + 4, _len - 4);
            break;

        case PARSE_DATA:
            ln_ble_parse_colink_cmd(_src, _len);
            break;
    }

    return 0;
}

static void ln_ble_send_colink_msg(const uint8_t _cmd, const uint8_t _len, const uint8_t *_dta, const uint32_t _dtaLen)
{
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();

    memset(p->sendBuf.cmd, 0, sizeof(p->sendBuf));
    p->sendBuf.cmd[0] = _cmd;

    p->sendBuf.len[0] = _len;
    if (_dta != NULL)
    {
        memcpy(p->sendBuf.dta, _dta, _dtaLen);
    }

    ln_ble_send();
}

static void colink_ble_auth_response(uint8_t *pDta, uint16_t len)
{
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();

    //calc apikeymd5 & device
    ln_calc_colink_apikey_md5();
    ln_calc_colink_device_secret_code();

    //decrypt app_src_code
    p->pXcrypt->decrypt(pDta, p->iv, p->pKeyMd5, p->pAppSrcCode);

    //send msg
    p->send(COLINK_BLE_AUTH_RESP, strlen((char *)p->pDeviceSecretCode), p->pDeviceSecretCode, strlen((char *)p->pDeviceSecretCode));
}

static void colink_ble_token_response(uint8_t *pDta, uint16_t len)
{
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();
    uint8_t authStat = 0;

    //decrypt auth_src_token
    p->pXcrypt->decrypt(pDta, p->iv, p->pKeyMd5, p->pAuthSrcCode);

    char *pch = strchr((char*)p->pAuthSrcCode, '_');
    if (pch == NULL)
    {
        Log_e("can not find \'_\' in auth src");
        goto FAIL_STAT;
    }

    if (memcmp(p->pAuthSrcCode, p->pAppSrcCode, strlen((char*)p->pAppSrcCode)))
    {
        Log_e("App src code compare fail!");
        goto FAIL_STAT;
    }
    Log_i("App src code compare suc!");

    if (memcmp(pch + 1, p->pDeviceSrcCode, strlen((char*)p->pDeviceSrcCode)))
    {
        Log_e("Device src code compare fail!");
        goto FAIL_STAT;
    }
    Log_i("Device src code compare suc!");

    //send msg
    p->send(COLINK_BLE_TOKEN_RESP, 0x01, &authStat, 1);
    return;
FAIL_STAT:
    authStat = 1;
    p->send(COLINK_BLE_TOKEN_RESP, 0x01, &authStat, 1);
    get_colink_mcu_handle()->reset_factory();
}

static void colink_ble_scan_start(uint8_t *pDta, uint16_t len)
{
    //show_hidden  scan_type  scan_time
    get_colink_wifi_handle()->scan_cfg(pDta);
    get_colink_wifi_handle()->scan();
}

static void colink_ble_scan_response_end(uint8_t *pDta, uint16_t len)
{
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();

    get_colink_wifi_handle()->stop();
    //send msg
    p->send(COLINK_BLE_SCAN_RESP_END, 0x00, NULL, 0);
}

static void colink_ble_connect_response(uint8_t *pDta, uint16_t len)
{
    char* pPwd = NULL;
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();
    COLINK_WIFI_DRIVER_ADAPTER* pWifi = get_colink_wifi_handle();

    //bssid
    memcpy(pWifi->bssid_buf(), pDta, 6);

    //ssid
    if (!pWifi->scan_list_find_ssid(pWifi->ssid_buf(), pWifi->bssid_buf()))
    {
        Log_e("cannot find BSSID:[%02X:%02X:%02X:%02X:%02X:%02X] in ap list", \
                                pWifi->bssid_buf()[0], pWifi->bssid_buf()[1], pWifi->bssid_buf()[2], 
                                pWifi->bssid_buf()[3], pWifi->bssid_buf()[4], pWifi->bssid_buf()[5]);
        //todo cannot find ssid
    }

    //password
    uint32_t pwdLen = *(pDta + 8);
    Log_i("pwd len == %d", pwdLen);
    if(pwdLen)
    {
        LN_COLINK_MALLOC(pPwd, pwdLen + 1, 0);
        memcpy(pPwd, pDta + 9, pwdLen);
        p->pXcrypt->decrypt((uint8_t*)pPwd, p->iv, p->pKeyMd5, (uint8_t*)pWifi->pwd_buf());
        LN_COLINK_FREE(pPwd);
    }
    Log_i("ssid == %s  pwd == %s", pWifi->ssid_buf(), pWifi->pwd_buf());
    p->hidden_ap = 1;

    //release connect
    OS_SemaphoreRelease(&pWifi->ConnectApSemaphore);

    //p->send(COLINK_BLE_CONNECT_RESP, 0x01, NULL, 0);
}

static void colink_ble_connect_hidden_ap_response(uint8_t *pDta, uint16_t len)
{
    char* pPwd = NULL;
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();

    //ssid
    uint32_t ssidLen = pDta[0];
    memcpy(get_colink_wifi_handle()->ssid_buf(), pDta + 1, ssidLen);

    //password
    uint32_t pwdLen = *(pDta + 1 + ssidLen + 1 + 1);
    LN_COLINK_MALLOC(pPwd, pwdLen + 1, 0);
    memcpy(pPwd, pDta + 1 + ssidLen + 3, pDta[1 + ssidLen + 2]);
    p->pXcrypt->decrypt((uint8_t*)pPwd, p->iv, p->pKeyMd5, (uint8_t*)get_colink_wifi_handle()->pwd_buf());
    LN_COLINK_FREE(pPwd);

    Log_i("ssidLen == %d  pwdLen == %d", ssidLen, pwdLen);

    //release connect
    OS_SemaphoreRelease(&get_colink_wifi_handle()->ConnectApSemaphore);

    //p->send(COLINK_BLE_CONNECT_RESP, 0x01, NULL, 0);
}

static void colink_ble_get_ip_response(uint8_t *pDta, uint16_t len)
{
    uint32_t ofst = 0;
    uint32_t totalLen = 0;
    uint8_t* pDtaBuf = NULL;
    int8_t ssid[64 + 1] = {0};
    uint8_t bssid[8 + 1] = {0};
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();
    tcpip_ip_info_t ip_info;
    netdev_get_ip_info(netdev_get_active(), &ip_info);

    if(get_colink_ble_handle()->hidden_ap)
    {
        p->hidden_ap = 0;
        get_colink_ble_handle()->send(COLINK_BLE_CONNECT_RESP, 0x01, NULL, 0);
    }

    //malloc
    totalLen = 1 + 1 + strlen(get_colink_wifi_handle()->ssid_buf()) + 6 + 4 + 4 + 4;
    LN_COLINK_MALLOC(pDtaBuf, totalLen, 0);

    //todo: dta[0] == status: 0,PASS 1,NG
    pDtaBuf[0] = 0;

    //ssid
    pDtaBuf[1] = strlen(get_colink_wifi_handle()->ssid_buf());
    memcpy(pDtaBuf + 2, get_colink_wifi_handle()->ssid_buf(), pDtaBuf[1]);
    ofst += 2 + pDtaBuf[1];

    //bssid
    wifi_get_sta_conn_info((const char**)&ssid, (const uint8_t**)&bssid);
    memcpy(pDtaBuf + ofst, bssid, 6);
    ofst += 6;

    //ip
    for (int i = 0; i < 4; i++)
    {
        pDtaBuf[ofst++] =   *((uint8_t *) &ip_info.ip + i);
    }

    //mask
    for (int i = 0; i < 4; i++)
    {
        pDtaBuf[ofst++] =   *((uint8_t *) &ip_info.netmask + i);
    }

    //mask
    for (int i = 0; i < 4; i++)
    {
        pDtaBuf[ofst++] =   *((uint8_t *) &ip_info.gw + i);
    }

    get_colink_wifi_handle()->scan_list_release();
    p->send(COLINK_BLE_GET_IP_RESP, totalLen, pDtaBuf, totalLen);
    LN_COLINK_FREE(pDtaBuf);
}

static void colink_ble_device_info_response(uint8_t *pDta, uint16_t len)
{
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();

    memset(p->sendBuf.cmd, 0, sizeof(p->sendBuf));
    p->sendBuf.cmd[0] = COLINK_BLE_DEVICE_INFO_RESPONSE;

    //deviceid
    p->sendBuf.dta[0] = strlen((char *)get_colink_xcrypt_handle()->colinkId);
    memcpy(p->sendBuf.dta + 1, (char *)get_colink_xcrypt_handle()->colinkId, p->sendBuf.dta[0]);
    p->sendBuf.offset = p->sendBuf.dta[0] + 1;

    //apikey
    p->pXcrypt->encrypt(get_colink_xcrypt_handle()->colinkApikey, p->iv, p->pKeyMd5, p->pDeviceSecretCode);
    p->sendBuf.dta[p->sendBuf.offset++] = strlen((char *)p->pDeviceSecretCode);
    memcpy(p->sendBuf.dta + p->sendBuf.offset, p->pDeviceSecretCode, strlen((char *)p->pDeviceSecretCode));
    p->sendBuf.offset += strlen((char *)p->pDeviceSecretCode);

    //chip id
    p->pXcrypt->encrypt(get_colink_xcrypt_handle()->colinkChipid, p->iv, p->pKeyMd5, p->pDeviceSecretCode);
    p->sendBuf.dta[p->sendBuf.offset++] = strlen((char *)p->pDeviceSecretCode);
    memcpy(p->sendBuf.dta + p->sendBuf.offset, p->pDeviceSecretCode, strlen((char *)p->pDeviceSecretCode));
    p->sendBuf.offset += strlen((char *)p->pDeviceSecretCode);

    //len
    p->sendBuf.len[0] = p->sendBuf.offset;

    ln_ble_send();
}

static void colink_ble_server_info_response(uint8_t *pDta, uint16_t len)
{
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();

    ColinkLinkInfo coLinkInfo;
    memset(&coLinkInfo, 0, sizeof(ColinkLinkInfo));
    Log_d("%p", pDta);

    char *pDomain = NULL;
    char *pPort = NULL;
    const char *strDomainPre = "https://";

    //domain
    pDomain = strstr((char *)pDta + 2, strDomainPre);
    if (pDomain == NULL)
    {
        Log_e("can not find domain pre-index \'%s\'", strDomainPre);
        while(1);
    }
    pDomain += strlen(strDomainPre);

    //port
    pPort = strstr(pDomain, ":");
    if (pPort == NULL)
    {
        Log_e("can not find port pre-index \':\'");
        while(1);
    }
    *pPort = 0;
    pPort += 1;

    //save kv
    strcpy(coLinkInfo.ssid, get_colink_wifi_handle()->ssid_buf());
    strcpy(coLinkInfo.password, get_colink_wifi_handle()->pwd_buf());
    strcpy(coLinkInfo.distor_domain, pDomain);
    coLinkInfo.distor_port =  colinkAtoi(pPort);

    Log_d("ssid: %s", coLinkInfo.ssid);
    Log_d("pwd : %s", coLinkInfo.password);
    Log_d("port: %d", coLinkInfo.distor_port);
    Log_d("domain : %s", coLinkInfo.distor_domain);

    int kvret = ln_kv_set((const char *)DEVICE_CONFIG_PARA, (void *)(&coLinkInfo), sizeof(coLinkInfo));
    if (KV_ERR_NONE != kvret)
    {
        Log_e("error ln_kv_set DEVICE_CONFIG_PARA with return %d\r\n", kvret);
    }
    //colink_light_msg_send(COLINK_LIGHT_MSG_PAIR_SUCCESS, NULL, 0);
    {
        serial_attribute_t attrs;
        uint8_t attr_count = 1;
        attrs.attr_id = ATTR_PAIR_NETWORK;
        attrs.param_len = 0x03;
        attrs.param[0] = 0;
        attrs.param[1] = 0;
        attrs.param[2] = 1;
        colink_uart_send_set_attrs(&attrs, attr_count, COLINK_CMD_SRC_NET_UPD);
    }
    p->send(COLINK_BLE_SERVER_INFO_RESPONSE, 0x01, NULL, 0);
    OS_SemaphoreRelease(&get_colink_wifi_handle()->GetIpSemaphore);
}

static void colink_ble_ctrl_response(uint8_t *pDta, uint16_t len)
{
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();
    uint8_t *dst_code = NULL;
    LN_COLINK_MALLOC(dst_code, 1024, 0);
    Log_d("%p", pDta);
    p->pXcrypt->decrypt(pDta, (uint8_t *)p->pXcrypt->iv, p->pXcrypt->pKeyMd5, dst_code);

    //colink_cmd_json_parse(dst_code, COLINK_CMD_SRC_BLE);

    memset(dst_code, 0, 1024);

    p->pXcrypt->encrypt(pDta, (uint8_t *)p->pXcrypt->iv, p->pXcrypt->pKeyMd5, dst_code);
    LN_COLINK_FREE(dst_code);

}

static void colink_ble_drv_task(void *params)
{
    LN_UNUSED(params);
    COLINK_BLE_DRIVER_ADAPTER *ble_drv = get_colink_ble_handle();
    colink_ble_msg_t msg;

    while(1)
    {
        if(OS_OK == OS_QueueReceive(&ble_drv->queue, (void *)&msg, OS_WAIT_FOREVER))
        {
            Log_e("msg id %d", msg.id);
            uint8_t *pData = (uint8_t *)msg.msg;
            switch (msg.id)
            {
                case COLINK_BLE_EVENT_REQ_AUTH:
                {
                    colink_ble_auth_response(pData, msg.len);
                }
                    break;

                case COLINK_BLE_EVENT_AUTH_TOKEN:
                {
                    colink_ble_token_response(pData, msg.len);
                }
                    break;

                case COLINK_BLE_EVENT_REQ_SCAN:
                {
                    colink_ble_scan_start(pData, msg.len);
                }
                    break;

                case COLINK_BLE_EVENT_REQ_SCAN_END:
                {
                    colink_ble_scan_response_end(pData, msg.len);
                }
                    break;

                case COLINK_BLE_EVENT_REQ_CONNECT:
                {
                    colink_ble_connect_response(pData, msg.len);
                }
                    break;

                case COLINK_BLE_EVENT_DEVICE_INFO_REQUEST:
                {
                    colink_ble_device_info_response(pData, msg.len);
                }
                    break;

                case COLINK_BLE_EVENT_SERVER_INFO_REQUEST:
                {
                    colink_ble_server_info_response(pData, msg.len);
                }
                    break;

                case COLINK_BLE_EVENT_REQ_HIDDEN_AP_CONNECT:
                {
                    colink_ble_connect_hidden_ap_response(pData, msg.len);
                }
                    break;

                case COLINK_BLE_EVENT_GET_IP:
                {
                    colink_ble_get_ip_response(pData, msg.len);
                }
                    break;

                case COLINK_BLE_EVENT_CTL_REQ:
                {
                    colink_ble_ctrl_response(pData, msg.len);
                }
                    break;

                default:
                    break;
            }
            if(msg.msg)
                OS_Free(msg.msg);
        }
    }
}

static void ln_ble_adapter_init()
{
    COLINK_BLE_DRIVER_ADAPTER* p = get_colink_ble_handle();

    //init xcrypt
    p->pXcrypt = get_colink_xcrypt_handle();

    //init buf
    LN_COLINK_MALLOC(p->pKeyMd5, AES_CBC_KEY_MD5_LENGTH, AES_CBC_ARRAY_DEFAULT_VALUE);
    LN_COLINK_MALLOC(p->pAppSrcCode, AES_CBC_APP_SRC_CODE_LENGTH, AES_CBC_ARRAY_DEFAULT_VALUE);
    LN_COLINK_MALLOC(p->pDeviceSrcCode, AES_CBC_DEVICE_SRC_CODE_LENGTH, AES_CBC_ARRAY_DEFAULT_VALUE);
    LN_COLINK_MALLOC(p->pDeviceSecretCode, AES_CBC_DEVICE_SECRET_CODE_LENGTH, AES_CBC_ARRAY_DEFAULT_VALUE);
    LN_COLINK_MALLOC(p->pAuthSrcCode, AES_CBC_AUTH_SRC_CODE_LENGTH, AES_CBC_ARRAY_DEFAULT_VALUE);
    LN_COLINK_MALLOC(p->iv, AES_CBC_IV_LENGTH, AES_CBC_IV_VALUE);

    memset(p->sendBuf.cmd, 0, sizeof(p->sendBuf));
    memset(p->recvBuf.cmd, 0, sizeof(p->recvBuf));

    if(OS_OK != OS_ThreadCreate(&p->thread, "colinkBleDrv", colink_ble_drv_task, NULL, OS_PRIORITY_BELOW_NORMAL, 1024*4))
    {
        LN_ASSERT(1);
    }
    if(OS_OK != OS_QueueCreate(&p->queue, 64, sizeof(colink_ble_msg_t)))
    {
        LN_ASSERT(1);
    }
}


void colink_ble_msg_send(uint16_t msg_id, void *msg, uint16_t length)
{
    colink_ble_msg_t s_msg;
    s_msg.id = msg_id;
    s_msg.len = length;
    if(length) {
        s_msg.msg = OS_Malloc(length+1);
        memset(s_msg.msg, 0, length+1);
        memcpy(s_msg.msg, msg, length);
    } else {
        s_msg.msg = NULL;
    }
    //Log_e("msg id %d", s_msg.id);

    OS_QueueSend(&s_colinkBleDrvAdapter.queue, &s_msg, OS_WAIT_FOREVER);
}


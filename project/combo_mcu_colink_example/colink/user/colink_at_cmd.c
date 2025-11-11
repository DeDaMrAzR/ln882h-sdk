#include "utils/debug/log.h"
#include "utils/system_parameter.h"
#include "utils/reboot_trace/reboot_trace.h"
#include "hal/hal_flash.h"

#include <lwip/sockets.h>
#include "lwip/inet.h"

#include "wifi_manager.h"
#include "wifi_port.h"

#include "ln_at.h"
#include "ln_at_transfer.h"

#include "colink_profile.h"
#include "colink_wifi_driver_port.h"
#include "colink_light_control.h"
#include "colink_factory_test.h"

static inline uint8_t char2int(char c)
{
    if('0'<=c && '9'>=c)
        return (c-'0');
    else if('a'<=c && 'f'>=c)
        return (c-'a'+10);
    else if('A'<=c && 'F'>=c)
        return (c-'A'+10);
    else
        return 0xff;
}

static int str2mac(char *src, uint8_t *mac)
{
    int i = 0;
    /* string to int array*/
    for(i=0; i<6; i++) {
        uint8_t high = char2int(src[3*i]);
        uint8_t low  = char2int(src[3*i+1]);
        if(0xff == high || 0xff == low)
            return -1;
        mac[i] = high<<4 | low;
    }

    return 0;
}

ln_at_err_t colink_at_exec_factory_mode(const char *name)
{
    LN_UNUSED(name);

    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();

    if(!p_fact->enable)
        p_fact->init();

    return LN_AT_ERR_NONE;
}

ln_at_err_t colink_at_exec_sys_rst(const char *name)
{
    LN_UNUSED(name);

    ln_at_printf("AT+RESTART=OK\r\n");
    OS_MsDelay(100);
    ln_chip_reboot();

    return LN_AT_ERR_NONE;
}

ln_at_err_t colink_at_get_ver(const char *name)
{
    LN_UNUSED(name);

    ln_at_printf("AT+VER=%s-v%s\r\n", get_colink_xcrypt_handle()->colinkModel, COLINK_FW_VERSION);

    return LN_AT_ERR_NONE;
}
const static char *month_str[12] = {
    "Jan",
    "Feb",
    "Mar",
    "Apr",

    "May",
    "Jun",
    "Jul",
    "Aug",

    "Sep",
    "Oct",
    "Nov",
    "Dec",
};
int colink_at_convert_time(char *time)
{
    char tmp_d[32] = __DATE__;
    char tmp_t[32] = __TIME__;
    int y,m,d,h,min,s;
    char *pch;
    char *pch1;
    pch = strtok(tmp_d," ");
    for(int i=0;i<12;i++) {
        if(!strcmp(month_str[i],pch)) {
            m = i+1;
            break;
        }
    }
    pch = strtok(NULL," ");
    d = atoi(pch);
    pch = strtok(NULL," ");
    y = atoi(pch);

    pch1 = strtok(tmp_t,":");
    h = atoi(pch1);
    pch1 = strtok(NULL,":");
    min = atoi(pch1);
    pch1 = strtok(NULL,":");
    s = atoi(pch1);
    sprintf(time, "%04d%02d%02d.%02d%02d%02d.0", y,m,d,h,min,s);

    return 0;
}

ln_at_err_t colink_at_get_build_time(const char *name)
{
    LN_UNUSED(name);
    char time[32] = {0};

    colink_at_convert_time(time);

    //ln_at_printf("AT+BUILD=%s%s\r\n", __DATE__, __TIME__);
    ln_at_printf("AT+BUILD=%s\r\n", time);

    return LN_AT_ERR_NONE;
}

ln_at_err_t colink_at_get_chip_id(const char *name)
{
    LN_UNUSED(name);
    uint8_t colink_chip_id[16];
#if 1
    uint8_t chip_id_str[33];

    hal_flash_read_unique_id(colink_chip_id);
    for(int i=0;i<16;i++) {
        sprintf(&chip_id_str[i*2], "%02x", colink_chip_id[i]);
    }
    chip_id_str[32] = '\0';
#else
    uint8_t mac_addr[6] = {0};
    if (0 != sysparam_sta_mac_get(mac_addr))
    {
        goto __exit;
    }
    for(int i=0;i<6;i++) {
        sprintf(&colink_chip_id[i*2], "%02x", mac_addr[i]);
    }
    colink_chip_id[12] = '\0';
#endif
    ln_at_printf("AT+CHIP_ID=LN882-%s\r\n", chip_id_str);

    return LN_AT_ERR_NONE;
//__exit:
    //ln_at_printf("AT+MAC=ERROR\r\n");
    //return LN_AT_ERR_COMMON;
}

ln_at_err_t colink_at_get_dev_id(const char *name)
{
    LN_UNUSED(name);
    COLINK_XCRYPT_DRIVER_ADAPTER *p_xcrypt = get_colink_xcrypt_handle();

    //if(0 == strcmp(p_xcrypt->colinkId, COLINK_TEST_PID) || !strlen(p_xcrypt->colinkId))
       // goto __exit;

    if(!strlen(p_xcrypt->colinkId))
        goto __exit;

    ln_at_printf("AT+DEV_ID=%s\r\n", p_xcrypt->colinkId);

    return LN_AT_ERR_NONE;

__exit:
    ln_at_printf("AT+MAC=ERROR\r\n");
    return LN_AT_ERR_COMMON;
}

ln_at_err_t colink_at_get_mac(const char *name)
{
    LN_UNUSED(name);
    uint8_t mac_addr[6] = {0};
    uint8_t mac_addr_str[13] = {0};

    if (0 != sysparam_sta_mac_get(mac_addr))
    {
        goto __exit;
    }

    for(int i=0;i<6;i++) {
        sprintf(&mac_addr_str[i*2], "%02x", mac_addr[i]);
    }
    mac_addr_str[12] = '\0';
    ln_at_printf("AT+MAC=%s\r\n", mac_addr_str);

    return LN_AT_ERR_NONE;

__exit:
    ln_at_printf("AT+MAC=ERROR\r\n");
    return LN_AT_ERR_COMMON;
}

ln_at_err_t colink_at_get_license(const char *name)
{
    LN_UNUSED(name);
    uint8_t sta_mac[6];
    char sta_mac_str[18];
    uint8_t ap_mac[6];
    char ap_mac_str[18];
    char lic_cat[128];
    char lic_sha256[65];
    COLINK_XCRYPT_DRIVER_ADAPTER *p_xcrypt = get_colink_xcrypt_handle();
    int has_devid = ln_kv_has_key((const char *)DEVICE_COLINK_ID);
    int has_apikey = ln_kv_has_key((const char *)DEVICE_COLINK_APIKEY);
    int has_model = ln_kv_has_key((const char *)DEVICE_COLINK_MODEL);
    int has_uiid = ln_kv_has_key((const char *)DEVICE_COLINK_UIID);

    if(!has_devid || !has_apikey || !has_model || !has_uiid)
        goto __exit;

    if(!p_xcrypt->colinkUiid || !strlen(p_xcrypt->colinkId) || !strlen(p_xcrypt->colinkApikey))
        goto __exit;

    if (0 != sysparam_sta_mac_get(sta_mac))
    {
        goto __exit;
    }
    sprintf(sta_mac_str, "%02x:%02x:%02x:%02x:%02x:%02x", sta_mac[0],sta_mac[1],sta_mac[2],sta_mac[3],sta_mac[4],sta_mac[5]);
    sta_mac_str[17] = '\0';

    if (0 != sysparam_softap_mac_get(ap_mac))
    {
        goto __exit;
    }
    sprintf(ap_mac_str, "%02x:%02x:%02x:%02x:%02x:%02x", ap_mac[0],ap_mac[1],ap_mac[2],ap_mac[3],ap_mac[4],ap_mac[5]);
    ap_mac_str[17] = '\0';

    memset(lic_cat, 0, 128);
    sprintf(lic_cat, "%s%s%s%s%s%d",  p_xcrypt->colinkId,
                                        p_xcrypt->colinkApikey,
                                        sta_mac_str,
                                        ap_mac_str,
                                        p_xcrypt->colinkModel,
                                        p_xcrypt->colinkUiid);
    LOG(LOG_LVL_INFO, "lic_cat :%s\r\n" , lic_cat);

    p_xcrypt->sha256(lic_cat, lic_sha256);

    ln_at_printf("AT+DATA_READ=%d,%s,%s\r\n", p_xcrypt->colinkUiid, p_xcrypt->colinkModel, lic_sha256);

    return LN_AT_ERR_NONE;

__exit:
    ln_at_printf("AT+DATA_READ=ERROR\r\n");
    return LN_AT_ERR_COMMON;
}

static void colink_set_license_rcv_cbk(const char *lic, int len)
{
    cJSON *json_root = NULL;
    cJSON *sha256_check = NULL;
    cJSON *frame = NULL;
    cJSON *apikey = NULL;
    cJSON *deviceid = NULL;
    cJSON *sta_mac = NULL;
    cJSON *sap_mac = NULL;
    cJSON *device_model = NULL;
    cJSON *uiid = NULL;
    char *data_payload = OS_Malloc(len+1);
    char *end = NULL;
    int ret = 0;
    //LINK_LAN_DRIVER_ADAPTER* p_lan = get_colink_lan_handle();
    char *lic_cat = OS_Malloc(128);
    uint8_t lic_sha256[65];
    COLINK_XCRYPT_DRIVER_ADAPTER *p_xcrypt = get_colink_xcrypt_handle();
    uint8_t sta_mac_addr[6] = {0};
    uint8_t ap_mac_addr[6] = {0};
    //int i=0;

    memcpy(data_payload, lic, len);
    end = strstr(data_payload, "\r\n");
    if(end)
        end = '\0';
    else
        data_payload[len] = '\0';

    LOG(LOG_LVL_INFO, "colink_set_license_rcv_cbk\r\n");

    json_root = cJSON_Parse(data_payload);
    if (!json_root)
    {
        LOG(LOG_LVL_INFO, "parse json failed\r\n");
        ret = -1;
        goto  __exit;
    }

    frame = cJSON_GetObjectItem(json_root, "license_frame");
    LOG(LOG_LVL_INFO, "frame :%s\r\n" , frame->valuestring);
    sha256_check = cJSON_GetObjectItem(json_root, "sha256_check");
    LOG(LOG_LVL_INFO, "sha256_check:%s\r\n" , sha256_check->valuestring);

    deviceid = cJSON_GetObjectItem(frame, "deviceid");
    memset(p_xcrypt->colinkId, 0, sizeof(p_xcrypt->colinkId));
    strcpy(p_xcrypt->colinkId, deviceid->valuestring);

    apikey = cJSON_GetObjectItem(frame, "factory_apikey");
    memset(p_xcrypt->colinkApikey, 0, sizeof(p_xcrypt->colinkId));
    strcpy(p_xcrypt->colinkApikey, apikey->valuestring);

    sta_mac = cJSON_GetObjectItem(frame, "sta_mac");
    str2mac(sta_mac->valuestring, sta_mac_addr);

    sap_mac = cJSON_GetObjectItem(frame, "sap_mac");
    str2mac(sap_mac->valuestring, ap_mac_addr);

    device_model = cJSON_GetObjectItem(frame, "device_model");
    memset(p_xcrypt->colinkModel, 0, sizeof(p_xcrypt->colinkModel));
    strcpy(p_xcrypt->colinkModel, device_model->valuestring);

    uiid = cJSON_GetObjectItem(frame, "uiid");
    p_xcrypt->colinkUiid = uiid->valueint;

    memset(lic_cat, 0, 128);
    sprintf(lic_cat, "%s%s%s%s%d%s", p_xcrypt->colinkApikey,
                                        sta_mac->valuestring,
                                        sap_mac->valuestring,
                                        p_xcrypt->colinkModel,
                                        p_xcrypt->colinkUiid,
                                        p_xcrypt->colinkId);
    LOG(LOG_LVL_INFO, "lic_cat :%s\r\n" , lic_cat);
    p_xcrypt->sha256(lic_cat, lic_sha256);
    /*memset(lic_cat, 0, 128);
    for(i=0;i<32;i++) {
        sprintf(&lic_cat[i*2], "%02x", lic_sha256[i]);
    }*/
    LOG(LOG_LVL_INFO, "sha256 :%s\r\n" , lic_sha256);

    if(0 != strcmp(lic_sha256, sha256_check->valuestring))
    {
        ret = -2;
        goto  __exit;
    }

    LOG(LOG_LVL_INFO, "uiid :%d\r\n" , uiid->valueint);
    LOG(LOG_LVL_INFO, "deviceid :%s\r\n" , p_xcrypt->colinkId);
    LOG(LOG_LVL_INFO, "apikey :%s\r\n" , p_xcrypt->colinkApikey);
    LOG(LOG_LVL_INFO, "sta_mac :%s\r\n" , sta_mac->valuestring);
    LOG(LOG_LVL_INFO, "sap_mac :%s\r\n" , sap_mac->valuestring);
    LOG(LOG_LVL_INFO, "device_model :%s\r\n" , p_xcrypt->colinkModel);

    memset(lic_cat, 0, 128);
    sprintf(lic_cat, "%s%s%s%s%s%d",  p_xcrypt->colinkId,
                                        p_xcrypt->colinkApikey,
                                        sta_mac->valuestring,
                                        sap_mac->valuestring,
                                        p_xcrypt->colinkModel,
                                        p_xcrypt->colinkUiid);
    p_xcrypt->sha256(lic_cat, lic_sha256);
    /*memset(lic_cat, 0, 128);
    for(i=0;i<32;i++) {
        sprintf(&lic_cat[i*2], "%02x", lic_sha256[i]);
    }*/

    //if(0 != strncmp((const char *)p_xcrypt->colinkModel, COLINK_TEST_MODEL, strlen(COLINK_TEST_MODEL)))
        //goto  __exit;
    ret = ln_kv_set((const char *)DEVICE_COLINK_ID, (void *)(p_xcrypt->colinkId), COLINK_ID_LEN);
    if(ret)
        goto  __exit;
    ret = ln_kv_set((const char *)DEVICE_COLINK_APIKEY, (void *)(p_xcrypt->colinkApikey), COLINK_APIKEY_LEN);
    if(ret)
        goto  __exit;
    ret = ln_kv_set((const char *)DEVICE_COLINK_MODEL, (void *)(p_xcrypt->colinkModel), COLINK_MODEL_LEN);
    if(ret)
        goto  __exit;
    ret = ln_kv_set((const char *)DEVICE_COLINK_UIID, (void *)(&p_xcrypt->colinkUiid), sizeof(int));
    if(ret)
        goto  __exit;
    ret = sysparam_sta_mac_update(sta_mac_addr);
    if(ret)
        goto  __exit;
    ret = sysparam_softap_mac_update(ap_mac_addr);
    if(ret)
        goto  __exit;
/*
    for(int i=0;i<6;i++) {
        sprintf(&p_xcrypt->colinkChipid[i*2], "%02x", sta_mac_addr[i]);
    }
    p_xcrypt->colinkChipid[12] = '\0';
    ret = ln_kv_set((const char *)DEVICE_COLINK_CHIPID, (void *)(p_xcrypt->colinkChipid), strlen(p_xcrypt->colinkChipid) + 1);
*/
__exit:
    if(0 == ret)
        ln_at_printf("AT+DATA_WRITE=OK\r\nSHA256=%s\r\n", lic_sha256);
    else if(-1 == ret)
        ln_at_printf("AT+DATA_WRITE=ERROR\r\nFAILED OPERATE: NON LICENSE FRAME\r\n");
    else if(-2 == ret)
        ln_at_printf("AT+DATA_WRITE=ERROR\r\nFAILED PARAM: FRAMER SHA256 CHECK MISMATCHING\r\n");
    else
        ln_at_printf("HARDWARE FAILED: STORAGE HARDWARE\r\n\r\n");

    OS_Free(lic_cat);
    OS_Free(data_payload);
    cJSON_Delete(json_root);
}

ln_at_err_t colink_at_set_license(uint8_t para_num, const char *name)
{
    LN_UNUSED(name);
    bool is_default = false;
    uint8_t para_index = 1;
    int len = 0;

    if(LN_AT_PSR_ERR_NONE != ln_at_parser_get_int_param(para_index++, &is_default, &len))
    {
        goto __exit;
    }

    if(!len) 
        goto __exit;

    ln_transfer_rcv_data_req(len, (void *)colink_set_license_rcv_cbk);

    ln_at_printf(">\r\n");
    return LN_AT_ERR_NONE;

__exit:
    ln_at_printf("AT+DATA_WRITE=ERROR\r\n");
    return LN_AT_ERR_COMMON;
}

ln_at_err_t colink_at_exec_del_license(const char *name)
{
    LN_UNUSED(name);
    int has_devid = ln_kv_has_key((const char *)DEVICE_COLINK_ID);
    int has_apikey = ln_kv_has_key((const char *)DEVICE_COLINK_APIKEY);
    int has_model = ln_kv_has_key((const char *)DEVICE_COLINK_MODEL);
    int has_uiid = ln_kv_has_key((const char *)DEVICE_COLINK_UIID);

    if(!has_devid || !has_apikey || !has_model || !has_uiid)
        goto __exit;

    ln_kv_del((const char *)DEVICE_COLINK_ID);
    ln_kv_del((const char *)DEVICE_COLINK_APIKEY);
    ln_kv_del((const char *)DEVICE_COLINK_MODEL);
    ln_kv_del((const char *)DEVICE_COLINK_UIID);

    ln_at_printf("AT+DATA_DELETE=OK\r\n");

    return LN_AT_ERR_NONE;

__exit:
    ln_at_printf("AT+DATA_DELETE=ERROR\r\n");
    return LN_AT_ERR_COMMON;
}

ln_at_err_t colink_at_get_wifi(const char *name)
{
    LN_UNUSED(name);
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();
    char ip_str[16] = {0};
    tcpip_ip_info_t  ip_info = {0};
    int8_t rssi = 127;
    int state = 1;

    if(p_fact->ip_got)
    {
        netdev_get_ip_info(netdev_get_active(), &ip_info);
        inet_ntop(AF_INET, &ip_info.ip, ip_str, sizeof(ip_str));
        rssi = p_fact->rssi;
        state = 3;
    }
    else
    {
        strcpy(ip_str, "0.0.0.0");
    }

    ln_at_printf("AT+WIFI=%d,%s,%d,%d\r\n", state, ip_str, rssi, p_fact->conn_time_count);

    return LN_AT_ERR_NONE;

__exit:
    ln_at_printf("AT+WIFI=ERROR\r\n");
    return LN_AT_ERR_COMMON;
}

ln_at_err_t colink_at_get_model(const char *name)
{
    LN_UNUSED(name);

    COLINK_XCRYPT_DRIVER_ADAPTER *p_xcrypt = get_colink_xcrypt_handle();

    if(!strlen(p_xcrypt->colinkModel))
        goto __exit;

    ln_at_printf("AT+MODEL=%s\r\n", p_xcrypt->colinkModel);

    return LN_AT_ERR_NONE;

__exit:
    ln_at_printf("AT+MODEL=ERROR\r\n");
    return LN_AT_ERR_COMMON;
}

ln_at_err_t colink_at_set_water_lamp(uint8_t para_num, const char *name)
{
    LN_UNUSED(name);
    bool is_default = false;
    uint8_t para_index = 1;
    int mode = 0;
    int ret = 0;

    if(LN_AT_PSR_ERR_NONE != ln_at_parser_get_int_param(para_index++, &is_default, &mode))
    {
        goto __exit;
    }

    if(mode)
        ret = get_colink_factory_test_handle()->waterlamp_init();
    else
        ret = get_colink_factory_test_handle()->waterlamp_deinit();

    if(ret)
        goto __exit;

    ln_at_printf("AT+WATER_LAMP=OK\r\n");
    return LN_AT_ERR_NONE;

__exit:
    ln_at_printf("AT+WATER_LAMP=ERROR\r\n");
    return LN_AT_ERR_COMMON;
}

ln_at_err_t colink_at_set_rssi_thd(uint8_t para_num, const char *name)
{
    LN_UNUSED(name);
    bool is_default = false;
    uint8_t para_index = 1;
    int thd = 0;
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact = get_colink_factory_test_handle();

    if(LN_AT_PSR_ERR_NONE != ln_at_parser_get_int_param(para_index++, &is_default, &thd))
    {
        goto __exit;
    }

    p_fact->rssi_thd = thd;

    ln_at_printf("AT+SET_RSSI=OK\r\n");
    return LN_AT_ERR_NONE;

__exit:
    ln_at_printf("AT+SET_RSSI=ERROR\r\n");
    return LN_AT_ERR_COMMON;
}

ln_at_err_t colink_at_set_txpower(uint8_t para_num, const char *name)
{
    LN_UNUSED(name);
    bool is_default = false;
    uint8_t para_index = 1;
    int tx_power = 0;

    if(LN_AT_PSR_ERR_NONE != ln_at_parser_get_int_param(para_index++, &is_default, &tx_power))
    {
        goto __exit;
    }

    //ln_at_printf("AT+SET_TXPWR=OK\r\n");
    //return LN_AT_ERR_NONE;

__exit:
    ln_at_printf("AT+SET_TXPWR=ERROR\r\n");
    return LN_AT_ERR_COMMON;
}

LN_AT_CMD_REG(FACTORY, NULL, NULL, NULL, colink_at_exec_factory_mode);
LN_AT_CMD_REG(RESTART, NULL, NULL, NULL, colink_at_exec_sys_rst);
LN_AT_CMD_REG(VER, colink_at_get_ver, NULL, NULL, NULL);
LN_AT_CMD_REG(BUILD, colink_at_get_build_time, NULL, NULL, NULL);
LN_AT_CMD_REG(CHIP_ID, colink_at_get_chip_id, NULL, NULL, NULL);
LN_AT_CMD_REG(DEV_ID, colink_at_get_dev_id, NULL, NULL, NULL);
LN_AT_CMD_REG(MAC, colink_at_get_mac, NULL, NULL, NULL);
LN_AT_CMD_REG(DATA_WRITE, NULL, colink_at_set_license, NULL, NULL);
LN_AT_CMD_REG(DATA_READ, colink_at_get_license, NULL, NULL, NULL);
LN_AT_CMD_REG(DATA_DELETE, NULL, NULL, NULL, colink_at_exec_del_license);
LN_AT_CMD_REG(WIFI, colink_at_get_wifi, NULL, NULL, NULL);
LN_AT_CMD_REG(MODEL, colink_at_get_model, NULL, NULL, NULL);
LN_AT_CMD_REG(WATER_LAMP, NULL, colink_at_set_water_lamp, NULL, NULL);
LN_AT_CMD_REG(SET_RSSI, NULL, colink_at_set_rssi_thd, NULL, NULL);
LN_AT_CMD_REG(SET_TXPWR, NULL, colink_at_set_txpower, NULL, NULL);

//#include "esp_common.h"
#include "FreeRTOS.h"
#include "task.h"
#include "colink_profile.h"
#include "colink_define.h"
#include "colink_network.h"
#include "colink_setting.h"
#include "lwip/sockets.h"
#include "lwip/dns.h"
#include "lwip/netdb.h"
#include "colink_profile.h"
#include "colink_global.h"
#include "colink_upgrade.h"
#include "colink_link.h"
#include "colink_sysadapter.h"
#include "colink_wifi_driver_port.h"
#include "colink_light_control.h"
#include "colink_plug_control.h"
#include "colink_remote_control.h"
#include "coolkit_light.h"
#include "colink_json_parse.h"
#include "colink_light_timer.h"

#include "ln_kv_api.h"

#include "usr_app.h"
#include "usr_ctrl.h"

static int g_colink_net_status = DEVICE_OFFLINE;

static void colinkSendUpdateCB(int32_t error_code, uint32_t d_seq)
{
    os_printf("colinkSendUpdateCB [%d]\r\n", error_code);

    return;
}

static void colinkRecvUpdate(char* data)
{
    os_printf("colinkRecvUpdate\r\n");

    if(colinkGetUpgradeState())
        return;
    colink_cmd_json_parse(data, NULL, COLINK_APP_CMD_NET_UPDATE);
}

static void colinkRecvUpdateWithSeq(char* data, char* sequence)
{
    os_printf("colinkRecvUpdateWithSeq %s\r\n", data);
}

static int32_t colinkRecvtypeWithSeq(char* data, char* sequence)
{
    os_printf("colinkRecvtypeWithSeq %s\r\n", data);

    return 0;
}

static void colinkNotifyDevStatus(int32_t status)
{
    os_printf("colinkNotifyDevStatus %d\r\n", status);

    g_colink_net_status = status;

    if (status == DEVICE_BE_DELETED)
    {
        get_colink_mcu_handle()->reset_factory();
    }
    else if(status == DEVICE_ONLINE)
    {
#if 0
        char *fw_ver = NULL;
        char *startup = NULL;
        char *pluses = NULL;
        char *sledOnline = NULL;
        char *switches = NULL;
        char *uiActive = NULL;

        colink_cmd_json_packet("switches", &switches);
        if(switches)
        {
            colinkSendUpdate(switches);
            OS_Free(switches);
        }

        //send software version
        colink_cmd_json_packet("fwVersion", &fw_ver);
        if(fw_ver)
        {
            colinkSendUpdate(fw_ver);
            OS_Free(fw_ver);
        }

        colink_cmd_json_packet("configure", &startup);
        if(startup)
        {
            colinkSendUpdate(startup);
            OS_Free(startup);
        }

        colink_cmd_json_packet("pluses", &pluses);
        if(pluses)
        {
            colinkSendUpdate(pluses);
            OS_Free(pluses);
        }

        colink_cmd_json_packet("sledOnline", &sledOnline);
        if(sledOnline)
        {
            colinkSendUpdate(sledOnline);
            OS_Free(sledOnline);
        }

        colink_cmd_json_packet("uiActive", &uiActive);
        if(uiActive)
        {
            colinkSendUpdate(uiActive);
            OS_Free(uiActive);
        }
#else
        char *info = NULL;
        colink_cmd_json_packet("mdns", &info);
        if(info)
        {
            colinkSendUpdate(info);
            OS_Free(info);
        }
#endif
        {
            //char query_time[] = "{\"action\":\"query\",\"params\":[\"TZ\", \"timers\"]}";
            //char query_time[] = "[\"TZ\", \"timers\"]";
            char query_time[] = "[\"TZ\"]";
            colinkSendQuery(query_time);
        }
        colinkSendUTCRequest();
        colink_remote_msg_send(COLINK_REMOTE_MSG_IND_APP, NULL, 0);

        if(colink_plug_get_info()->plug_has_open())
            colink_light_set_mode(COLINK_LIGHT_MODE_PLUG_ON);
        else
            colink_light_set_mode(COLINK_LIGHT_MODE_PLUG_OFF);
    }
    else if(status == DEVICE_OFFLINE)
    {
        //get_colink_mcu_handle()->cloud_indicate_led_off();
        if(get_colink_wifi_handle()->bGetIpSuc)
            colink_light_set_mode(COLINK_LIGHT_MODE_NO_SERVER);
        else
            colink_light_set_mode(COLINK_LIGHT_MODE_NO_WIFI);
    }
}

static void colinkRecvPowerDataGetCmd(char *data, char *seq)
{
    os_printf("colinkRecvPowerDataGetCmd seq=%s\r\n", seq);
    colink_cmd_json_parse(data, seq, COLINK_APP_CMD_NET_PWR_GET);
}

static void colinkSendUTCRequestCB(int32_t error_code, char utc_str[])
{
	if (error_code != COLINK_REQ_RESULT_NO_ERROR)
	{
		Log_e("error code: %d", error_code);
		return;
	}
	
	Log_i("UTC: %s", utc_str);
	//get_colink_mcu_handle()->updat_timep(utc_str);
}

static void colinkSendQueryCB(int32_t error_code, char *params)
{
    os_printf("colinkSendQueryCB \r\n");
    colink_cmd_json_parse(params, NULL, COLINK_APP_CMD_NET_UPDATE);
}

static void colinkRecvResetDispatchRequest(char *dispatchUrl, uint16_t dispatchPort)
{
    os_printf("colinkRecvResetDispatchRequest\r\n");
}
static void colinkRecvResetDispatchRegionRequest(char *region)
{
    os_printf("colinkRecvResetDispatchRegionRequest\r\n");
}
static void colinkNotifyDevEvent(int32_t event)
{
    os_printf("colinkNotifyDevEvent\r\n");
}

static void colinkProcessTask(void* pData)
{
    int ret = 0;
    size_t r_len = 0;
    ColinkDev *dev_data = NULL;
    ColinkEvent ev;
    ColinkLinkInfo colinkInfoCopy;

//  uint32_t colink_status=0;

    os_printf("colinkProcessTask\r\n");

    coLinkSetDeviceMode(DEVICE_MODE_WORK_NORMAL);

    dev_data = (ColinkDev *)OS_Malloc(sizeof(ColinkDev));

    if(dev_data == NULL)
    {
        os_printf("os_malloc err\r\n");
        OS_Free(dev_data);
        vTaskDelete(NULL);
        return ;
    }

    ev.colinkRecvUpdateCb = colinkRecvUpdate;
    ev.colinkRecvUpdateWithSeqCb = colinkRecvUpdateWithSeq;
    ev.colinkRecvtypeWithSeqCb = colinkRecvtypeWithSeq;
    ev.colinkNotifyDevStatusCb = colinkNotifyDevStatus;
    ev.colinkRecvPowerDataGetCmdCb = colinkRecvPowerDataGetCmd;
    ev.colinkUpgradeRequestCb = colinkUpgradeRequest;/**< 升级通知的回调 */
    ev.colinkSendUpdateCb = colinkSendUpdateCB;
    ev.colinkSendUTCRequestCb = colinkSendUTCRequestCB;
    ev.colinkSendQueryCb = colinkSendQueryCB;
    ev.colinkRecvResetDispatchRequestCb = colinkRecvResetDispatchRequest;
    ev.colinkRecvResetDispatchRegionRequestCb = colinkRecvResetDispatchRegionRequest;
    ev.colinkNotifyDevEventCb = colinkNotifyDevEvent;

#if 1
    if (KV_ERR_NONE != ln_kv_get((const char *)DEVICE_CONFIG_PARA, (void *)(&colinkInfoCopy), sizeof(colinkInfoCopy), &r_len)) {
        os_printf("ln_kv_get DEVICE_CONFIG_PARA error\r\n");
        OS_Free(dev_data);
        vTaskDelete(NULL);
        return ;
    }
#else
	strcpy(colinkInfoCopy.distor_domain, "cn-dispd.coolkit.cn");
	colinkInfoCopy.distor_port = 443;
#endif
    strcpy(dev_data->deviceid, (char *)get_colink_xcrypt_handle()->colinkId);
    strcpy(dev_data->apikey, (char *)get_colink_xcrypt_handle()->colinkApikey);
    strcpy(dev_data->model, (char *)get_colink_xcrypt_handle()->colinkModel);

    //chipid此处随便填充一个就行了
    strcpy(dev_data->chipid, (char *)get_colink_xcrypt_handle()->colinkChipid);
    strcpy(dev_data->version, COLINK_FW_VERSION);
    dev_data->dev_type = COLINK_SINGLE;
    dev_data->temporary_server_enable = false;

    dev_data->ssl_enable = true;
    dev_data->distor_port = colinkInfoCopy.distor_port;
    dev_data->server_res_timeout = 8000;

    // 若不加ssl并且在测试环境下，请使用testapiproxy.coolkit.cc这个域名
    // strcpy(dev_data->distor_domain, "testapiproxy.coolkit.cc");
    strcpy(dev_data->distor_domain, colinkInfoCopy.distor_domain);

    os_printf("domain: %s\r\n", dev_data->distor_domain);
    os_printf("port: %d\r\n", dev_data->distor_port);

    dev_data->auto_replay_errorcode = true;

    ret = colinkInit(dev_data, &ev);
    os_printf("colinkInit ret=%d\r\n", ret);

    OS_Free(dev_data);

    while(1)
    {
        ret = colinkProcess();
        if(ret)
        {
            os_printf("colinkProcess ret=%d\r\n", ret);
        }

        vTaskDelay(50 / portTICK_RATE_MS);
    }

    vTaskDelete(NULL);
}

void colinkProcessStart(void)
{
    xTaskCreate(colinkProcessTask, "colinkProcessTask", 1024*7, NULL, 4, NULL);
}

int colinkGetNetStatus(void)
{
    return g_colink_net_status;
}


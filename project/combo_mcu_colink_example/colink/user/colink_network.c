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
//#include "coolkit_light.h"
#include "colink_net_proto.h"
#include "colink_light_timer.h"
#include "colink_uart_driver.h"
#include "colink_mcu_driver_port.h"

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
    colink_cmd_json_parse(data, COLINK_CMD_SRC_NET_UPD);
}

static void colinkRecvUpdateWithSeq(char* data, char* sequence)
{
    os_printf("colinkRecvUpdateWithSeq\r\n");
}
static void colinkRecvtypeWithSeq(char* data, char* sequence)
{
    os_printf("colinkRecvtypeWithSeq\r\n");
}

static void colinkNotifyDevStatus(int32_t status)
{
    os_printf("colinkNotifyDevStatus %d\r\n", status);
    serial_attribute_t attrs;
    uint8_t attr_count = 1;

    g_colink_net_status = status;

    if (status == DEVICE_BE_DELETED)
    {
        attrs.attr_id = ATTR_DELETE_DEVICE;
        attrs.param_len = 0x00;
        colink_uart_send_set_attrs(&attrs, attr_count, COLINK_CMD_SRC_NET_UPD);
        get_colink_mcu_handle()->reset_factory();
    }
    else if(status == DEVICE_ONLINE)
    {
        char *update = NULL;

        attrs.attr_id = ATTR_NETWORK_STATE;
        attrs.param_len = 0x01;
        attrs.param[0] = 0x01;
        colink_uart_send_set_attrs(&attrs, attr_count, COLINK_CMD_SRC_NET_UPD);

        colink_cmd_json_packet("capabilities", &update);
        if(update)
        {
            colinkSendUpdate(update);
            OS_Free(update);
        }

        colink_cmd_json_packet("status", &update);
        if(update)
        {
            colinkSendUpdate(update);
            OS_Free(update);
        }
        {
            char query_time[] = "[\"TZ\"]";
            colinkSendQuery(query_time);
        }
        colinkSendUTCRequest();
    }
    else if(status == DEVICE_OFFLINE)
    {
        attrs.attr_id = ATTR_NETWORK_STATE;
        attrs.param_len = 0x01;
        attrs.param[0] = 0x02;
        colink_uart_send_set_attrs(&attrs, attr_count, COLINK_CMD_SRC_NET_UPD);
        //get_colink_mcu_handle()->cloud_indicate_led_off();
    }
}

static void colinkRecvPowerDataGetCmd(char *data, char *seq)
{
    os_printf("colinkRecvPowerDataGetCmd\r\n");
}

static void colinkSendUTCRequestCB(int32_t error_code, char utc_str[])
{
	if (error_code != COLINK_REQ_RESULT_NO_ERROR)
	{
		Log_e("error code: %d", error_code);
		return;
	}
	
	Log_i("UTC: %s", utc_str);
	get_colink_mcu_handle()->updat_timep(utc_str);
}

static void colinkSendQueryCB(int32_t error_code, char *params)
{
    os_printf("colinkSendQueryCB\r\n");
    colink_cmd_json_parse(params, COLINK_CMD_SRC_NET_UPD);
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


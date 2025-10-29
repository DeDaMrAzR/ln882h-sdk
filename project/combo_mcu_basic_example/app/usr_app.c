#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "utils/system_parameter.h"
#include "utils/ln_psk_calc.h"
#include "utils/power_mgmt/ln_pm.h"
#include "utils/sysparam_factory_setting.h"
#include "wifi.h"
#include "wifi_port.h"
#include "netif/ethernetif.h"
#include "wifi_manager.h"
#include "lwip/tcpip.h"
#include "drv_adc_measure.h"
#include "hal/hal_adc.h"
#include "ln_nvds.h"
#include "ln_wifi_err.h"
#include "ln_misc.h"
#include "ln882h.h"
#include "hal/hal_flash.h"

#include "rwip_config.h"
#include "llm_int.h"

#include "ln_ble_gap.h"
#include "ln_ble_gatt.h"
#include "usr_app.h"
#include "usr_ble_app.h"

#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "lwip/dns.h"

static OS_Thread_t g_usr_app_thread;
#define USR_APP_TASK_STACK_SIZE   6*256 //Byte

#define WIFI_TEMP_CALIBRATE             1//1

#if (LWIP_DHCP == 0)
    #define LOCAL_STATIC_IP_ADDR "192.168.1.123"
    #define LOCAL_STATIC_GW_ADDR "192.168.1.1"
    #define LOCAL_STATIC_NM_ADDR "255.255.255.0"
#endif

#if WIFI_TEMP_CALIBRATE
static OS_Thread_t g_temp_cal_thread;
#define TEMP_APP_TASK_STACK_SIZE   4*256 //Byte
#endif

/* declaration */
static void wifi_init_ap(void);
static void wifi_init_sta(void);
static void usr_app_task_entry(void *params);
static void temp_cal_app_task_entry(void *params);

static uint8_t mac_addr[6]        = {0x00, 0x50, 0xC2, 0x5E, 0xAA, 0xDA};
static uint8_t psk_value[40]      = {0x0};

#define DEFAULT_SSID_PREFIX   "LN_WiFi-"
char g_softap_ssid[SSID_MAX_LEN]    = DEFAULT_SSID_PREFIX;
char g_softap_pwd[PASSWORD_MAX_LEN] = "12345678";

wifi_sta_connect_t connect = {
    .ssid    = "TL_WR741N_7F84",
    .pwd     = "12345678901234567890123456",
    .bssid   = NULL,
    .psk_value = NULL,
};

wifi_scan_cfg_t scan_cfg = {
        .channel   = 0,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time = 20,
};

wifi_softap_cfg_t ap_cfg = {
    .ssid            = g_softap_ssid,
    .pwd             = g_softap_pwd,
    .bssid           = mac_addr,
    .ext_cfg = {
        .channel         = 6,
        .authmode        = WIFI_AUTH_WPA2_PSK,//WIFI_AUTH_OPEN,
        .ssid_hidden     = 0,
        .beacon_interval = 100,
        .psk_value = NULL,
    }
};

static uint32_t djb_hash_hexdata(const char *input, uint32_t len)
{
    uint32_t hash = 5381;
    int c = *input;

    for (uint32_t i = 0; i < len; i++)
    {
        hash = ((hash << 5) + hash) + c; /* hash * 33 + c */
        input++;
        c = *input;
    }
    return hash;
}

static void chip_uuid_generate_mac(uint8_t mac[6])
{
    uint8_t chip_uid[16] = {0};
    uint32_t hash = 0;
    hal_flash_read_unique_id(chip_uid);
    hash = djb_hash_hexdata((const char *)chip_uid, sizeof(chip_uid));
    mac[0] = 0x00;
    mac[1] = 0x50;
    mac[2] = (uint8_t)((hash) & 0xFF);
    mac[3] = (uint8_t)((hash >> 8) & 0xFF);
    mac[4] = (uint8_t)((hash >> 16) & 0xFF);
    mac[5] = (uint8_t)((hash >> 24) & 0xFF);
}

static void wifi_scan_complete_cb(void * arg)
{
    LN_UNUSED(arg);

    ln_list_t *list;
    uint8_t node_count = 0;
    ap_info_node_t *pnode;

    wifi_manager_ap_list_update_enable(LN_FALSE);

    // 1.get ap info list.
    wifi_manager_get_ap_list(&list, &node_count);

    // 2.print all ap info in the list.
    LN_LIST_FOR_EACH_ENTRY(pnode, ap_info_node_t, list,list)
    {
        uint8_t * mac = (uint8_t*)pnode->info.bssid;
        ap_info_t *ap_info = &pnode->info;

        LOG(LOG_LVL_INFO, "\tCH=%2d,RSSI= %3d,", ap_info->channel, ap_info->rssi);
        LOG(LOG_LVL_INFO, "BSSID:[%02X:%02X:%02X:%02X:%02X:%02X],SSID:\"%s\"\r\n", \
                           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], ap_info->ssid);
    }

    wifi_manager_ap_list_update_enable(LN_TRUE);
}

static void wifi_init_sta(void)
{
    //1. generate mac
    //ln_generate_random_mac(mac_addr);
    chip_uuid_generate_mac(mac_addr);
    sysparam_sta_mac_update((const uint8_t *)mac_addr);

    //2. net device(lwip)
    netdev_set_mac_addr(NETIF_IDX_STA, mac_addr);
    netdev_set_active(NETIF_IDX_STA);
    sysparam_sta_mac_update((const uint8_t *)mac_addr);

    // static ip address
    {
        #if (LWIP_DHCP == 0)
            tcpip_ip_info_t  ip_info;
            ip_info.ip.addr      = ipaddr_addr((const char *)LOCAL_STATIC_IP_ADDR);
            ip_info.gw.addr      = ipaddr_addr((const char *)LOCAL_STATIC_GW_ADDR);
            ip_info.netmask.addr = ipaddr_addr((const char *)LOCAL_STATIC_NM_ADDR);
            netdev_set_ip_info(NETIF_IDX_STA, &ip_info);
        #endif
    }

    //3. wifi start
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_SCAN_COMPLETE, &wifi_scan_complete_cb);

    if(WIFI_ERR_NONE != wifi_sta_start(mac_addr, WIFI_NO_POWERSAVE)){
        LOG(LOG_LVL_ERROR, "[%s]wifi sta start filed!!!\r\n", __func__);
    }

    connect.psk_value = NULL;
    if (strlen(connect.pwd) != 0) {
        if (0 == ln_psk_calc(connect.ssid, connect.pwd, psk_value, sizeof (psk_value))) {
            connect.psk_value = psk_value;
            hexdump(LOG_LVL_INFO, "psk value ", psk_value, sizeof(psk_value));
        }
    }

    //4. wifi sta connect
    wifi_sta_connect(&connect, &scan_cfg);
}

static void ap_startup_cb(void * arg)
{
    netdev_set_state(NETIF_IDX_AP, NETDEV_UP);
}

static void wifi_init_ap(void)
{
    tcpip_ip_info_t  ip_info;
    server_config_t  server_config;

    ip_info.ip.addr      = ipaddr_addr((const char *)"192.168.4.1");
    ip_info.gw.addr      = ipaddr_addr((const char *)"192.168.4.1");
    ip_info.netmask.addr = ipaddr_addr((const char *)"255.255.255.0");

    server_config.server.addr   = ip_info.ip.addr;
    server_config.port          = 67;
    server_config.lease         = 2880;
    server_config.renew         = 2880;
    server_config.ip_start.addr = ipaddr_addr((const char *)"192.168.4.100");
    server_config.ip_end.addr   = ipaddr_addr((const char *)"192.168.4.150");
    server_config.client_max    = 3;
    dhcpd_curr_config_set(&server_config);

    //1. generate mac
    //ln_generate_random_mac(mac_addr);
    chip_uuid_generate_mac(mac_addr);
    sysparam_softap_mac_update((const uint8_t *)mac_addr);

    //2. net device(lwip).
    netdev_set_mac_addr(NETIF_IDX_AP, mac_addr);
    netdev_set_ip_info(NETIF_IDX_AP, &ip_info);
    netdev_set_active(NETIF_IDX_AP);
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_SOFTAP_STARTUP, &ap_startup_cb);

    snprintf(&g_softap_ssid[strlen(DEFAULT_SSID_PREFIX)], 5, "%02X%02X", mac_addr[4],mac_addr[5]);
    ap_cfg.ext_cfg.psk_value = NULL;
    if ((strlen(ap_cfg.pwd) != 0) &&
        (ap_cfg.ext_cfg.authmode != WIFI_AUTH_OPEN) &&
        (ap_cfg.ext_cfg.authmode != WIFI_AUTH_WEP)) {
        memset(psk_value, 0, sizeof(psk_value));
        if (0 == ln_psk_calc(ap_cfg.ssid, ap_cfg.pwd, psk_value, sizeof (psk_value))) {
            ap_cfg.ext_cfg.psk_value = psk_value;
            hexdump(LOG_LVL_INFO, "psk value ", psk_value, sizeof(psk_value));
        }
    }

    //3. wifi softAP start
    LOG(LOG_LVL_INFO, "softAP ssid:%s,pwd:%s\r\n", g_softap_ssid, g_softap_pwd);
    if(WIFI_ERR_NONE !=  wifi_softap_start(&ap_cfg)){
        LOG(LOG_LVL_ERROR, "[%s, %d]wifi_start() fail.\r\n", __func__, __LINE__);
    }
}


#include "lte_at.h"
#include "lte_eth_api.h"
#include "sfdt.h"
void lwip_set_dns_servers(void) {
    // 配置公共DNS服务器（优先使用国内可用的）
    ip_addr_t dns_server1, dns_server2;
    IP4_ADDR(&dns_server1, 114, 114, 114, 114);  // 国内DNS，稳定性高
    IP4_ADDR(&dns_server2, 8, 8, 8, 8);          // 谷歌DNS，备用

    // 设置DNS服务器（覆盖原有无效配置）
    dns_setserver(0, &dns_server1);  // 首选DNS
    dns_setserver(1, &dns_server2);  // 备用DNS
}
void lte_4g_init(void)
{
    //1. generate mac
    //ln_generate_random_mac(mac_addr);
    chip_uuid_generate_mac(mac_addr);
    sysparam_sta_mac_update((const uint8_t *)mac_addr);

    //2. net device(lwip)
    netdev_set_mac_addr(NETIF_IDX_LTE, mac_addr);
    netdev_set_active(NETIF_IDX_LTE);
    sysparam_sta_mac_update((const uint8_t *)mac_addr);

    // static ip address
    tcpip_ip_info_t  ip_info;
    ip_info.ip.addr      = ipaddr_addr((const char *)"192.168.10.2");
    ip_info.gw.addr      = ipaddr_addr((const char *)"192.168.10.1");
    ip_info.netmask.addr = ipaddr_addr((const char *)"255.255.255.0");
    netdev_set_ip_info(NETIF_IDX_LTE, &ip_info);

    lte_eth_start();
    while(!getLteNetworkStatus()){
        LOG(LOG_LVL_INFO,"4G network is connecting...\r\n");
        OS_MsDelay(5000);
    }
    SFDT_ethernetStart();
    netdev_set_state(NETIF_IDX_LTE, NETDEV_UP);
    lwip_set_dns_servers();
}

char* sendData="012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789ABCD012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789ABCD";
#define REV_BUF_SIZE 1024*3
char revbuf[REV_BUF_SIZE]={0};
void net_test(void)
{
	while(1){
		if(netdev_get_link_state(NETIF_IDX_LTE) != NETDEV_UP)
			continue;

		struct addrinfo  *server_res = NULL;  // 初始化为NULL，避免野指针
		struct addrinfo   _hints;
		int32_t sockfd = -1;
		const char   serverip[] = "tcpserver.doiot.cn";  // 用const修饰常量，避免意外修改
		const char   serverport[] = "5000";
		int ret = -1;  // 统一存储系统调用返回值，便于调试

		// 1. 初始化hints：明确指定IPv4，避免地址族不匹配
		memset(&_hints, 0, sizeof(_hints));
		_hints.ai_family = AF_INET;         // 强制使用IPv4，与后续socket(AF_INET)一致
		_hints.ai_socktype = SOCK_STREAM;   // TCP流套接字
		_hints.ai_protocol = IPPROTO_TCP;   // 明确TCP协议

		// 2. 解析地址：失败则终止流程，避免空指针
		ret = getaddrinfo(serverip, serverport, &_hints, &server_res);
		if (ret != 0) {
			LOG(LOG_LVL_INFO, "TCP connect: getaddrinfo failed (err=%d)\n", ret);
			goto END;  // 直接跳转到END，释放资源并终止
		}else{
			LOG(LOG_LVL_INFO, "getaddrinfo success\n");
		}

		// 3. 创建socket：失败则终止
		sockfd = socket(AF_INET, SOCK_STREAM, 0);
		if (sockfd < 0) {
			LOG(LOG_LVL_INFO, "socket create error (errno=%d)\n", errno);
			goto FREE_ADDRINFO;  // 先释放server_res，再终止
		}

		// 4. 建立连接：失败则关闭socket并终止
		ret = connect(sockfd, (struct sockaddr *)server_res->ai_addr, server_res->ai_addrlen);
		if (ret < 0 && errno != EINPROGRESS) {  // EINPROGRESS是非阻塞连接的正常状态
			LOG(LOG_LVL_INFO, "socket connect fail (errno=%d)\n", errno);
			goto CLOSE_SOCKET;  // 先关闭socket，再释放资源
		}
		LOG(LOG_LVL_INFO, "TCP connect success\n");  // 新增连接成功日志，便于排查

		// 5. 发送初始数据：处理send返回值
		ret = send(sockfd, sendData, strlen(sendData), 0);  // 注意："123456789"长度是9，不是10（不含'\0'）
		if (ret < 0) {
			LOG(LOG_LVL_INFO, "send initial data fail (errno=%d)\n", errno);
			goto CLOSE_SOCKET;
		}
		LOG(LOG_LVL_INFO, "TCP send:%d, %s.\r\n",strlen(sendData), sendData);
		
		// 6. 接收初始数据：处理recv返回值
		memset(revbuf, 0, REV_BUF_SIZE);
		OS_MsDelay(1000);
		ret = recv(sockfd, revbuf, REV_BUF_SIZE - 1, 0);  // 留1字节存'\0'，避免字符串溢出
		if (ret < 0) {
			LOG(LOG_LVL_INFO, "recv initial data fail (errno=%d)\n", errno);
			goto CLOSE_SOCKET;
		} else if (ret == 0) {
			LOG(LOG_LVL_INFO, "recv: peer closed connection\n");
			goto CLOSE_SOCKET;
		}
		LOG(LOG_LVL_INFO, "TCP recv:%d, %s.\r\n",strlen(revbuf), revbuf);

		// 7. 循环发送+接收：同样处理send/recv返回值
		for (size_t i = 0; i < 3; i++) {
			memset(revbuf, 0, REV_BUF_SIZE);
			OS_MsDelay(6000);

			// 发送"hello"（长度5，不含'\0'）
			ret = send(sockfd, "hello", 5, 0);
			if (ret < 0) {
				LOG(LOG_LVL_INFO, "send hello(%d) fail (errno=%d)\r\n", i, errno);
				goto CLOSE_SOCKET;
			}
			LOG(LOG_LVL_INFO, "TCP send hello(%d).  \r\n", i);
			// 接收响应
			ret = recv(sockfd, revbuf, REV_BUF_SIZE - 1, 0);
			if (ret < 0) {
			LOG(LOG_LVL_INFO, "recv hello(%d) fail (errno=%d)\r\n", i, errno);
				goto CLOSE_SOCKET;
			} else if (ret == 0) {
				LOG(LOG_LVL_INFO, "recv hello(%d): peer closed connection\r\n", i);
				goto CLOSE_SOCKET;
			}
			LOG(LOG_LVL_INFO, "TCP recv hello(%d): %s  \r\n", i, revbuf);
		}

		// 资源释放与流程终止的统一出口（避免重复代码）
		CLOSE_SOCKET:
			close(sockfd);  // 关闭socket
		FREE_ADDRINFO:
			freeaddrinfo(server_res);  // 释放getaddrinfo分配的内存，避免泄漏
		END:
			LOG(LOG_LVL_INFO, "network test end\n");
			LOG(LOG_LVL_INFO,"Running...\n");
			LOG(LOG_LVL_INFO, "[APP] Free Heap: %d\r\n", OS_GetFreeHeapSize());
			OS_MsDelay(10000);
	}
}
static void usr_app_task_entry(void *params)
{
    LN_UNUSED(params);

    // wifi_manager_init();

    // wifi_init_sta();
    // wifi_init_ap();


//    while (!netdev_got_ip()) {
//        OS_MsDelay(1000);
//    }
	SFDT_masterInit();
	lte_4g_init();
	
    while(1)
    {
		net_test();
        //OS_MsDelay(1000);
    }
}

static void temp_cal_app_task_entry(void *params)
{
    LN_UNUSED(params);

    int8_t cap_comp = 0;
    uint16_t adc_val = 0;
    int16_t curr_adc = 0;
    uint8_t cnt = 0;

    if (NVDS_ERR_OK == ln_nvds_get_xtal_comp_val((uint8_t *)&cap_comp)) {
        if ((uint8_t)cap_comp == 0xFF) {
            cap_comp = 0;
        }
    }

    drv_adc_init();

    wifi_temp_cal_init(drv_adc_read(ADC_CH0), cap_comp);

    while (1)
    {
        OS_MsDelay(1000);

        adc_val = drv_adc_read(ADC_CH0);
        wifi_do_temp_cal_period(adc_val);

        curr_adc = (adc_val & 0xFFF);

        cnt++;
        if ((cnt % 60) == 0) {
            LOG(LOG_LVL_INFO, "adc raw: %4d, temp_IC: %4d\r\n", curr_adc, (int16_t)(25 + (curr_adc - 770) / 2.54f));
            LOG(LOG_LVL_INFO, "Total:%d; Free:%ld;\r\n",  OS_HeapSizeGet(), OS_GetFreeHeapSize());
        }
    }
}

void creat_usr_app_task(void)
{
    ln_pm_sleep_mode_set(ACTIVE);
    ln_pm_always_clk_disable_select(CLK_G_AES);

    if(OS_OK != OS_ThreadCreate(&g_usr_app_thread, "WifiUsrAPP", usr_app_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, USR_APP_TASK_STACK_SIZE)) {
        LN_ASSERT(1);
    }

    ble_creat_usr_app_task();

#if  WIFI_TEMP_CALIBRATE
    if(OS_OK != OS_ThreadCreate(&g_temp_cal_thread, "TempAPP", temp_cal_app_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, TEMP_APP_TASK_STACK_SIZE)) {
        LN_ASSERT(1);
    }
#endif

    /* print sdk version */
    {
        LOG(LOG_LVL_INFO, "LN882H SDK Ver: %s [build time:%s][0x%08x]\r\n",
                LN882H_SDK_VERSION_STRING, LN882H_SDK_BUILD_DATE_TIME, LN882H_SDK_VERSION);
    }
}

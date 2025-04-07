#include <string.h>
#include <stdio.h>

#include "lwip/sys.h"
#include "lwip/def.h"
#include "lwip/apps/httpd.h"
#include "wifi.h"

#include "app_web_server.h"
#include "app_ap_dns.h"
#include "utils/debug/log.h"

#include "wifi_manager.h"
#include <lwip/sockets.h>
#include "lwip/inet.h"

#include "dhcpd_api.h"
#include "dhcpd.h"
#include "wifi_port.h"
#include "dhcpd.h"
#include "ln_at.h"
#include "ln_nvds.h"

#include "utils/debug/ln_assert.h"
#include "wifi_port.h"
#include "netif/ethernetif.h"
#include "utils/system_parameter.h"
#include "utils/ln_misc.h"

#define HTTP_MAX_AP_INFO_ITEMS      20
#define LN_AP_PORTAL_ENABLE         (0)

#define SOFTAP_MAC_ADDR0          (0x00)
#define SOFTAP_MAC_ADDR1          (0x50)
#define SOFTAP_MAC_ADDR2          (0xC2)
#define SOFTAP_MAC_ADDR3          (0x5E)
#define SOFTAP_MAC_ADDR4          (0x10)
#define SOFTAP_MAC_ADDR5          (0x99)

typedef struct {
    ap_info_t       ap_list[HTTP_MAX_AP_INFO_ITEMS];
    uint8_t         ap_list_count;
    char            parse_ssid[40];
    char            parse_password[64];
    int             net_config_timeout;
    int             web_svr_en;

    OS_Thread_t     dns_server_thread;
    OS_Thread_t     thread;
    OS_Thread_t     scan_thread;
    OS_Semaphore_t  ap_scan_sem;
    OS_Semaphore_t  s_ipGot;
    OS_Mutex_t      mutex;
    OS_Timer_t      net_config_timer;
    OS_Queue_t      msg_queue;
} app_web_server_t;

const char * sta_net_cofig(int iIndex, int iNumParams, char *pcParam[], char *pcValue[]);

static app_web_server_t g_web_svr = {0};
static char net_cfg_result[32] ="-";
const char index_page_name[] = "/index.shtml";
const char result_page_name[] = "/result.html";

//const char ul_list[] = "<li data-value=\"NETGEAR\">NETGEAR</li>";

static int app_web_svr_deinit(void);
static int app_web_svr_init(void);

const tCGI ln_cgi_handler[] = {
    //  file name   function called
    {"/netcfg.cgi",   sta_net_cofig},
};

#if LN_AP_PORTAL_ENABLE

/* pitfall: DNS req not use 0x2e as dot, cannot use strstr to check directly */
void ln_fmt_dns_str(u8_t *fmtstr, u8_t *data)
{
    u16_t i, len=strlen((char *)data);
    for(i=0; (i<len) && (i<128); i++) {
        if (data[i]<=0x0F)
            fmtstr[i] = 0x2E; // '.'
        else
            fmtstr[i] = data[i];
    }
    fmtstr[i] =0;
}

static void dns_svr_handling(u32_t client_ip, u8_t *data, u16_t data_len)
{
#if 1
    return;
#else
#define REQ_NAME_OFFSET 13
    u8_t redir_state;
    u8_t tmp_dnsstr[128] = {0};

    if (data_len <=REQ_NAME_OFFSET)
        return;

    if (!g_popup_enable) {
        goto __resp;
    }

    ln_fmt_dns_str(tmp_dnsstr, data+REQ_NAME_OFFSET);

    if (strlen((const char*)g_redir_url_host)) {
        if (strstr(tmp_dnsstr, g_redir_url_host)) {
            LWIP_DEBUGF(HTTP_REDIR_DEBUG, ("\n detect DNS req: %s\n", g_redir_url_host));
            set_http_redir_state(client_ip, HTTP_REDIR_FOUND);
            goto __resp;
        }
    }

    redir_state = get_http_redir_state(client_ip);
    if (redir_state != HTTP_REDIR_DONE) {
        //return; // if need block DNS resolve during popup period, return here; otherwise, comment this return
        if (strstr(tmp_dnsstr, (u8_t *)"www.msftconnecttest.com") ||
          strstr(tmp_dnsstr, (u8_t *)"googleapis.com") ||
          strstr(tmp_dnsstr, (u8_t *)"google.com") ||
          strstr(tmp_dnsstr, (u8_t *)"microsoft.com") ||
          strstr(tmp_dnsstr, (u8_t *)"msftncsi.com") ||
          strstr(tmp_dnsstr, (u8_t *)"msn.com") ||
          strstr(tmp_dnsstr, (u8_t *)"msn.cn") ||
          strstr(tmp_dnsstr, (u8_t *)"connectivitycheck.gstatic.com")) {
            LWIP_DEBUGF(HTTP_REDIR_DEBUG, ("\n detect DNS req: %s\n", tmp_dnsstr));
            return;
        }
    }

    if (HTTP_REDIR_INIT == redir_state)
        return;

__resp:
    data[3] |= 0x2;
    data[data_len-2] =1;
    LWIP_DEBUGF(HTTP_REDIR_DEBUG, ("\n reject DNS req\n"));
#endif
}

static void dns_server_task_entry(void *params)
{
    LWIP_UNUSED_ARG(params);

    int         sock = -1;
    char        recv_data[500];
    int         recv_data_len; 
    socklen_t   addrlen;
    struct sockaddr_in udp_addr,seraddr;
    ln_trans_sys_stat_handle_t p = ln_get_tcpip_handle();

    sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0)
    {
        LOG(LOG_LVL_ERROR, "Socket error\n");
        goto __exit;
    }
    udp_addr.sin_family = AF_INET;
    udp_addr.sin_addr.s_addr = INADDR_ANY;
    udp_addr.sin_port = htons(53);
    memset(&(udp_addr.sin_zero), 0, sizeof(udp_addr.sin_zero));
    if (bind(sock, (struct sockaddr *)&udp_addr, sizeof(struct sockaddr)) == -1)
    {
        LOG(LOG_LVL_ERROR, "Unable to bind\n");
        goto __exit;
    }

    //不加这句话会无法设备接收地址
    addrlen = sizeof (struct sockaddr);
    while (g_web_svr.web_svr_en)
    {
        recv_data_len=recvfrom(sock,recv_data,500,0,(struct sockaddr*)&seraddr,&addrlen);
        if(recv_data_len <= 0) {
            continue;
        }
        LOG(LOG_LVL_ERROR, "\n DNS receive from %s\n",inet_ntoa(seraddr.sin_addr));

        recv_data[2] |= 0x80;
        recv_data[3] |= 0x80;
        recv_data[7] =1;
        recv_data[recv_data_len++] =0xc0;
        recv_data[recv_data_len++] =0x0c;
        recv_data[recv_data_len++] =0x00;
        recv_data[recv_data_len++] =0x01;
        recv_data[recv_data_len++] =0x00;
        recv_data[recv_data_len++] =0x01;
        recv_data[recv_data_len++] =0x00;
        recv_data[recv_data_len++] =0x00;
        recv_data[recv_data_len++] =0x00;
        recv_data[recv_data_len++] =0x0A;
        recv_data[recv_data_len++] =0x00;
        recv_data[recv_data_len++] =0x04;
        recv_data[recv_data_len++] =192;
        recv_data[recv_data_len++] =168;
        recv_data[recv_data_len++] =0;
        recv_data[recv_data_len++] =1;

        dns_svr_handling(seraddr.sin_addr.s_addr, (u8_t *)recv_data, recv_data_len);

        sendto(sock,recv_data,recv_data_len,0,(struct sockaddr*)&seraddr,addrlen);
    }
__exit:
    if (sock >= 0) closesocket(sock);
}
#endif

static int app_http_stoi(char *src, uint16_t len)
{
    int sum = 0;
    for(int i=0;i<len;i++)
    {
        if(src[i]<'0' || src[i]>'9')
            return -1;
        sum = sum*10+(src[i]-'0');
    }
    return sum;
}

static void app_http_ap_scan_cpl_cb(void *arg)
{
    // release semaphore
    OS_SemaphoreRelease(&g_web_svr.ap_scan_sem);
}

static void wifi_sta_release_ip_sem(void)
{
    OS_SemaphoreRelease(&g_web_svr.s_ipGot);
}

static int wifi_sta_wait_for_ip(int _ms)
{
    if (OS_OK == OS_SemaphoreWait(&g_web_svr.s_ipGot, _ms))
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
static int app_wifi_connect(void)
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

    conn.ssid = g_web_svr.parse_ssid;
    conn.pwd = g_web_svr.parse_password;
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

static uint8_t psk_value[40]      = {0x0};
static uint8_t mac_addr[6]        = {0x00, 0x50, 0xC2, 0x5E, 0x88, 0x99};
static wifi_softap_cfg_t ap_cfg = {
    .ssid            = "LN_AP_NET_CFG",
    .pwd             = "12345678",
    .bssid           = mac_addr,
    .ext_cfg = {
        .channel         = 6,
        .authmode        = WIFI_AUTH_OPEN,//WIFI_AUTH_OPEN,WIFI_AUTH_WPA_WPA2_PSK
        .ssid_hidden     = 0,
        .beacon_interval = 100,
        .psk_value = NULL,
    }
};

//softap
static void ap_startup_cb(void * arg)
{
    netdev_set_state(NETIF_IDX_AP, NETDEV_UP);
}
static void at_wifi_switch_to_ap(void)
{
    tcpip_ip_info_t  ip_info;
    server_config_t  server_config;
    wifi_mode_t cur_mode;

    cur_mode = wifi_current_mode_get();
    if (cur_mode == WIFI_MODE_STATION) {
        wifi_stop();
        OS_MsDelay(100);
        netdev_set_state(NETIF_IDX_STA, NETDEV_DOWN);
    } else {
        return ;
    }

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
    ln_generate_random_mac(mac_addr);
    //chip_uuid_generate_mac(mac_addr);
    sysparam_softap_mac_update((const uint8_t *)mac_addr);

    netdev_set_mac_addr(NETIF_IDX_AP, mac_addr);
    netdev_set_ip_info(NETIF_IDX_AP, &ip_info);
    netdev_set_active(NETIF_IDX_AP);
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_SOFTAP_STARTUP, &ap_startup_cb);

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

    if(WIFI_ERR_NONE !=  wifi_softap_start(&ap_cfg)){
        LOG(LOG_LVL_INFO, "wifi softap start failed!");
    }

    OS_MsDelay(100);//wait for ap start
}

static int app_http_start_jap(void)
{
    wifi_mode_t cur_mode;

    //wifi_sta_connect_t sys_sta_conn_cfg = {0};
    wifi_sta_connect_t conn = {0};

    // switch station mode, join ap
    wifi_stop();
    cur_mode = wifi_current_mode_get();
    if (cur_mode == WIFI_MODE_AP) {
        netdev_set_state(NETIF_IDX_AP, NETDEV_DOWN);
    }

    app_wifi_connect();

    if (0 != wifi_sta_wait_for_ip(20000))
    {
        //ln_at_printf("+CWJAP:4\r\n");
        //change mode to ap
        at_wifi_switch_to_ap();
        ln_at_printf("+CWJAP:4\r\n");

        return -1;
    }
    OS_TimerStop(&g_web_svr.net_config_timer);
    conn.ssid = g_web_svr.parse_ssid;
    conn.pwd = g_web_svr.parse_password;
    conn.bssid = NULL;
    conn.psk_value = NULL;

    OS_Delay(1);
    ln_at_printf("+WEBSERVERRSP:2\r\n%s\r\n%s\r\n\r\n", g_web_svr.parse_ssid,g_web_svr.parse_password);

    sysparam_sta_conn_cfg_update(&conn);

    return 0;
}

#define WEB_SVR_MAX_AP_SCAN_COUNT           (2)
static int app_web_update_ap_list(void)
{
    ap_info_t *ap_info = NULL;
    ap_info_t *ap_info_rst = NULL;
    int ap_info_rst_items = 0;
    wifi_scan_cfg_t scan_cfg = {
        .scan_time = 30,
    };

    if (0 != OS_SemaphoreCreate(&g_web_svr.ap_scan_sem, 0, 1)) {
        return -1;
    }
    LOG(LOG_LVL_INFO, "app_web_update_ap_list\r\n");

    //memset(g_web_svr.ap_list, 0, HTTP_MAX_AP_INFO_ITEMS * sizeof(ap_info_t));
    ap_info = OS_Malloc(HTTP_MAX_AP_INFO_ITEMS * sizeof(ap_info_t));
    if (!ap_info) {
        OS_SemaphoreDelete(&g_web_svr.ap_scan_sem);
        return -1;
    }

    // start scan wifi list
    for (int i=0; i < WEB_SVR_MAX_AP_SCAN_COUNT; i++) {
        memset(ap_info, 0, HTTP_MAX_AP_INFO_ITEMS * sizeof(ap_info_t));
        wifi_softap_scan(&scan_cfg, ap_info, HTTP_MAX_AP_INFO_ITEMS, app_http_ap_scan_cpl_cb);
        OS_SemaphoreWait(&g_web_svr.ap_scan_sem, 1500);

        wifi_softap_scan_results_get(&ap_info_rst, &ap_info_rst_items);
        //save scan result
        OS_MutexLock(&g_web_svr.mutex, OS_WAIT_FOREVER);
        for (int i = 0; i < ap_info_rst_items; i++) {
            if(g_web_svr.ap_list_count >= HTTP_MAX_AP_INFO_ITEMS)
                break;
            for(int j = 0; j<HTTP_MAX_AP_INFO_ITEMS; j++) {
                if(!strlen(ap_info_rst[i].ssid) || !strcmp(ap_info_rst[i].ssid, g_web_svr.ap_list[j].ssid))
                    break;
                if(!strlen(g_web_svr.ap_list[j].ssid)) {
                    memcpy(&g_web_svr.ap_list[j], &ap_info_rst[i], sizeof(ap_info_t));
                    g_web_svr.ap_list_count++;
                    break;
                }
            }
        }
        OS_MutexUnlock(&g_web_svr.mutex);
    }
    OS_Free(ap_info);

    LOG(LOG_LVL_INFO, "all list:%d\r\n",g_web_svr.ap_list_count);

    OS_SemaphoreDelete(&g_web_svr.ap_scan_sem);

    return 0;
}

static void app_http_svr_timer_cb(void *arg)
{
    ln_at_printf("+WEBSERVER:0\r\n");
    httpd_deinit();
    app_web_svr_deinit();
}

static void app_web_scan_thread_entry(void * param)
{
    memset(g_web_svr.ap_list, 0, HTTP_MAX_AP_INFO_ITEMS * sizeof(ap_info_t));
    g_web_svr.ap_list_count = 0;

    while(g_web_svr.web_svr_en)
    {
        if(g_web_svr.ap_list_count < HTTP_MAX_AP_INFO_ITEMS)
            app_web_update_ap_list();
        OS_Delay(5);
    }
}

static void app_http_thread_entry(void * param)
{
    while(1)
    {
        if(OS_OK == OS_QueueReceive(&g_web_svr.msg_queue, (void *)&param, OS_WAIT_FOREVER))
        {
            LOG(LOG_LVL_INFO, "app_http_thread_entry...\r\n");

            if(0 == app_http_start_jap())
            {
                httpd_deinit();
                app_web_svr_deinit();
            }
        }
    }
}

const char * sta_net_cofig(int iIndex, int iNumParams, char *pcParam[], char *pcValue[])
{
    LOG(LOG_LVL_INFO, "sta_net_cofig %d\r\n", iNumParams);

    if (iNumParams == 2) {
        if (strlen(pcValue[0])>SSID_MAX_LEN) {
            strcpy(net_cfg_result, "名称过长(>33)!");
        } else if ((strlen(pcValue[1])>PASSWORD_MAX_LEN) || (strlen(pcValue[1])<8)) {
            strcpy(net_cfg_result, "密码长度不符要求(8~64)!");
        } else {
            int queue_msg_type = 0;

            memset(g_web_svr.parse_ssid, 0, sizeof(g_web_svr.parse_ssid));
            memset(g_web_svr.parse_password, 0, sizeof(g_web_svr.parse_password));

            strcpy(g_web_svr.parse_ssid, pcValue[0]);
            if(strstr(pcValue[1],"%")) {
                char *str_src = pcValue[1];
                int offset = 0;
                int i = 0;
                do {
                    if('%' != str_src[i]) {
                        g_web_svr.parse_password[offset++] = str_src[i++];
                    } else {
                        g_web_svr.parse_password[offset++] = strtol(str_src+i+1, NULL, 16);
                        i +=3;
                    }
                } while(i < strlen(str_src));
            } else {
                strcpy(g_web_svr.parse_password, pcValue[1]);
            }
            LOG(LOG_LVL_INFO, "ssid=%s \r\n", g_web_svr.parse_ssid);
            LOG(LOG_LVL_INFO, "pwd=%s \r\n", g_web_svr.parse_password);
            OS_QueueSend(&g_web_svr.msg_queue, &queue_msg_type, OS_WAIT_FOREVER);
        }
    }

    return (result_page_name);
}

static u16_t ln_ssi_handler(const char *ssi_tag_name, char *pcInsert, int iInsertLen)
{
    // 注: 不要直接返回snprintf函数的返回值
    // 当iInsertLen空间不够时snprintf返回的是欲写入的字符个数，不是真正写入的个数
    LOG(LOG_LVL_INFO, "ln_ssi_handler %s, %d\r\n",ssi_tag_name, iInsertLen);

    OS_MutexLock(&g_web_svr.mutex, OS_WAIT_FOREVER);
    if (strcmp(ssi_tag_name, "ul_list") == 0) {
        char *g_ul_list = NULL;
        int g_ul_listlen = 0;
        LOG(LOG_LVL_INFO, "add app count:%d\r\n",g_web_svr.ap_list_count);
        g_ul_list = OS_Malloc(g_web_svr.ap_list_count*100);
        for (int k = 0; k < g_web_svr.ap_list_count; k++) {
            char tmp[100];
            memset(tmp, 0, 100);
            sprintf(tmp, "<li data-value=\"%s\">%s</li>", g_web_svr.ap_list[k].ssid, g_web_svr.ap_list[k].ssid);
            LOG(LOG_LVL_INFO, "tmo %s\r\n",tmp);
            strcpy(g_ul_list+g_ul_listlen, tmp);
            g_ul_listlen += strlen(tmp);
        }
        snprintf(pcInsert, iInsertLen, g_ul_list);
        OS_Free(g_ul_list);
        g_ul_listlen = 0;
        g_ul_list = NULL;
    }
    else {
        return HTTPD_SSI_TAG_UNKNOWN;
    }
    //LOG(LOG_LVL_INFO, "ln_ssi_handler %s\r\n",g_ul_list);
    OS_MutexUnlock(&g_web_svr.mutex);

    LOG(LOG_LVL_INFO, "ln_ssi_handler %s\r\n",pcInsert);
    return strlen(pcInsert);
}

static int app_web_svr_init(void)
{
    httpd_init();
    app_ap_dns_init();
    http_set_ssi_handler(ln_ssi_handler, NULL, 0);
    http_set_cgi_handlers(ln_cgi_handler, LWIP_ARRAYSIZE(ln_cgi_handler));

    g_web_svr.web_svr_en = 1;;
#if LN_AP_PORTAL_ENABLE
    OS_ThreadCreate(&g_web_svr.dns_server_thread, "dnsServerThread", dns_server_task_entry, NULL, 2, 2048);
#endif
    OS_TimerCreate(&g_web_svr.net_config_timer, OS_TIMER_ONCE, (OS_TimerCallback_t)app_http_svr_timer_cb, NULL, 100);
    OS_ThreadCreate(&g_web_svr.scan_thread, "app_web_svr_scan", app_web_scan_thread_entry, NULL, 2, 2048);
    OS_ThreadCreate(&g_web_svr.thread, "app_http_svr", app_http_thread_entry, NULL, 2, 2048);
    OS_QueueCreate(&g_web_svr.msg_queue, 5, sizeof(int));
    OS_MutexCreate(&g_web_svr.mutex);
    OS_SemaphoreCreateBinary(&g_web_svr.s_ipGot);

    OS_TimerChangePeriod(&g_web_svr.net_config_timer, g_web_svr.net_config_timeout*1000);
    return 0;
}

static int app_web_svr_deinit(void)
{
    g_web_svr.web_svr_en = 0;
    LOG(LOG_LVL_INFO, "app_web_svr_deinit \r\n");
    app_ap_dns_deinit();

    OS_TimerDelete(&g_web_svr.net_config_timer);
    OS_QueueDelete(&g_web_svr.msg_queue);

    OS_MsDelay(50);
    OS_ThreadDelete(&g_web_svr.thread);
    OS_ThreadDelete(&g_web_svr.scan_thread);
    OS_MutexDelete(&g_web_svr.mutex);
    OS_SemaphoreDelete(&g_web_svr.s_ipGot);

    return 0;
}

ln_at_err_t ln_tcpip_at_webserver_set(uint8_t para_num, const char *name)
{
    LN_UNUSED(name);

    bool is_default = false;
    uint8_t para_index = 1;
    int server_en = 0;
    int timeout = 60;

    if(para_num < 1)
        goto __err;


    if(LN_AT_PSR_ERR_NONE != ln_at_parser_get_int_param(para_index++, &is_default, &server_en)) {
        goto __err;
    }

    if(para_num > 1)
    {
        if(LN_AT_PSR_ERR_NONE != ln_at_parser_get_int_param(para_index++, &is_default, &timeout))
        {
            goto __err;
        }
    }

    //para is valid
    if(server_en != 1 && server_en != 0) {
        goto __err;
    }

    if(!g_web_svr.web_svr_en && server_en)
    {
        g_web_svr.net_config_timeout = timeout;
        at_wifi_switch_to_ap();
        app_web_svr_init();
    }
    else if(g_web_svr.web_svr_en && !server_en)
    {
        httpd_deinit();
        app_web_svr_deinit();
    }
    g_web_svr.web_svr_en = server_en;

    ln_at_printf(LN_AT_RET_OK_STR);

    return LN_AT_ERR_NONE;

__err:
    ln_at_printf(LN_AT_RET_ERR_STR);
    return LN_AT_ERR_NONE;
}

static ln_at_err_t ln_tcpip_at_webserver_get(const char *name)
{
    ln_at_printf("+WEBSERVER:%d\r\n", g_web_svr.web_svr_en);

    ln_at_printf(LN_AT_RET_OK_STR);
    return LN_AT_ERR_NONE;
}

LN_AT_CMD_REG(WEBSERVER, ln_tcpip_at_webserver_get, ln_tcpip_at_webserver_set, NULL, NULL);



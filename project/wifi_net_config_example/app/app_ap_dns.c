#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "wifi_port.h"
#include "lwip/sockets.h"
#include "app_ap_dns.h"
#include "netif/ethernetif.h"
#include "utils/system_parameter.h"
#include "ln_at.h"


#define DNS_SERVER_THREAD       4*256*2 //Byte

OS_Thread_t g_dns_server_thread; 
static int ap_dns_sock      = -1;
static int ap_dns_en        = 1;

static void dns_server_task_entry(void *params)
{
    LWIP_UNUSED_ARG(params);


    char        recv_data[500];
    int         recv_data_len; 
    char *ip;
    socklen_t   addrlen;
    tcpip_ip_info_t ap_ip;
    struct sockaddr_in udp_addr,seraddr;
    //ip4_addr_t ap_addr;
    //inet_aton((const char *)SOFTAP_IP_ADDR, &ap_addr);

    sysparam_softap_ip_info_get(&ap_ip);

    ip = inet_ntoa(ap_ip.ip);
    LOG(LOG_LVL_ERROR, "ap ip %s\n", ip);

    ap_dns_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (ap_dns_sock < 0)
    {
        LOG(LOG_LVL_ERROR, "Socket error\n");
        goto __exit;
    }
    udp_addr.sin_family = AF_INET;
    udp_addr.sin_addr.s_addr = INADDR_ANY;
    udp_addr.sin_port = htons(53);
    memset(&(udp_addr.sin_zero), 0, sizeof(udp_addr.sin_zero));
    if (bind(ap_dns_sock, (struct sockaddr *)&udp_addr, sizeof(struct sockaddr)) == -1)
    {
        LOG(LOG_LVL_ERROR, "Unable to bind\n");
        goto __exit;
    }

    //不加这句话会无法设备接收地址
    addrlen = sizeof (struct sockaddr);
    while (1)
    {
        recv_data_len=recvfrom(ap_dns_sock,recv_data,500,0,(struct sockaddr*)&seraddr,&addrlen);
        if(recv_data_len <= 0) {
            continue;
        }
        LOG(LOG_LVL_INFO, "\n DNS receive from %s\n",inet_ntoa(seraddr.sin_addr));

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
        recv_data[recv_data_len++] =ip4_addr1(&ap_ip.ip);
        recv_data[recv_data_len++] =ip4_addr2(&ap_ip.ip);
        recv_data[recv_data_len++] =ip4_addr3(&ap_ip.ip);
        recv_data[recv_data_len++] =ip4_addr4(&ap_ip.ip);

        //dns_svr_handling(seraddr.sin_addr.s_addr, (u8_t *)recv_data, recv_data_len);

        sendto(ap_dns_sock,recv_data,recv_data_len,0,(struct sockaddr*)&seraddr,addrlen);
    }
__exit:
    if (ap_dns_sock >= 0)
        closesocket(ap_dns_sock);
    ap_dns_sock = -1;
} 

void app_ap_dns_init(void)
{
    if(0 == HTTP_REDIR_LN)
        return;

    if(!ap_dns_en)
        return;
    if(OS_OK != OS_ThreadCreate(&g_dns_server_thread, "dnsServerThread", dns_server_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, DNS_SERVER_THREAD)) 
    {
        LN_ASSERT(1);
    }
}

void app_ap_dns_deinit(void)
{
    if(0 == HTTP_REDIR_LN)
        return;

    if(ap_dns_sock >= 0)
    {
        OS_ThreadDelete(&g_dns_server_thread);
        closesocket(ap_dns_sock);
        ap_dns_sock = -1;
    }
}

ln_at_err_t ln_ap_dns_set(uint8_t para_num, const char *name)
{
    LN_UNUSED(name);
    LOG(LOG_LVL_ERROR, "argc:%d", para_num);
    bool is_default = false;
    uint8_t para_index = 1;

    int server_en = 0;

    if(para_num < 1 || 0 == HTTP_REDIR_LN)
        goto __err;

    if(LN_AT_PSR_ERR_NONE != ln_at_parser_get_int_param(para_index++, &is_default, &server_en)) {
        goto __err;
    }

    //para is valid
    if(server_en != 1 && server_en != 0) {
        goto __err;
    }

    ap_dns_en = server_en;

    ln_at_printf(LN_AT_RET_OK_STR);

    return LN_AT_ERR_NONE;

__err:
    ln_at_printf(LN_AT_RET_ERR_STR);
    return LN_AT_ERR_NONE;
}

static ln_at_err_t ln_ap_dns_get(const char *name)
{
    ln_at_printf("+AP_DNS_SVR:%d\r\n", ap_dns_en);

    ln_at_printf(LN_AT_RET_OK_STR);
    return LN_AT_ERR_NONE;
}

LN_AT_CMD_REG(AP_DNS_SVR, ln_ap_dns_get, ln_ap_dns_set, NULL, NULL);


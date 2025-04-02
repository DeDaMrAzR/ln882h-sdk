
#include "utils/debug/ln_assert.h"
#include "wifi_port.h"
#include "lwip/sockets.h"
#include "../apps/http/httpd_ssi_cgi.h"

#if WEB_WIFI_CFG

OS_Thread_t g_dns_server_thread; 
#define DNS_SERVER_THREAD   4*256*2 //Byte

static void dns_server_task_entry(void *params)
{
    LWIP_UNUSED_ARG(params);

    int         sock = -1;
    char        recv_data[500];
    int         recv_data_len; 
    socklen_t   addrlen;
    struct sockaddr_in udp_addr,seraddr;
    ip4_addr_t ap_addr;
    inet_aton((const char *)SOFTAP_IP_ADDR, &ap_addr);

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
    while (1)
    {
        recv_data_len=recvfrom(sock,recv_data,500,0,(struct sockaddr*)&seraddr,&addrlen);
        if(recv_data_len <= 0) {
            continue;
        }
        LWIP_DEBUGF(HTTP_REDIR_DEBUG, ("\n DNS receive from %s\n",inet_ntoa(seraddr.sin_addr)));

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
        recv_data[recv_data_len++] =ip4_addr1(&ap_addr);
        recv_data[recv_data_len++] =ip4_addr2(&ap_addr);
        recv_data[recv_data_len++] =ip4_addr3(&ap_addr);
        recv_data[recv_data_len++] =ip4_addr4(&ap_addr);

        //dns_svr_handling(seraddr.sin_addr.s_addr, (u8_t *)recv_data, recv_data_len);

        sendto(sock,recv_data,recv_data_len,0,(struct sockaddr*)&seraddr,addrlen);
    }
__exit:
    if (sock >= 0) closesocket(sock);
} 

void ln_ap_dns_init(void *params)
{
    LN_UNUSED(params);

    if(OS_OK != OS_ThreadCreate(&g_dns_server_thread, "dnsServerThread", dns_server_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, DNS_SERVER_THREAD)) 
    {
        LN_ASSERT(1);
    }
}

#endif

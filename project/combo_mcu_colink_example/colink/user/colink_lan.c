#include "utils/debug/ln_assert.h"

#include "freertos_common.h"
#include "usr_app.h"

#include "dhcpd_api.h"
#include "dhcpd.h"
#include "wifi_port.h"
#include "dhcpd.h"
#include "ln_at.h"

#include "lwip/sys.h"
#include "lwip/def.h"
#include "lwip/apps/httpd.h"
#include "lwip/apps/mdns.h"

#include "wifi.h"
#include "json/cJSON.h"

#include "colink_lan.h"
#include "colink_json_parse.h"
#include "colink_upgrade.h"
#include "colink_light_control.h"

#define MDNS_TXT_ITEM_LENGTH                128
#define MDNS_XCRYPT_LEN                     64
#define MDNS_UDP_BUF_SIZE                   (1024)

#define LWIP_HTTPD_POST_MAX_PAYLOAD_LEN     512
#define LWIP_HTTPD_POST_MAX_URI_LEN         64

typedef struct
{
    uint16_t  id;
    uint16_t  len;
    void     *msg;
} colink_lan_msg_t;

static int colink_lan_init(void);
static int colink_lan_udp_open(void);
static int colink_lan_udp_close(void);

static COLINK_LAN_DRIVER_ADAPTER s_colinkLanDrvAdapter = {
    .init = colink_lan_init,
    .udp_open = colink_lan_udp_open,
    .udp_close = colink_lan_udp_close,
    };

static int ln_mdns_txt_src_encrypt(void);

COLINK_LAN_DRIVER_ADAPTER* get_colink_lan_handle(void)
{
    return &s_colinkLanDrvAdapter;
}

err_t httpd_post_begin(void *connection, const char *uri, const char *http_request,
                       u16_t http_request_len, int content_len, char *response_uri,
                       u16_t response_uri_len, u8_t *post_auto_wnd)
{
    //struct http_state *hs = (struct http_state *)connection;
    COLINK_LAN_DRIVER_ADAPTER *p_lan = get_colink_lan_handle();

    memset(p_lan->uri, 0, LWIP_HTTPD_POST_MAX_URI_LEN);
    memset(p_lan->http_post_payload, 0, LWIP_HTTPD_POST_MAX_PAYLOAD_LEN);
    p_lan->http_post_payload_len = 0;

    LOG(LOG_LVL_INFO, "httpd_post_begin uri %s\r\n",uri);
    //LOG(LOG_LVL_INFO, "httpd_post_begin http_request %s\r\n",http_request);
    if(!uri || (uri[0] == '\0')) {
        return ERR_ARG;
    }

    strcpy(p_lan->uri, uri);

    return ERR_OK;
}

err_t httpd_post_receive_data(void *connection, struct pbuf *p)
{
    struct http_state *hs = (struct http_state *)connection;
    struct pbuf *q = p;
    //int count;
    u32_t http_post_payload_full_flag = 0;
    COLINK_LAN_DRIVER_ADAPTER *p_lan = get_colink_lan_handle();

    LOG(LOG_LVL_INFO, "httpd_post_receive_data\r\n");
    while(q != NULL)  // 缓存接收的数据至http_post_payload
    {
      if(p_lan->http_post_payload_len + q->len <= LWIP_HTTPD_POST_MAX_PAYLOAD_LEN) {
          MEMCPY(p_lan->http_post_payload+p_lan->http_post_payload_len, q->payload, q->len);
          p_lan->http_post_payload_len += q->len;
      }
      else {  // 缓存溢出 置溢出标志位
        http_post_payload_full_flag = 1;
        break;
      }
      q = q->next;
    }
    pbuf_free(p); // 释放pbuf
    if(http_post_payload_full_flag) // 缓存溢出 则丢弃数据
    {
        http_post_payload_full_flag = 0;
        p_lan->http_post_payload_len = 0;
    }
    else if(!hs->post_content_len_left)
    {
        // POST数据已经接收完毕 则处理
        LOG(LOG_LVL_INFO, "httpd_post_receive_data:%d\r\n%s\r\n", p_lan->http_post_payload_len, p_lan->http_post_payload);
        if(colinkGetUpgradeState())
            return ERR_OK;
        colink_lan_json_parse(p_lan->http_post_payload);
    }
    return ERR_OK;
}

void httpd_post_finished(void *connection, char *response_uri, u16_t response_uri_len)
{
    //struct http_state *hs = (struct http_state *)connection;
    strcpy(response_uri, "/index.shtml");
}

static u16_t ln_ssi_handler(const char *ssi_tag_name, char *pcInsert, int iInsertLen)
{
    int len;
    LOG(LOG_LVL_INFO, "ln_ssi_handler\r\n");
    if(colinkGetUpgradeState())
        return 0;
    // 注: 不要直接返回snprintf函数的返回值
    // 当iInsertLen空间不够时snprintf返回的是欲写入的字符个数，不是真正写入的个数
    if (strcmp(ssi_tag_name, "data") == 0) {
        char * data = NULL;
        colink_cmd_json_packet("lan", &data);

        if(data && strlen(data)) {
            len = strlen(data);
            LOG(LOG_LVL_INFO, "response_uri %d,%d,%s\r\n", len, iInsertLen, data);
        } else {
            LOG(LOG_LVL_INFO, "packet response_uri err\r\n");
            return 0;
        }
        sprintf(pcInsert, "%s", data);
        OS_Free(data);
    }

    return len;
}
static int colink_http_svr_init(void)
{
    COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();

    httpd_init();
    http_set_ssi_handler(ln_ssi_handler, NULL, 0);

    LN_COLINK_MALLOC(p->uri, LWIP_HTTPD_POST_MAX_URI_LEN, 0);
    LN_COLINK_MALLOC(p->http_post_payload, LWIP_HTTPD_POST_MAX_PAYLOAD_LEN, 0);
    p->http_post_payload_len = 0;

    LOG(LOG_LVL_INFO, "colink_http_svr_init\r\n");

    return 0;
}

static int colink_http_svr_deinit(void)
{
    return 0;
}

#include "lwip/sockets.h"
#include "lwip/dns.h"
#include "lwip/netdb.h"
#include "netif/ethernetif.h"


#define UDP_STACK_STACK_SIZE            (5*1024)
#define UDP_READ_TIMEOUT                (5*1000)
#define UDP_WRITE_TIMEOUT               (5*1000)

int resolve_dns(const char *host, struct sockaddr_in *ip)
{
    struct hostent *he;
    struct in_addr **addr_list;
    he = gethostbyname(host);
    if (he == NULL) {
        return -1;
    }
    addr_list = (struct in_addr **)he->h_addr_list;
    if (addr_list[0] == NULL) {
        return -1;
    }
    ip->sin_family = AF_INET;
    memcpy(&ip->sin_addr, addr_list[0], sizeof(ip->sin_addr));
    return 0;
}

static int udp_connect(void)
{
    COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();
    //struct sockaddr_in remote_ip;
    struct sockaddr_in server;
    //tcpip_ip_info_t  ip_info = {0};

    p->udp_sock = socket(AF_INET, SOCK_DGRAM, 0);

    if (p->udp_sock < 0) {
        LOG(LOG_LVL_ERROR, "Error create udp socket");
        return -1;
    }

    if(p->udp_port > 0)
    {
        //netdev_get_ip_info(netdev_get_active(), &ip_info);
        LOG(LOG_LVL_INFO, "udp %s, %d\r\n" ,p->remote_ip, p->udp_port);
        server.sin_family = AF_INET;
        server.sin_port = htons(p->udp_port);
        server.sin_addr.s_addr = INADDR_ANY;//inet_addr(p->remote_ip);//inet_addr(inet_ntoa(ip_info.ip));
        //bind
        if (bind(p->udp_sock, (struct sockaddr *)&server, sizeof(struct sockaddr_in)) < 0) {
            closesocket(p->udp_sock);
            return -1;
        }
    }

    if(0 != strcmp(p->remote_ip, "255.255.255.255"))
    {
        struct ip_mreq mreq;
        mreq.imr_multiaddr.s_addr = inet_addr(p->remote_ip); // 组播组地址
        mreq.imr_interface.s_addr = INADDR_ANY; // 本地接口地址
        LOG(LOG_LVL_INFO, "IP_ADD_MEMBERSHIP\r\n");

        if (setsockopt(p->udp_sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char *)&mreq, sizeof(mreq)) < 0) {
            LOG(LOG_LVL_INFO, "setsockopt(IP_ADD_MEMBERSHIP) failed\r\n");
            closesocket(p->udp_sock);
            return -1;
        }
    }

    return 0;
}

static int udp_write(const char *buffer, int len)
{
    struct sockaddr_in addr = { 0 };
    COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();

    addr.sin_family = AF_INET;
    addr.sin_port = htons(p->udp_port);
    addr.sin_addr.s_addr = inet_addr(p->remote_ip);

    return sendto(p->udp_sock, buffer, len, 0, (struct sockaddr *)(&addr), sizeof(struct sockaddr_in));
}

static int udp_read(char *buffer, int len)
{
    struct sockaddr_in addr = { 0 };
    int addr_len = sizeof(struct sockaddr_in);
    COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();

    addr.sin_family = AF_INET;
    addr.sin_port = htons(p->udp_port);
    addr.sin_addr.s_addr = INADDR_ANY;//inet_addr(p->remote_ip);

    return recvfrom(p->udp_sock, buffer, len, 0, (struct sockaddr *)(&addr), (socklen_t*)&addr_len);
}

static int udp_close(void)
{
    COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();

    int ret = -1;
    if (p->udp_sock >= 0) {
        ret = closesocket(p->udp_sock);
        p->udp_sock = -1;
    }
    return ret;
}

static void colink_lan_udp_data_handle(uint8_t *data, uint16_t len)
{
    uint16_t payload_len = data[4]<<8 | data[5];
    if(0x55 == data[0] && 0xaa == data[1] && payload_len == (len-10))
    {
        data[len-4] = '\0';
        char *payload = (char *)&data[6];
        colink_cmd_json_parse(payload, COLINK_APP_CMD_UDP);
    }
}


static void colink_lan_udp_recv_task(void *params)
{
    COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();
    int bytes_received = 0;
    uint8_t rcv_buf[MDNS_UDP_BUF_SIZE];
    p->udp_rx_buf = rcv_buf;

    while (1)
    {
        bytes_received = udp_read(p->udp_rx_buf, MDNS_UDP_BUF_SIZE - p->udp_rx_buf_len-1);
        LOG(LOG_LVL_INFO, "tcp_net_recv_task read len: %d\r\n", bytes_received);
        LOG(LOG_LVL_INFO, "Total:%d; Free:%ld;\r\n", OS_HeapSizeGet(), OS_GetFreeHeapSize());
        if(bytes_received > 0 && p->udp_sock >= 0)
        {
            p->udp_rx_buf_len += bytes_received;

            LOG(LOG_LVL_INFO, "tcp_net_recv_task : %d\r\n", p->udp_rx_buf_len);
            //hexdump(LOG_LVL_INFO, "[recv data]", (void *)p->udp_rx_buf, p->udp_rx_buf_len);
            colink_lan_udp_data_handle(p->udp_rx_buf, p->udp_rx_buf_len);

            memset(p->udp_rx_buf, 0, MDNS_UDP_BUF_SIZE);
            p->udp_rx_buf_len = 0;
        }
        else if(bytes_received < 0)
        {
            goto __exit;
        }
        OS_MsDelay(5);
    }

__exit:
    LOG(LOG_LVL_INFO, "tcp_net_recv_task err\r\n");
    udp_close();
    //OS_MsDelay(10);
    //LN_COLINK_FREE(p->udp_rx_buf);
    //LN_COLINK_FREE(p->udp_tx_buf);
    //OS_ThreadDelete(&p->udp_thread);
}

static int colink_lan_udp_open(void)
{
    COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();
    LOG(LOG_LVL_INFO, "colink_lan_udp_open\r\n");

    if(p->udp_sock >= 0) {
        colink_lan_udp_close();
    }

    if (udp_connect())
    {
        LOG(LOG_LVL_INFO, "transp_create_link failed");
        return -1;
    }
    //LN_COLINK_MALLOC(p->udp_rx_buf, MDNS_UDP_BUF_SIZE, 0);
    //LN_COLINK_MALLOC(p->udp_tx_buf, MDNS_UDP_BUF_SIZE, 0);

    if (OS_OK != OS_ThreadCreate(&p->udp_thread, "lan_udp", colink_lan_udp_recv_task, NULL, OS_PRIORITY_BELOW_NORMAL, UDP_STACK_STACK_SIZE))
    {
        LOG(LOG_LVL_INFO, "OS_ThreadCreate fail!");
        return -1;
    }

    return 0;
}

static int colink_lan_udp_close(void)
{
    COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();
    LOG(LOG_LVL_INFO, "colink_lan_udp_close\r\n");
    if(p->udp_sock >= 0)
    {
        udp_close();
        //OS_MsDelay(20);
        OS_ThreadDelete(&p->udp_thread);
        //OS_MsDelay(20);
        //LN_COLINK_FREE(p->udp_rx_buf);
        //LN_COLINK_FREE(p->udp_tx_buf);

    }
    return 0;
}

#if LWIP_MDNS_RESPONDER

typedef struct
{
    char *item;
    int (*get_val_func)(char *item, char *txt);
} colink_mdns_item_entry_t;

int colink_mdns_get_value(char *item, char *txt)
{
    char *value = NULL;
    LN_COLINK_MALLOC(value, 64, 0);

    if(strstr(item, "txtvers")) {
        strcpy(value, "1");
    } else if(strstr(item, "id")) {
        strcpy(value, get_colink_xcrypt_handle()->colinkId);
    } else if(strstr(item, "type")) {
        strcpy(value, "light");
    } else if(strstr(item, "apivers")) {
        strcpy(value, "1");
    } else if(strstr(item, "seq")) {
        sprintf(value, "%d", get_colink_lan_handle()->seq++);
    } else if(strstr(item, "encrypt")) {
        if(get_colink_lan_handle()->encrypt)
            strcpy(value, "true");
        else
            strcpy(value, "false");
    } else if(strstr(item, "iv")) {
        size_t olen = 0;
        mbedtls_base64_encode(value, 64, &olen, get_colink_lan_handle()->pXcrypt->iv, AES_CBC_IV_LENGTH);
    }
    sprintf(txt, "%s=%s", item, value);
    LOG(LOG_LVL_DEBUG, "colink_mdns_get_value:%s\r\n", txt);
    OS_Free(value);

    return 0;
}

#define COLINK_MDNS_TXT_ENTRY(obj)     {#obj, colink_mdns_get_value}

const colink_mdns_item_entry_t mdns_txt_record[] = {
    COLINK_MDNS_TXT_ENTRY(txtvers),
    COLINK_MDNS_TXT_ENTRY(id),
    COLINK_MDNS_TXT_ENTRY(type),
    COLINK_MDNS_TXT_ENTRY(apivers),
    COLINK_MDNS_TXT_ENTRY(seq),
    COLINK_MDNS_TXT_ENTRY(encrypt),
    COLINK_MDNS_TXT_ENTRY(iv),
};
#define COLINK_MDNS_TXT_ITEM_MAP_SIZE  (sizeof(mdns_txt_record)/sizeof(colink_mdns_item_entry_t))

static void
srv_txt(struct mdns_service *service, void *txt_userdata)
{
    err_t res;
    char tmp_buf[MDNS_LABEL_MAXLEN] = {0};
    int item_len = 0;
    int offset = 0;
    COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();
    LWIP_UNUSED_ARG(txt_userdata);

    for(int i=0;i<COLINK_MDNS_TXT_ITEM_MAP_SIZE;i++)
    {
        memset(tmp_buf, 0, sizeof(tmp_buf));
        colink_mdns_get_value(mdns_txt_record[i].item, tmp_buf);
        res = mdns_resp_add_service_txtitem(service, tmp_buf, strlen(tmp_buf));
        LWIP_ERROR("mdns add service txt failed\n", (res == ERR_OK), return);
    }

    if(!p->encrypt && p->src_code_len)
    {
        memset(p->dst_code, 0, AES_CBC_DST_BUF_LENGTH);
        memcpy(p->dst_code, p->src_code, p->src_code_len);
        p->dst_code_len = p->src_code_len;
    }

    //LOG(LOG_LVL_INFO, "srv_txt src data:%s\r\n", p->src_code);

    item_len = 1;
    while(p->dst_code_len > 0 && offset < p->dst_code_len)
    {
        int xcrypt_len = 0;
        int data_len = 0;
        if((p->dst_code_len - offset) > MDNS_TXT_ITEM_LENGTH)
            xcrypt_len = MDNS_TXT_ITEM_LENGTH;
        else
            xcrypt_len = p->dst_code_len - offset;

        memset(tmp_buf, 0, sizeof(tmp_buf));
        sprintf(tmp_buf, "data%d=", item_len);
        data_len = strlen(tmp_buf);
        memcpy(tmp_buf+data_len, p->dst_code+offset, xcrypt_len);
        data_len += xcrypt_len;
        tmp_buf[data_len] = '\0';

        LOG(LOG_LVL_TRACE, "srv_txt txt:%s\r\n", tmp_buf);
        res = mdns_resp_add_service_txtitem(service, tmp_buf, data_len);
        LWIP_ERROR("mdns add service txt failed\n", (res == ERR_OK), return);

        offset += xcrypt_len;
        item_len++;
    }
}
#endif

#if LWIP_MDNS_RESPONDER
static void
mdns_example_report(struct netif* netif, u8_t result)
{
    if (result == MDNS_PROBING_SUCCESSFUL) {
        LWIP_PLATFORM_DIAG(("mdns status[netif %d]: MDNS_PROBING_SUCCESSFUL\n", netif->num));
    } else if (result == MDNS_PROBING_SUCCESSFUL) {
        LWIP_PLATFORM_DIAG(("mdns status[netif %d]: MDNS_PROBING_CONFLICT \n", netif->num));
    } else {
        LWIP_PLATFORM_DIAG(("mdns status[netif %d]: %d \n", netif->num, result));
    }
}
#endif

static int ln_mdns_txt_src_encrypt(void)
{
    COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();
    int offset = 0;
    //char tmp_drt_buf[128] = {0};

    memset(p->dst_code, 0, AES_CBC_DST_BUF_LENGTH);
#if 1
    LOG(LOG_LVL_TRACE, "ln_mdns_txt_src_encrypt src: %d,%s\r\n", p->src_code_len, p->src_code);
    //lnAes128CBCEncrypt(p->src_code, p->src_code_len, p->pXcrypt->colinkApikey, p->iv, p->dst_code, &p->dst_code_len);
    p->pXcrypt->encrypt(p->src_code, p->pXcrypt->iv, p->pXcrypt->pKeyMd5, p->dst_code);
    p->dst_code_len = strlen(p->dst_code);
    //LOG(LOG_LVL_DEBUG, "ln_mdns_txt_src_encrypt dst:%d,%s\r\n", p->dst_code_len, p->dst_code);
    //p->pXcrypt->decrypt(p->dst_code, p->iv, p->pKeyMd5, tmp_drt_buf);
    //LOG(LOG_LVL_INFO, "ln_mdns_txt_src_encrypt dst:%s\r\n", tmp_drt_buf);
#else
    char *tmp_src_buf = NULL;
    char *tmp_drt_buf = NULL;

    LN_COLINK_MALLOC(tmp_src_buf, 65, 0);
    LN_COLINK_MALLOC(tmp_drt_buf, 128, 0);

    if(!tmp_src_buf || !tmp_drt_buf)
        return -1;

    while(p->src_code_len > 0 && offset < p->src_code_len)
    {
        int xcrypt_len = 0;
        if((p->src_code_len - offset) > MDNS_XCRYPT_LEN)
            xcrypt_len = MDNS_XCRYPT_LEN;
        else
            xcrypt_len = p->src_code_len - offset;

        memset(tmp_src_buf, 0, 65);
        memset(tmp_drt_buf, 0, 128);

        memcpy(tmp_src_buf, p->src_code+offset, xcrypt_len);
        tmp_src_buf[xcrypt_len] = '\0';
        LOG(LOG_LVL_INFO, "tmp_src_buf len:%d\r\n", strlen(tmp_src_buf));

        get_colink_xcrypt_handle()->encrypt(tmp_src_buf, p->iv, p->pKeyMd5, tmp_drt_buf);
        LOG(LOG_LVL_INFO, "tmp_src_buf:%s,tmp_drt_buf:%s\r\n", tmp_src_buf, tmp_drt_buf);

        strcpy(p->dst_code+p->dst_code_len, tmp_drt_buf);
        p->dst_code_len += strlen(tmp_drt_buf);

        offset += xcrypt_len;
    }
    OS_Free(tmp_src_buf);
    OS_Free(tmp_drt_buf);
#endif

    LOG(LOG_LVL_TRACE, "dst_code:%d,%s\r\n", p->dst_code_len, p->dst_code);

    return 0;
}

static void ln_mdns_encrypt_init(void)
{
    COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();
    p->pXcrypt = get_colink_xcrypt_handle();
    p->encrypt = true;
    p->udp_sock = -1;

    //LN_COLINK_MALLOC(p->pKeyMd5, AES_CBC_KEY_MD5_LENGTH, AES_CBC_ARRAY_DEFAULT_VALUE);
    LN_COLINK_MALLOC(p->src_code, AES_CBC_DST_BUF_LENGTH, AES_CBC_ARRAY_DEFAULT_VALUE);
    LN_COLINK_MALLOC(p->dst_code, AES_CBC_DST_BUF_LENGTH, AES_CBC_ARRAY_DEFAULT_VALUE);
    //LN_COLINK_MALLOC(p->iv, AES_CBC_IV_LENGTH, AES_CBC_IV_VALUE);
    p->src_code_len = 0;
    p->dst_code_len = 0;

    //memset(p->pKeyMd5, 0, AES_CBC_KEY_MD5_LENGTH);
    //p->pXcrypt->md5(get_colink_xcrypt_handle()->colinkApikey, p->pKeyMd5);

    //LOG(LOG_LVL_INFO, "ln_mdns_encrypt_init:%s,%s\r\n", get_colink_xcrypt_handle()->colinkApikey, p->pKeyMd5);
}

void ln_mdns_update(uint8_t *data, uint16_t len)
{
    if(data && len)
    {
        COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();
        if(len > AES_CBC_DST_BUF_LENGTH)
            p->src_code_len = AES_CBC_DST_BUF_LENGTH;
        else
            p->src_code_len = len;

        memset(p->src_code, 0, AES_CBC_DST_BUF_LENGTH);
        memcpy(p->src_code, data, p->src_code_len);
        if(p->encrypt)
            ln_mdns_txt_src_encrypt();
    }
    mdns_resp_announce(netif_default);
}

void ln_mdns_init(void)
{
#if LWIP_MDNS_RESPONDER
    //err_t res;
    char *light_data = NULL;
    char host[32];//eWeLink_100243eaf6
    memset(host, 0, sizeof(host));
    /*get_colink_lan_handle()->udp_port = 8082;
    strcpy(get_colink_lan_handle()->remote_ip, "255.255.255.255");
    colink_lan_udp_open();*/
    sprintf(host, "eWeLink_%s", get_colink_xcrypt_handle()->colinkId);
    mdns_resp_register_name_result_cb(mdns_example_report);
    mdns_resp_init();
    mdns_resp_add_netif(netif_default, host, 3600);
    mdns_resp_add_service(netif_default, host, "_ewelink", DNSSD_PROTO_TCP, HTTPD_SERVER_PORT, 3600, srv_txt, NULL);

    colink_cmd_json_packet("capabilities", &light_data);
    if(light_data){
        ln_mdns_update(light_data, strlen(light_data));
        OS_Free(light_data);
    } else {
        mdns_resp_announce(netif_default);
    }
#endif
}


static void colink_lan_task_entry(void *params)
{
    LN_UNUSED(params);
    colink_lan_msg_t msg;

    while(1)
    {
        if(OS_OK == OS_QueueReceive(&s_colinkLanDrvAdapter.lan_queue, (void *)&msg, OS_WAIT_FOREVER))
        {
            switch (msg.id)
            {
                case COLINK_LAN_MSG_UDP_OPEN:
                {
                    colink_lan_udp_open();
                }
                    break;
                case COLINK_LAN_MSG_UDP_CLOSE:
                {
                    colink_lan_udp_close();
                    OS_MsDelay(100);
                    //colink_light_msg_send(COLINK_LIGHT_MSG_UPDATE, NULL, 0);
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

static int colink_lan_init(void)
{
    colink_http_svr_init();
    ln_mdns_encrypt_init();
    if(OS_OK != OS_ThreadCreate(&s_colinkLanDrvAdapter.lan_thread, "ColinkLanAPP", colink_lan_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, 4 * 1024))
    {
        LN_ASSERT(1);
    }
    if(OS_OK != OS_QueueCreate(&s_colinkLanDrvAdapter.lan_queue, 24, sizeof(colink_lan_msg_t)))
    {
        LN_ASSERT(1);
    }

    return 0;
}

void colink_lan_msg_send(uint16_t msg_id, void *msg, uint16_t length)
{
    colink_lan_msg_t lan_msg;
    lan_msg.id = msg_id;
    lan_msg.len = length;
    lan_msg.msg = msg;
    OS_QueueSend(&s_colinkLanDrvAdapter.lan_queue, &lan_msg, OS_WAIT_FOREVER);
}


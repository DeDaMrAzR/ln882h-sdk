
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

#include "colink_lan.h"


#define LWIP_HTTPD_POST_MAX_PAYLOAD_LEN     512
static char http_post_payload[LWIP_HTTPD_POST_MAX_PAYLOAD_LEN];
static u16_t http_post_payload_len = 0;

static COLINK_LAN_DRIVER_ADAPTER s_colinkLanDrvAdapter = {

};

COLINK_LAN_DRIVER_ADAPTER* get_colink_lan_handle()
{
    return &s_colinkLanDrvAdapter;
}

err_t httpd_post_begin(void *connection, const char *uri, const char *http_request,
                       u16_t http_request_len, int content_len, char *response_uri,
                       u16_t response_uri_len, u8_t *post_auto_wnd)
{
#if LWIP_HTTPD_CGI
    int i = 0;
#endif
struct http_state *hs = (struct http_state *)connection;
    if(!uri || (uri[0] == '\0')) {
        return ERR_ARG;
    }
    //hs->cgi_handler_index = -1;   // 此变量为本人自己在struct http_state 添加 用于保存CGI handler 索引 为-1表示无CGI handler索引
    //hs->response_file = NULL; // 此变量为本人自己在struct http_state 添加 用于保存 CGI handler 处理完后返回的响应uri.
#if LWIP_HTTPD_CGI
    if (g_iNumCGIs && g_pCGIs) {
        for (i = 0; i < g_iNumCGIs; i++) {
            if (strcmp(uri, g_pCGIs[i].pcCGIName) == 0) {
                hs->cgi_handler_index = i; // 找到响应的 CGI handler 将其保存在cgi_handler_index 以便在httpd_post_receive_data中使用
                break;
            }
        }
    }
    if(i == g_iNumCGIs) {
        return ERR_ARG; // 未找到CGI handler 
    }
#endif
    return ERR_OK;
}

err_t httpd_post_receive_data(void *connection, struct pbuf *p)
{
    struct http_state *hs = (struct http_state *)connection;
    struct pbuf *q = p;
    int count;
    u32_t http_post_payload_full_flag = 0;
    while(q != NULL)  // 缓存接收的数据至http_post_payload
    {
      if(http_post_payload_len + q->len <= LWIP_HTTPD_POST_MAX_PAYLOAD_LEN) {
          MEMCPY(http_post_payload+http_post_payload_len, q->payload, q->len);
          http_post_payload_len += q->len;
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
        http_post_payload_len = 0;
#if LWIP_HTTPD_CGI
        hs->cgi_handler_index = -1;
        hs->response_file = NULL;
#endif
    }
    else if(!hs->post_content_len_left)
    {
        // POST数据已经接收完毕 则处理
#if LWIP_HTTPD_CGI
        if(hs->cgi_handler_index != -1) {
            count = extract_uri_parameters(hs, http_post_payload);  // 解析
            hs->response_file = g_pCGIs[hs->cgi_handler_index].pfnCGIHandler(hs->cgi_handler_index, count, hs->params,
                                             hs->param_vals); // 调用解析函数
            http_post_payload_len = 0;
        } else {
            hs->response_file = NULL;
            http_post_payload_len = 0;
        }
#endif
    }
    return ERR_OK;
}

void httpd_post_finished(void *connection, char *response_uri, u16_t response_uri_len)
{
    struct http_state *hs = (struct http_state *)connection;
    char *data = NULL;
    sprintf(response_uri,
            "HTTP/1.0 200 OK\r\n"
            "User-Agent: Mozilla/4.0\r\n"
            "Server: _ewelink._tcp\r\n",
            "Connection: Keep-Alive\r\n"
            "Content-Type: application/json\r\n"
            "Content-Length: %d\r\n"
            "%s",
            (int)strlen(data),
            data);

//    if(hs->response_file != NULL) {
//        strncpy(response_uri, hs->response_file,response_uri_len); // 拷贝uri 用于给浏览器响应相应的请求
//    }
}

static int colink_http_svr_init(void)
{
    httpd_init();
    LOG(LOG_LVL_INFO, "colink_http_svr_init\r\n");
    //http_set_ssi_handler(ln_ssi_handler, NULL, 0);
    //http_set_cgi_handlers(ln_cgi_handler, LWIP_ARRAYSIZE(ln_cgi_handler));

    return 0;
}

static int colink_http_svr_deinit(void)
{
    return 0;
}

#define MDNS_TEXT_ITEM_NUM  6
const char *mdns_txt_record[MDNS_TEXT_ITEM_NUM] = {
    "txttvers= 1",
    "id= 100243eaf6",
    "type= light",
    "apivers= 1",
    "encrypt= true",
};

#if LWIP_MDNS_RESPONDER
static void
srv_txt(struct mdns_service *service, void *txt_userdata)
{
    err_t res;
    char iv[25] = {0};
    int item_len = 0;
    LWIP_UNUSED_ARG(txt_userdata);
    LWIP_PLATFORM_DIAG(("mdns txt_userdata: %s\n",txt_userdata));
#if 0
    res = mdns_resp_add_service_txtitem(service, properties, sizeof(properties));
    LWIP_ERROR("mdns add service txt failed\n", (res == ERR_OK), return);
#else
    for(int i=0;i<MDNS_TEXT_ITEM_NUM;i++)
    {
        res = mdns_resp_add_service_txtitem(service, mdns_txt_record[i], strlen(mdns_txt_record[i]));
        LWIP_ERROR("mdns add service txt failed\n", (res == ERR_OK), return);
    }
    strcpy(iv, "iv= ");
    item_len = strlen("iv= ");
    memcpy(iv+item_len,get_colink_xcrypt_handle()->iv, AES_CBC_IV_LENGTH);
    item_len += AES_CBC_IV_LENGTH;
    res = mdns_resp_add_service_txtitem(service, iv, item_len);
    LWIP_ERROR("mdns add service txt failed\n", (res == ERR_OK), return);
#endif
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

static void ln_mdns_encrypt_init(void)
{
    COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();
    p->pXcrypt = get_colink_xcrypt_handle();

    LN_COLINK_MALLOC(p->pKeyMd5, AES_CBC_KEY_MD5_LENGTH, AES_CBC_ARRAY_DEFAULT_VALUE);

    memset(p->pKeyMd5, 0, AES_CBC_KEY_MD5_LENGTH);
    p->pXcrypt->md5(get_colink_xcrypt_handle()->colinkApikey, p->pKeyMd5);
}

void ln_mdns_update(void)
{
    mdns_resp_announce(netif_default);
}

void ln_mdns_init(void)
{
#if LWIP_MDNS_RESPONDER
  err_t res;

  colink_http_svr_init();
  ln_mdns_encrypt_init();

  mdns_resp_register_name_result_cb(mdns_example_report);
  mdns_resp_init();
  mdns_resp_add_netif(netif_default, "eWeLink_100243eaf6", 3600);
  mdns_resp_add_service(netif_default, "eWeLink_100243eaf6", "_ewelink", DNSSD_PROTO_TCP, HTTPD_SERVER_PORT_HTTPS, 3600, srv_txt, NULL);

  mdns_resp_announce(netif_default);
#endif
}


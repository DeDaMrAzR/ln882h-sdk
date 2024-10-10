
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

#define MDNS_TXT_MAX_LENGTH                 512
#define MDNS_TXT_ITEM_LENGTH                64
#define MSNS_XCRYPT_LEN                     64

#define LWIP_HTTPD_POST_MAX_PAYLOAD_LEN     512
#define LWIP_HTTPD_POST_MAX_URI_LEN         64


static COLINK_LAN_DRIVER_ADAPTER s_colinkLanDrvAdapter = {
    NULL,
    NULL,
    0,
    NULL,
    0,
    NULL
};

static int ln_mdns_txt_src_encrypt(void);

COLINK_LAN_DRIVER_ADAPTER* get_colink_lan_handle()
{
    return &s_colinkLanDrvAdapter;
}

int colink_lan_json_parse(char *data)
{
    cJSON *json_root = NULL;
    cJSON *sequence = NULL;
    cJSON *deviceid = NULL;
    cJSON *encrypt = NULL;
    cJSON *iv = NULL;
    cJSON *selfApikey = NULL;
    cJSON *data_payload = NULL;
    //LightState *p_state = colink_light_get_state();

    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        LOG(LOG_LVL_INFO, "parse json failed\r\n");
        return -1;
    }

    //seq = cJSON_GetObjectItem(json_root, "seq");
    sequence = cJSON_GetObjectItem(json_root, "sequence");
    LOG(LOG_LVL_INFO, "sequence: %s\r\n", sequence->valuestring);
    deviceid = cJSON_GetObjectItem(json_root, "deviceid");
    LOG(LOG_LVL_INFO, "deviceid: %s\r\n", deviceid->valuestring);
    encrypt = cJSON_GetObjectItem(json_root, "encrypt");
    LOG(LOG_LVL_INFO, "encrypt: %d\r\n", cJSON_IsTrue(encrypt));
    iv = cJSON_GetObjectItem(json_root, "iv");
    LOG(LOG_LVL_INFO, "iv: %s\r\n", iv->valuestring);
    selfApikey = cJSON_GetObjectItem(json_root, "selfApikey");
    LOG(LOG_LVL_INFO, "selfApikey: %s\r\n", selfApikey->valuestring);
    data_payload = cJSON_GetObjectItem(json_root, "data");
    LOG(LOG_LVL_INFO, "data: %s\r\n", data_payload->valuestring);

    cJSON_Delete(json_root);

    return 0;
}

err_t httpd_post_begin(void *connection, const char *uri, const char *http_request,
                       u16_t http_request_len, int content_len, char *response_uri,
                       u16_t response_uri_len, u8_t *post_auto_wnd)
{
#if LWIP_HTTPD_CGI
    int i = 0;
#endif
    struct http_state *hs = (struct http_state *)connection;
    COLINK_LAN_DRIVER_ADAPTER *p_lan = get_colink_lan_handle();

    memset(p_lan->uri, 0, LWIP_HTTPD_POST_MAX_URI_LEN);
    memset(p_lan->http_post_payload, 0, LWIP_HTTPD_POST_MAX_PAYLOAD_LEN);

    LOG(LOG_LVL_INFO, "httpd_post_begin uri %s\r\n",http_request);
    LOG(LOG_LVL_INFO, "httpd_post_begin http_request %s\r\n",http_request);
    if(!uri || (uri[0] == '\0')) {
        return ERR_ARG;
    }

    strcpy(p_lan->uri, uri);

    //hs->cgi_handler_index = -1;   // 此变量为本人自己在struct http_state 添加 用于保存CGI handler 索引 为-1表示无CGI handler索引
    //hs->response_file = NULL; // 此变量为本人自己在struct http_state 添加 用于保存 CGI handler 处理完后返回的响应uri.

    return ERR_OK;
}

err_t httpd_post_receive_data(void *connection, struct pbuf *p)
{
    struct http_state *hs = (struct http_state *)connection;
    struct pbuf *q = p;
    int count;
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
        colink_lan_json_parse(p_lan->http_post_payload);

    }
    return ERR_OK;
}

void httpd_post_finished(void *connection, char *response_uri, u16_t response_uri_len)
{
    struct http_state *hs = (struct http_state *)connection;
    char data[] = "{\"ltype\":\"white\",\"white\":{\"ct\":0,\"br\":100}}";

    if(strlen(response_uri))
        LOG(LOG_LVL_INFO, "response_uri %s\r\n", response_uri);

    LOG(LOG_LVL_INFO, "httpd_post_finished\r\n");
    sprintf(response_uri,
            "HTTP/1.0 200 OK\r\n"
            "User-Agent: Mozilla/4.0\r\n"
            "Connection: Keep-Alive\r\n"
            "Content-Type: application/json\r\n"
            "Content-Length: %d\r\n"
            "%s",
            (int)strlen(data),
            data);
//            "Server: _ewelink._tcp\r\n",
    //if(hs->response_file != NULL) {
    //    strncpy(response_uri, hs->response_file,response_uri_len); // 拷贝uri 用于给浏览器响应相应的请求
    //}
}

static int colink_http_svr_init(void)
{
    COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();

    httpd_init();
    LN_COLINK_MALLOC(p->uri, LWIP_HTTPD_POST_MAX_URI_LEN, 0);
    LN_COLINK_MALLOC(p->http_post_payload, LWIP_HTTPD_POST_MAX_PAYLOAD_LEN, 0);
    p->http_post_payload_len = 0;

    LOG(LOG_LVL_INFO, "colink_http_svr_init\r\n");
    //http_set_ssi_handler(ln_ssi_handler, NULL, 0);
    //http_set_cgi_handlers(ln_cgi_handler, LWIP_ARRAYSIZE(ln_cgi_handler));

    return 0;
}

static int colink_http_svr_deinit(void)
{
    return 0;
}

#define MDNS_TEXT_ITEM_NUM  5
const char *mdns_txt_record[MDNS_TEXT_ITEM_NUM] = {
    "txtvers= 1",
    "id= 100243eaf6",
    "type= light",
    "apivers= 1",
    "encrypt= false",
};

#if LWIP_MDNS_RESPONDER
static void
srv_txt(struct mdns_service *service, void *txt_userdata)
{
    err_t res;
    char tmp_buf[72] = {0};
    int item_len = 0;
    int offset = 0;
    COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();
    LWIP_UNUSED_ARG(txt_userdata);
    LWIP_PLATFORM_DIAG(("mdns txt_userdata: %s\n",txt_userdata));

    for(int i=0;i<MDNS_TEXT_ITEM_NUM;i++)
    {
        res = mdns_resp_add_service_txtitem(service, mdns_txt_record[i], strlen(mdns_txt_record[i]));
        LWIP_ERROR("mdns add service txt failed\n", (res == ERR_OK), return);
    }
    strcpy(tmp_buf, "iv= ");
    item_len = strlen("iv= ");
    memcpy(tmp_buf+item_len,get_colink_xcrypt_handle()->iv, AES_CBC_IV_LENGTH);
    item_len += AES_CBC_IV_LENGTH;
    tmp_buf[item_len] = '\0';
    res = mdns_resp_add_service_txtitem(service, tmp_buf, item_len);
    LWIP_ERROR("mdns add service txt failed\n", (res == ERR_OK), return);

    if(!p->encrypt && p->src_code_len)
    {
        memset(p->dst_code, 0, MDNS_TXT_MAX_LENGTH);
        memcpy(p->dst_code, p->src_code, p->src_code_len);
        p->dst_code_len = p->src_code_len;
    }

    item_len = 1;
    while(p->dst_code_len > 0 && offset < p->dst_code_len)
    {
        int xcrypt_len = 0;
        int data_len = 0;
        if((p->dst_code_len - offset) > MDNS_TXT_ITEM_LENGTH)
            xcrypt_len = MDNS_TXT_ITEM_LENGTH;
        else
            xcrypt_len = p->dst_code_len - offset;

        LOG(LOG_LVL_INFO, "srv_txt data len:%d\r\n", xcrypt_len);

        memset(tmp_buf, 0, sizeof(tmp_buf));
        sprintf(tmp_buf, "data%d= ", item_len);
        data_len = strlen(tmp_buf);
        memcpy(tmp_buf+data_len, p->dst_code+offset, xcrypt_len);
        data_len += xcrypt_len;
        tmp_buf[data_len] = '\0';

        LOG(LOG_LVL_INFO, "srv_txt txt:%s\r\n", tmp_buf);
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
#if 1
    char *tmp_src_buf = NULL;
    char *tmp_drt_buf = NULL;


    LN_COLINK_MALLOC(tmp_src_buf, 65, 0);
    LN_COLINK_MALLOC(tmp_drt_buf, 128, 0);

    if(!tmp_src_buf || !tmp_drt_buf)
        return -1;
#else
    char tmp_src_buf[65];
    char tmp_drt_buf[128];
#endif

    memset(p->dst_code, 0, MDNS_TXT_MAX_LENGTH);
    //get_colink_xcrypt_handle()->encrypt(p->src_code, p->pKeyMd5, p->dst_code);
    //p->dst_code_len = strlen(p->dst_code);
    LOG(LOG_LVL_INFO, "ln_mdns_txt_src_encrypt:%d,%s\r\n", p->src_code_len, p->src_code);

    while(p->src_code_len > 0 && offset < p->src_code_len)
    {
        int xcrypt_len = 0;
        if((p->src_code_len - offset) > MSNS_XCRYPT_LEN)
            xcrypt_len = MSNS_XCRYPT_LEN;
        else
            xcrypt_len = p->src_code_len - offset;

        memset(tmp_src_buf, 0, 65);
        memset(tmp_drt_buf, 0, 128);

        memcpy(tmp_src_buf, p->src_code+offset, xcrypt_len);
        tmp_src_buf[xcrypt_len] = '\0';
        LOG(LOG_LVL_INFO, "tmp_src_buf len:%d\r\n", strlen(tmp_src_buf));

        get_colink_xcrypt_handle()->encrypt(tmp_src_buf, p->pKeyMd5, tmp_drt_buf);
        LOG(LOG_LVL_INFO, "tmp_src_buf:%s,tmp_drt_buf:%s\r\n", tmp_src_buf, tmp_drt_buf);

        strcpy(p->dst_code+p->dst_code_len, tmp_drt_buf);
        p->dst_code_len += strlen(tmp_drt_buf);

        //memcpy(tmp_buf+item_len, get_colink_xcrypt_handle()->iv, AES_CBC_IV_LENGTH);
        offset += xcrypt_len;
    }

    OS_Free(tmp_src_buf);
    OS_Free(tmp_drt_buf);

    LOG(LOG_LVL_INFO, "dst_code:%d,%s\r\n", p->dst_code_len, p->dst_code);

    return 0;
}

static void ln_mdns_encrypt_init(void)
{
    COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();
    p->pXcrypt = get_colink_xcrypt_handle();
    p->encrypt = false;

    LN_COLINK_MALLOC(p->pKeyMd5, AES_CBC_KEY_MD5_LENGTH, AES_CBC_ARRAY_DEFAULT_VALUE);
    LN_COLINK_MALLOC(p->src_code, MDNS_TXT_MAX_LENGTH, AES_CBC_ARRAY_DEFAULT_VALUE);
    LN_COLINK_MALLOC(p->dst_code, MDNS_TXT_MAX_LENGTH, AES_CBC_ARRAY_DEFAULT_VALUE);
    p->src_code_len = 0;
    p->dst_code_len = 0;

    memset(p->pKeyMd5, 0, AES_CBC_KEY_MD5_LENGTH);

    p->pXcrypt->md5(get_colink_xcrypt_handle()->colinkApikey, p->pKeyMd5);

#if 1
    colink_net_json_packet();
#else
    char tmp[] = "{\"ltype\":\"white\",\"white\":{\"ct\":0,\"br\":100}}";
    //char tmp[] = "{\"switch\":\"on\",\"ltype\":\"color\",\"color\":{\"br\":100,\"r\":255,\"g\":0,\"b\":0}}";
    strcpy(p->src_code, tmp);
    p->src_code_len = strlen(tmp);
    ln_mdns_txt_src_encrypt();
#endif
}

void ln_mdns_update(uint8_t *data, uint16_t len)
{
    //return 0;
    if(data && len)
    {
        COLINK_LAN_DRIVER_ADAPTER *p = get_colink_lan_handle();
        if(len > MDNS_TXT_MAX_LENGTH)
            p->src_code_len = MDNS_TXT_MAX_LENGTH;
        else
            p->src_code_len = len;

        memset(p->src_code, 0, MDNS_TXT_MAX_LENGTH);
        memcpy(p->src_code, data, p->src_code_len);
        if(p->encrypt)
            ln_mdns_txt_src_encrypt();
    }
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
  mdns_resp_add_service(netif_default, "eWeLink_100243eaf6", "_ewelink", DNSSD_PROTO_TCP, HTTPD_SERVER_PORT, 3600, srv_txt, NULL);

  mdns_resp_announce(netif_default);
#endif
}


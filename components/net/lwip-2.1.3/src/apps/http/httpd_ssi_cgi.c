#include "lwip/sys.h"
#include "lwip/def.h"
#include "lwip/apps/httpd.h"
#include "wifi.h"
#include "flash_partition_table.h"
#include "httpd_ssi_cgi.h"
#include "lwip/apps/fs.h"


#if WEB_WIFI_CFG

u8_t g_wifi_webcfg = 0;
char g_web_cfg_ssid[WEB_CFG_SSID_MAX_LEN+1];
char g_web_cfg_pwd[WEB_CFG_PASSWORD_MAX_LEN+1];

#ifdef HTTP_REDIR_LN

u8_t g_cgi_cfgret;

const char * webWifiCfg(int iIndex, int iNumParams, char *pcParam[], char *pcValue[])
{
    g_cgi_cfgret = 0;

    if (iNumParams == 2) {
        g_wifi_webcfg = 0;
        strncpy(g_web_cfg_ssid, pcValue[0], sizeof(g_web_cfg_ssid));
        strncpy(g_web_cfg_pwd, pcValue[1], sizeof(g_web_cfg_pwd));
        g_wifi_webcfg |= WIFI_WEBCFG_CONNAP;
        g_cgi_cfgret = 1;
    }
    return ("/cfgret.html");
}

const tCGI ln_cgi_handler[] = {
    //  file name   function called
    {"/wificfg.cgi",   webWifiCfg},
};
#endif

void http_init(void)
{
    httpd_init();
#ifdef HTTP_REDIR_LN
    http_set_cgi_handlers(ln_cgi_handler, LWIP_ARRAYSIZE(ln_cgi_handler));
#endif
}

#define PAGE_SIZE_1K 1024
#define PAGE_SIZE_2K 2048
#define PAGE_SIZE_4K 4096

int set_page_404_html(char *name, u16_t size, char *str_page)
{
    snprintf(str_page, size,
            "<html><head>\r\n"
            "<title>404 Not Found</title>\r\n"
            "</head><body>\r\n"
            "<h1>Not Found</h1>\r\n"
            "<p>The requested URL was not found on this server.</p>\r\n"
            "</body></html>\r\n"
    );
    return 1;
}

int set_page_index_html(char *name, u16_t size, char *str_page)
{
    char formhtml[PAGE_SIZE_1K];

    if (wifi_current_mode_get() == WIFI_MODE_AP) {
        snprintf(formhtml, sizeof(formhtml), 
                "  <div id=\"mainContent\">\r\n"
                "    <iframe name=\"server\" style=\"display:none;\" src=' '></iframe>\r\n"
                "    <form action=\"/wificfg.cgi\">\r\n"
                "      <table>\r\n"
                "        <tr><td>%s：&nbsp;</td><td><input type=\"text\" size=\"18\" name=\"apssid\"  value=\"\" ></td></tr>\r\n"
                "      </table>\r\n"
                "      <table>\r\n"
                "        <tr><td>%s：&nbsp;</td><td><input type=\"password\" size=\"18\" name=\"appwd\"  value=\"\" ></td></tr>\r\n"
                "      </table>\r\n"
                "      <p style=\"font-size: 10px;\"></p>\r\n"
                "      <input style=\"font-size: 18px;background: #fa8c35;width: 8em;text-align: center;\" type=\"submit\" value=\"%s\">\r\n"
                "    </form>\r\n"
                "  </div>\r\n",
                    "SSID",
                    "PASS",
                    "SUBMIT"
        );
    }else {
        formhtml[0] = 0;
    }
    
    snprintf(str_page, size,
            "<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.01 Transitional//EN\"\r\n"
            "\"http://www.w3.org/TR/htm14/loose.dtd\">\r\n"
            "<html>\r\n"
            "<head>\r\n"
            "<meta http-equiv=\"Content-Type\" content=\"text/html; charset=utf-8\">\r\n"
            "<title>admin login</title>\r\n"
            "<style type=\"text/css\">\r\n"
            "body {\r\n"
            "    font: 100%% Verdana, Arial, Helvetica sans-serif;\r\n"
            "    margin: 0;\r\n"
            "    color: #000000;\r\n"
            "}\r\n"
            "#title {\r\n"
            "    background: #FFFFFF;\r\n"
            "    border-bottom:10px  solid rgb(78,103,240)\r\n"
            "}\r\n"
            "#title h1{\r\n"
            "    text-align: left;\r\n"
            "    color: #000000;\r\n"
            "    margin-left: 80px;\r\n"
            "    font-size: 40px\r\n"
            "}\r\n"
            "#title h2{\r\n"
            "    text-align: left;\r\n"
            "    color:#445870;\r\n"
            "    margin-left: 300px;\r\n"
            "}\r\n"
            "#header {\r\n"
            "    width: 90%%;\r\n"
            "    margin-left: 5%%;\r\n"
            "    background: #FFE7BA;\r\n"
            "    text-align: center;\r\n"
            "    border: 10px solid #DDDDDD;\r\n"
            "}\r\n"
            "#mainContent {\r\n"
            "    margin-left: 5%%;\r\n"
            "    float: left;\r\n"
            "    width: 90%%;\r\n"
            "    height: 80%%;\r\n"
            "    background: #FFFFFF;\r\n"
            "    padding: 15px 0;\r\n"
            "    color: green;\r\n"
            "    text-align: left;\r\n"
            "    font-size: 20px\r\n"
            "}\r\n"
            "#mainContent form {\r\n"
            "    margin-left: 30%%;\r\n"
            "    line-height: 2em;\r\n"
            "}\r\n"
            "</style>\r\n"
            "</head>\r\n"
            "<body>\r\n"
            "  <div id=\"title\">\r\n"
            "    <h1>%s</h1>\r\n"
            "      <h3></h3>\r\n"
            "  </div>\r\n"
            "  </br>\r\n"
            "  <div id=\"header\">\r\n"
            "    <h1>Current Mode: %s </h1>\r\n"
            "  </div>\r\n"
            "  </br>\r\n"
            "%s"   // form content
            "</body>\r\n"
            "</html>\r\n",
            
            "LN web wifi config",
     (wifi_current_mode_get() == WIFI_MODE_AP) ? "AP" : "STA",
     formhtml
    );
    return 1;
}

#ifdef HTTP_REDIR_LN
int set_page_cfgret_html(char *name, u16_t size, char *str_page)
{
    snprintf(str_page, size,
            "<html><head>\r\n"
            "<title>web config WIFI result</title>\r\n"
            "</head><body>\r\n"
            "<h1>%s</h1>\r\n"
            "<p></p>\r\n"
            "</body></html>\r\n",
	g_cgi_cfgret?"OK":"FAIL"
    );
    return 1;
}
#endif

typedef int (*SetPageFunc)(char *name, u16_t size, char *str_page);

typedef struct {
    char        *name;
    SetPageFunc set_page_fn;
    u16_t       size;
}PageInfo;

PageInfo g_page_info_arr[] = {
    {"/404.html",       set_page_404_html,     PAGE_SIZE_1K},
    {"/index.shtml",    set_page_index_html,   PAGE_SIZE_2K},
#ifdef HTTP_REDIR_LN
    {"/cfgret.html",    set_page_cfgret_html,  PAGE_SIZE_1K},
#endif
};

int fs_open_custom(struct fs_file *file, const char *name)
{
    char *str_page;
    u16_t i, size, page_num = sizeof(g_page_info_arr)/sizeof(PageInfo);
    int ret=0;

    LWIP_DEBUGF(LN_WEB_DEBUG, ("\n %s: reqest page=%s, page_num=%d\n", __FUNCTION__, name, page_num));

    for(i=0; i<page_num; i++) {
        if (strcmp(name, g_page_info_arr[i].name)==0) {
            size = g_page_info_arr[i].size;
            str_page = OS_Malloc(size);
            if (str_page) {
                ret = g_page_info_arr[i].set_page_fn((char *)name, size, str_page);
                if (ret) {
                    file->data = str_page;
                    file->pextension = str_page;
                    file->len = strlen(str_page);
                    file->index = file->len;
                }
            }
            break;
        }
    }

    LWIP_DEBUGF(LN_WEB_DEBUG, ("\n %s: return=%d, page_size=%d\n", __FUNCTION__, ret, file->len));
    return ret;
}

void fs_close_custom(struct fs_file *file)
{
    LWIP_DEBUGF(LN_WEB_DEBUG, ("\n fs_close_custom: 0x%p\n", file->pextension));
    if (file->pextension != NULL) {
        OS_Free(file->pextension);
        file->pextension = NULL;
    }
}


u8_t g_redir_url[192] ="";
http_redir_ctrl_t g_http_redir_ctrl[MAX_USR_NUM] ={0};

void remove_http_redir_usr(u32_t client_ip)
{
    for(u8_t i=0; i<MAX_USR_NUM; i++) {
        if (g_http_redir_ctrl[i].client_ip == client_ip) {
            g_http_redir_ctrl[i].client_ip = 0;
            g_http_redir_ctrl[i].redir_start_ts = 0;
            g_http_redir_ctrl[i].redir_state = HTTP_REDIR_INIT;
            g_http_redir_ctrl[i].apple_conn_req_cnt = 0;
            LWIP_DEBUGF(HTTP_REDIR_DEBUG, ("\n %s: idx=%d, ip=%x removed\n", __func__, i, client_ip));
        }
    }
}

void reset_redir_ctrl_info()
{
    memset(g_http_redir_ctrl, sizeof(g_http_redir_ctrl), 0);
}


static u8_t get_http_redir_ctrl_index(u32_t client_ip, u8_t only_find)
{
    u8_t i;
    u32_t now_ts = sys_now();
    for(i=0; i<MAX_USR_NUM; i++) {
        if (client_ip == g_http_redir_ctrl[i].client_ip) {
            LWIP_DEBUGF(HTTP_REDIR_DEBUG, ("\n %s(0x%08x, %d) already exists, index=%d, state=%d\n", 
                                      __func__, client_ip, only_find, i, g_http_redir_ctrl[i].redir_state));
            return i;
        }
    }
    if (only_find == 0) {
        for(i=0; i<MAX_USR_NUM; i++) {
            /* 清除长时间挂着的entry */
            if ((g_http_redir_ctrl[i].redir_start_ts >0) && ((now_ts -g_http_redir_ctrl[i].redir_start_ts) >= HTTP_REDIR_TIMEOUT))
                remove_http_redir_usr(g_http_redir_ctrl[i].client_ip);

            if (g_http_redir_ctrl[i].client_ip == 0) { // find an empty position
                g_http_redir_ctrl[i].client_ip = client_ip;
                g_http_redir_ctrl[i].redir_state = HTTP_REDIR_INIT;
                g_http_redir_ctrl[i].apple_conn_req_cnt = 0;
                LWIP_DEBUGF(HTTP_REDIR_DEBUG, ("\n %s(0x%08x, %d) add new one, index=%d\n", __func__, client_ip, only_find, i));
                return i;
            }
        }
    }
    LWIP_DEBUGF(HTTP_REDIR_DEBUG, ("\n %s(0x%08x, %d) return 0xFF!\n", __func__, client_ip, only_find));
    return 0xFF;
}

u8_t* get_http_redir_URL()
{
    snprintf((char*)g_redir_url, sizeof(g_redir_url), "http://%s", HTTP_REDIR_URL);
    LWIP_DEBUGF(HTTP_REDIR_DEBUG, ("\n %s: %s\n", __func__, g_redir_url));

    return g_redir_url;
}

static u8_t is_conn_ap_server(u8_t *data, u16_t data_len)
{
    u8_t ap_svr_keywd[32];

    snprintf((char *)ap_svr_keywd, sizeof(ap_svr_keywd), "Host: %s", SOFTAP_IP_ADDR);
    if (lwip_strnstr((const char*)data, (const char*)ap_svr_keywd, data_len)) {
        LWIP_DEBUGF(HTTP_REDIR_DEBUG, ("\n %s=TRUE, %s\n", __func__, ap_svr_keywd));
        return 1;
    }
    else
        return 0;
}

u8_t need_http_redir(struct altcp_pcb *pcb, u8_t *data, u16_t data_len, u8_t *uri, u8_t *http_ver)
{
    ip_addr_t r_addr;
    u16_t r_port;
    u32_t client_ip, now_ts;
    u8_t the_pos;
    u8_t retval = NEED_REDIR_RET_FALSE;

    LWIP_DEBUGF(HTTP_REDIR_DEBUG, ("\n %s: uri=%s\n", __func__, uri));
#if HTTP_REDIR_DEBUG==LWIP_DBG_ON
        hexdump(1, "httpreq", data, data_len);
#endif
    

    if (wifi_current_mode_get() == WIFI_MODE_STATION) {
        LWIP_DEBUGF(HTTP_REDIR_DEBUG, ("\n %s: wifi in station mode."));
        return retval;
    }

    if (lwip_strnstr((const char*)data, (const char *)"HTTP/1.1", data_len)) {
        *http_ver = 1;
    } else {
        *http_ver = 0;
    }
    LWIP_DEBUGF(HTTP_REDIR_DEBUG, ("\n %s: version HTTP %s\n", __func__, (*http_ver)?"1.1":"1.0"));

    if (ERR_OK != altcp_get_tcp_addrinfo(pcb, 0, &r_addr, &r_port))
        return retval;
    client_ip = r_addr.addr;
    the_pos = get_http_redir_ctrl_index(client_ip, 0);
    if (0xFF == the_pos)
        return retval;

    // 弹窗状态常规处理
    if (HTTP_REDIR_INIT == g_http_redir_ctrl[the_pos].redir_state) {
        g_http_redir_ctrl[the_pos].redir_state = HTTP_REDIR_STARTED;
        g_http_redir_ctrl[the_pos].redir_start_ts = sys_now();
        retval = NEED_REDIR_RET_TRUE;
        LWIP_DEBUGF(HTTP_REDIR_DEBUG, ("\n %s: idx-%d src-0x%08x STARTED\n", __func__, the_pos, client_ip));
    } else if(HTTP_REDIR_STARTED == g_http_redir_ctrl[the_pos].redir_state) {
        if (is_conn_ap_server(data, data_len)) {
            retval = NEED_REDIR_RET_FALSE;
        } else {
            retval = NEED_REDIR_RET_TRUE;
        }
    }
    // 苹果特殊处理
    if (strstr((const char*)uri, "hotspot-detect.html")) {
        g_http_redir_ctrl[the_pos].apple_conn_req_cnt++;
        if (*http_ver == 0) {
            if (g_http_redir_ctrl[the_pos].apple_conn_req_cnt == 1) {
                retval = NEED_REDIR_RET_APPLE_DET; // HTTP/1.0 hotspot-detect.html, http title不回success
            } else {
                retval = NEED_REDIR_RET_APPLE_OK; // 再次收到HTTP/1.0 的hotspot-detect.html, 回复ok，以便让苹果的按钮"取消"变成"确定"
            }
        } else {
            retval = NEED_REDIR_RET_TRUE;  // HTTP/1.1 hotspot-detect.html, 触发重定向
        }
    }
    LWIP_DEBUGF(HTTP_REDIR_DEBUG, ("\n %s: retval=%d\n", __func__, retval));
    return retval;
}

#endif



#ifndef HTTPD_SSI_CGI_H
#define HTTPD_SSI_CGI_H

#include "lwip/arch.h"
#include "lwip/altcp.h"
#include "proj_config.h"
#include "sysparam_factory_setting.h"

#define LN_WEB_DEBUG        LWIP_DBG_OFF
#define HTTP_REDIR_DEBUG    LWIP_DBG_ON


#ifdef HTTP_REDIR_LN
#define HTTP_REDIR_URL      SOFTAP_IP_ADDR
#else
#define HTTP_REDIR_URL      "www.test.com"// TODO: user provide URL
#endif

#define NEED_REDIR_RET_FALSE    0
#define NEED_REDIR_RET_TRUE     1
#define NEED_REDIR_RET_APPLE_DET 11
#define NEED_REDIR_RET_APPLE_OK  18


#define WIFI_WEBCFG_CONNAP  0x80

#define WEB_CFG_SSID_MAX_LEN      16
#define WEB_CFG_PASSWORD_MAX_LEN  12

#define MAX_USR_NUM         4
#define HTTP_REDIR_TIMEOUT (100000)          // 弹窗配网整个过程的超时时长

typedef enum {
    HTTP_REDIR_INIT,
    HTTP_REDIR_STARTED,
    HTTP_REDIR_FOUND,
    HTTP_REDIR_DONE,
} http_redir_state_e;

typedef struct {
    u32_t               client_ip;      // 客户端ip
    u32_t               redir_start_ts; // 开始重新向的timestamp
    http_redir_state_e  redir_state;    // 重定向状态
    u8_t                apple_conn_req_cnt;
} http_redir_ctrl_t;

extern u8_t g_wifi_webcfg;
extern char g_web_cfg_ssid[WEB_CFG_SSID_MAX_LEN+1];
extern char g_web_cfg_pwd[WEB_CFG_PASSWORD_MAX_LEN+1];
extern void http_init(void);
extern u8_t need_http_redir(struct altcp_pcb *pcb, u8_t *data, u16_t data_len, u8_t *uri, u8_t *http_ver);
extern u8_t* get_http_redir_URL(void);
extern void reset_redir_ctrl_info(void);


#endif /* HTTPD_SSI_CGI_H */

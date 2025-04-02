
#ifndef HTTPD_SSI_CGI_H
#define HTTPD_SSI_CGI_H

#include "lwip/arch.h"
#include "lwip/altcp.h"
#include "proj_config.h"
#include "sysparam_factory_setting.h"

#ifdef HTTP_REDIR_LN
#define HTTP_REDIR_URL      SOFTAP_IP_ADDR
#else
#define HTTP_REDIR_URL      "www.test.com"// TODO: user provide URL
#endif

#define WIFI_WEBCFG_CONNAP  0x80

#define WEB_CFG_SSID_MAX_LEN      16
#define WEB_CFG_PASSWORD_MAX_LEN  12

#define LN_WEB_DEBUG        LWIP_DBG_OFF
#define HTTP_REDIR_DEBUG    LWIP_DBG_OFF


extern u8_t g_wifi_webcfg;
extern char g_web_cfg_ssid[WEB_CFG_SSID_MAX_LEN+1];
extern char g_web_cfg_pwd[WEB_CFG_PASSWORD_MAX_LEN+1];
extern void http_init(void);
extern u8_t need_http_redir(struct altcp_pcb *pcb, u8_t *data, u16_t data_len, u8_t *uri, u8_t *http_ver);
extern u8_t* get_http_redir_URL(void);

#endif /* HTTPD_SSI_CGI_H */

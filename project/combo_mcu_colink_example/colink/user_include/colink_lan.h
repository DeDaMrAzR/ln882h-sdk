#ifndef __COLINK_LAN_H__
#define __COLINK_LAN_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "colink_define.h"
#include "colink_xcrypt_driver_port.h"

#define LAN_SSID_MAX_LEN                         (33)
#define LAN_WIFI_PWD_MAX_LEN                     (65)
#define LAN_USR_PWD_MAX_LEN                      (65)

enum {
    COLINK_LAN_MSG_UDP_OPEN,
    COLINK_LAN_MSG_UDP_CLOSE,
    COLINK_LAN_MSG_WIFI_CHANGE,
    COLINK_LAN_MSG_PWD_CHANGE,
    COLINK_LAN_MSG_MAX
};

typedef struct
{
    OS_Thread_t lan_thread;
    OS_Queue_t lan_queue;

    //char *iv;
    //uint8_t *pKeyMd5;
    char *src_code;
    uint16_t src_code_len;
    char *dst_code;
    uint16_t dst_code_len;

    uint8_t encrypt;

    char *uri;
    char *http_post_payload;
    uint16_t http_post_payload_len;

#if 0
    OS_Thread_t     udp_thread;
    int udp_sock;
    int udp_port;
    char remote_ip[64];
    uint8_t *udp_rx_buf;
    uint16_t udp_rx_buf_len;
    uint8_t *udp_tx_buf;
    uint16_t udp_tx_buf_len;

    int rhythm_rid;
    uint16_t cd[4];
#endif
    int seq;
    char remote_seq[40];

    uint8_t change_wifi_sta;
    char ssid[LAN_SSID_MAX_LEN];
    char wifi_pwd[LAN_WIFI_PWD_MAX_LEN];

    char usr_pwd[LAN_USR_PWD_MAX_LEN];

    COLINK_XCRYPT_DRIVER_ADAPTER *pXcrypt;

    int (*init)(void);
    int (*udp_open)(void);
    int (*udp_close)(void);

    //int (*mdns_init)(void);

} COLINK_LAN_DRIVER_ADAPTER;

COLINK_LAN_DRIVER_ADAPTER* get_colink_lan_handle(void);
void ln_mdns_update(uint8_t *data, uint16_t len);
void ln_mdns_update_plug(void);
void ln_mdns_init(void);
void colink_lan_msg_send(uint16_t msg_id, void *msg, uint16_t length);

#ifdef __cplusplus
}
#endif

#endif /* __COLINK_LAN_H__ */


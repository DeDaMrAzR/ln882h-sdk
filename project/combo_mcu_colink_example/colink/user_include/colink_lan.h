#ifndef __COLINK_LAN_H__
#define __COLINK_LAN_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "colink_define.h"
#include "colink_xcrypt_driver_port.h"

typedef struct
{
    char iv[48+1];
    uint8_t *pKeyMd5;
    char *src_code;
    uint8_t src_code_len;
    char *dst_code;
    uint8_t dst_code_len;

    uint8_t encrypt;

    char *uri;
    char *http_post_payload;
    uint16_t http_post_payload_len;

    int seq;
    char remote_seq[40];
    //char secret_buf[65];

    COLINK_XCRYPT_DRIVER_ADAPTER *pXcrypt;
} COLINK_LAN_DRIVER_ADAPTER;

COLINK_LAN_DRIVER_ADAPTER* get_colink_lan_handle();
void ln_mdns_update(uint8_t *data, uint16_t len);
void ln_mdns_init(void);

#ifdef __cplusplus
}
#endif

#endif /* __COLINK_LAN_H__ */


#ifndef __COLINK_LAN_H__
#define __COLINK_LAN_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "colink_define.h"
#include "colink_xcrypt_driver_port.h"
#include "osal/osal.h"


typedef struct
{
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

    int seq;

    COLINK_XCRYPT_DRIVER_ADAPTER *pXcrypt;

    int (*init)(void);

    void (*mdns_init)(void);
    void (*mdns_update)(uint8_t *data, uint16_t len);
} COLINK_LAN_DRIVER_ADAPTER;

COLINK_LAN_DRIVER_ADAPTER* get_colink_lan_handle(void);

#ifdef __cplusplus
}
#endif

#endif /* __COLINK_LAN_H__ */


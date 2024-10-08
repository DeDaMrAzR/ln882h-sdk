#ifndef __COLINK_LAN_H__
#define __COLINK_LAN_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "colink_define.h"
#include "colink_xcrypt_driver_port.h"

typedef struct
{
    uint8_t *pKeyMd5;

    COLINK_XCRYPT_DRIVER_ADAPTER *pXcrypt;
} COLINK_LAN_DRIVER_ADAPTER;

COLINK_LAN_DRIVER_ADAPTER* get_colink_lan_handle();
void ln_mdns_update(void);
void ln_mdns_init(void);

#ifdef __cplusplus
}
#endif

#endif /* __COLINK_LAN_H__ */


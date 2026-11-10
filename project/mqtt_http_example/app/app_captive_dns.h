#ifndef __APP_CAPTIVE_DNS_H__
#define __APP_CAPTIVE_DNS_H__

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int     app_captive_dns_start(void);
int     app_captive_dns_stop(void);
uint8_t app_captive_dns_is_running(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_CAPTIVE_DNS_H__ */

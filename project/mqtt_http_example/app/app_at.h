#ifndef __APP_AT_H__
#define __APP_AT_H__

#include "app_types.h"

#ifdef __cplusplus
extern "C" {
#endif

int app_at_init(void);

int app_at_urc_netstate(app_net_state_t st, const char *ssid,
                        const char *ip, int8_t rssi);
int app_at_urc_weather (const app_weather_t *w);
int app_at_urc_location(const app_location_t *loc);
int app_at_urc_webcfg  (uint8_t event, const char *ssid);

#ifdef __cplusplus
}
#endif

#endif /* __APP_AT_H__ */

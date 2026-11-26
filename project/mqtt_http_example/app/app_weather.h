#ifndef __APP_WEATHER_H__
#define __APP_WEATHER_H__

#include "app_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*app_weather_update_cb_t)(const app_weather_t *w, void *arg);

int app_weather_init(void);
int app_weather_reg_update_cb(app_weather_update_cb_t cb, void *arg);
int app_weather_refresh_now(uint8_t relocate);
/* fw131: skip TLS fetches while the provisioning portal owns the heap;
 * resume fires one refresh. */
void app_weather_portal_pause(int on);
int app_weather_get(app_weather_t *out);
/* 3-day forecast (today/tomorrow/day-after), serial protocol 0x83-0x85. */
int app_weather_get_days(app_wx_day_t out[3]);
int app_weather_get_location(app_location_t *out);
int app_weather_is_refreshing(uint8_t *yes);

int app_weather_locate   (app_location_t *out);
int app_weather_fetch    (const app_location_t *loc, app_weather_t *out);
int app_weather_parse_loc(const char *json, app_location_t *out);
int app_weather_parse_now(const char *json, app_weather_t *out);
/* Parse the daily arrays of the same Open-Meteo response into 3 days. */
int app_weather_parse_daily(const char *json, app_wx_day_t out[3]);
const char *app_weather_wmo_text(int code);
/* WMO code -> AT/URC protocol enum (doc 6.3.3); same grouping as
 * app_weather_wmo_text(), APP_WX_UNKNOWN for unmapped codes. */
app_wx_t app_weather_wmo_enum(int code);

#ifdef __cplusplus
}
#endif

#endif /* __APP_WEATHER_H__ */

#ifndef __APP_TIME_H__
#define __APP_TIME_H__

#include <stdint.h>
#include <time.h>
#include "app_types.h"

#ifdef __cplusplus
extern "C" {
#endif

int      app_time_init(void);
int      app_time_sync_sntp(uint32_t timeout_ms);
int      app_time_set_utc(time_t utc_sec);
int      app_time_set_tz(int8_t tz_hour);
int8_t   app_time_get_tz(void);
int8_t   app_time_tz_from_offset(int32_t offset_sec);
time_t   app_time_get_utc(void);
time_t   app_time_get_local(void);
/* Local time broken down - same source as app_time_format_local(); the
 * serial protocol 0x81 frame is built from this. */
int      app_time_get_local_tm(struct tm *out);
int      app_time_format_local(char *buf, size_t len, const char *fmt);
uint32_t app_time_secs_to_next_hour(void);
int      app_time_get_info(app_time_info_t *out);

/* callback wired to lwIP's SNTP_SET_SYSTEM_TIME() macro */
void     app_time_on_sntp_update(time_t utc_sec);

#ifdef __cplusplus
}
#endif

#endif /* __APP_TIME_H__ */

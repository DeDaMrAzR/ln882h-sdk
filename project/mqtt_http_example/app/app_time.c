#include <string.h>
#include <stdio.h>
#include <time.h>

#include "app_time.h"
#include "app_config.h"
#include "app_core.h"
#include "osal/osal.h"
#include "utils/debug/log.h"
#include "lwip/apps/sntp.h"
#include "lwip/ip_addr.h"
#include "sys/time.h"   /* LN SDK linux_compat: settimeofday / tz_set / tz_get */

static struct {
    uint8_t   synced;
    uint8_t   sntp_started;
    int8_t    tz_hour;
    OS_Mutex_t lock;
} g_time = {0};

int8_t app_time_tz_from_offset(int32_t offset_sec)
{
    int32_t h;

    if (offset_sec >= 0) {
        h = (offset_sec + 1800) / 3600;
    } else {
        h = -(((-offset_sec) + 1800) / 3600);
    }
    if (h < -12) {
        h = -12;
    }
    if (h > 14) {
        h = 14;
    }
    return (int8_t)h;
}

int app_time_set_tz(int8_t tz_hour)
{
    if (tz_hour < -12 || tz_hour > 14) {
        return APP_ERR_PARAM;
    }
    tz_set(tz_hour);
    OS_MutexLock(&g_time.lock, OS_WAIT_FOREVER);
    g_time.tz_hour = tz_hour;
    OS_MutexUnlock(&g_time.lock);
    LOG(LOG_LVL_INFO, "[TIME] tz_set(%d)\r\n", tz_hour);
    return APP_ERR_NONE;
}

int8_t app_time_get_tz(void)
{
    return tz_get();
}

int app_time_set_utc(time_t utc_sec)
{
    struct timeval tv;

    tv.tv_sec  = utc_sec;
    tv.tv_usec = 0;
    if (0 != settimeofday(&tv, NULL)) {
        return APP_ERR_STATE;
    }
    OS_MutexLock(&g_time.lock, OS_WAIT_FOREVER);
    g_time.synced = 1;
    OS_MutexUnlock(&g_time.lock);
    return APP_ERR_NONE;
}

void app_time_on_sntp_update(time_t utc_sec)
{
    (void)app_time_set_utc(utc_sec);
    (void)app_core_post_simple(APP_EVT_TIME_SYNCED);
    LOG(LOG_LVL_INFO, "[TIME] SNTP update %ld\r\n", (long)utc_sec);
}

int app_time_init(void)
{
    app_location_t loc = {0};

    OS_MutexCreate(&g_time.lock);
    g_time.synced      = 0;
    g_time.sntp_started = 0;

    if (APP_ERR_NONE == app_config_get_location(&loc)) {
        (void)app_time_set_tz(loc.tz_hour);
    } else {
        (void)app_time_set_tz(8); /* default: UTC+8 until first locate */
    }
    return APP_ERR_NONE;
}

int app_time_sync_sntp(uint32_t timeout_ms)
{
    uint32_t waited = 0;

    if (!g_time.sntp_started) {
        sntp_setoperatingmode(SNTP_OPMODE_POLL);
#if SNTP_SERVER_DNS
        sntp_setservername(0, "ntp.aliyun.com");
        sntp_setservername(1, "pool.ntp.org");
#else
        {
            ip_addr_t addr;
            IP4_ADDR(&addr, 120, 25, 115, 20); /* ntp.aliyun.com fallback */
            sntp_setserver(0, &addr);
        }
#endif
        sntp_init();
        g_time.sntp_started = 1;
    }

    while (waited < timeout_ms) {
        uint8_t synced;
        OS_MutexLock(&g_time.lock, OS_WAIT_FOREVER);
        synced = g_time.synced;
        OS_MutexUnlock(&g_time.lock);
        if (synced) {
            return APP_ERR_NONE;
        }
        OS_MsDelay(200);
        waited += 200;
    }
    return APP_ERR_TIMEOUT;
}

time_t app_time_get_utc(void)
{
    return time(NULL);
}

time_t app_time_get_local(void)
{
    return time(NULL) + (time_t)tz_get() * 3600;
}

int app_time_get_local_tm(struct tm *out)
{
    time_t local;

    if (!out) {
        return APP_ERR_PARAM;
    }
    /* local seconds = utc + tz (app_time_get_local, the same source the
     * hour-tick uses); gmtime_r breaks them down. Nothing in this
     * firmware sets the TZ env var, so localtime_r would be UTC anyway -
     * gmtime_r is the deterministic choice. */
    local = app_time_get_local();
    if (NULL == gmtime_r(&local, out)) {
        return APP_ERR_STATE;
    }
    return APP_ERR_NONE;   /* out keeps standard tm fields (tm_year+1900) */
}

int app_time_format_local(char *buf, size_t len, const char *fmt)
{
    time_t t;
    struct tm tm_info;

    if (!buf || len == 0) {
        return APP_ERR_PARAM;
    }
    t = time(NULL);
    if (NULL == localtime_r(&t, &tm_info)) {
        return APP_ERR_STATE;
    }
    if (0 == strftime(buf, len, fmt ? fmt : "%Y-%m-%d %H:%M:%S", &tm_info)) {
        return APP_ERR_PARAM;
    }
    return APP_ERR_NONE;
}

uint32_t app_time_secs_to_next_hour(void)
{
    time_t local = app_time_get_local();
    uint32_t rem = (uint32_t)(local % 3600);

    return (rem == 0) ? 3600u : (3600u - rem);
}

int app_time_get_info(app_time_info_t *out)
{
    if (!out) {
        return APP_ERR_PARAM;
    }
    out->utc_sec = time(NULL);
    out->tz_hour = tz_get();
    OS_MutexLock(&g_time.lock, OS_WAIT_FOREVER);
    out->synced = g_time.synced;
    OS_MutexUnlock(&g_time.lock);
    return APP_ERR_NONE;
}

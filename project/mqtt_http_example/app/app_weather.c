#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "app_weather.h"
#include "app_config.h"
#include "app_core.h"
#include "app_time.h"
#include "osal/osal.h"
#include "utils/debug/log.h"
#include "httpsclient.h"
#include "cJSON.h"

#define LOCATE_URL  "http://ip-api.com/json/?fields=status,message,country,regionName,city,lat,lon,timezone,offset,query"
#define WEATHER_URL "https://api.open-meteo.com/v1/forecast"
#define WEATHER_TASK_STACK (16 * 1024)  /* vendor http_ota demo runs the SAME
                                         * httpsclient/mbedtls TLS path with
                                         * 16K; 8K is not enough for the
                                         * ECDHE+RSA client handshake */
/* fw40 (bench 21:13:42): every FAILED https attempt leaks ~10-15 KB until
 * the root cause is pinned (heap hit 96 B -> malloc assert -> crash after 3
 * consecutive ssl_handshake timeouts, while plain HTTP 80 succeeded). Cap
 * the in-refresh retries at 2 so one refresh cycle cannot eat the heap;
 * the per-attempt heap witness below measures the leak for the fix. */
#define HTTP_RETRY_MAX     (2)

typedef struct {
    OS_Thread_t   thread;
    OS_Semaphore_t sem;
    OS_Mutex_t    lock;
    volatile uint8_t busy;
    volatile uint8_t req_relocate;
    volatile uint8_t portal_pause;   /* fw131: skip fetches while the
                                      * provisioning portal owns the heap */
    app_weather_t  cache;
    app_location_t loc;
    app_weather_update_cb_t cb;
    void *cb_arg;
} app_weather_ctx_t;

static app_weather_ctx_t g_weather = {0};
static char  g_http_buf[APP_HTTP_RSP_BUF_MAX];
static int   g_http_len = 0;
/* 3-day forecast cache (serial protocol 0x83-0x85) */
static app_wx_day_t g_days[3];

/* avoid float printf (newlib/ARMCC float formatting is not guaranteed) */
static void fmt_coord(char *buf, size_t len, float v)
{
    int32_t x = (int32_t)(v * 10000.0f);
    int neg = (x < 0);

    if (neg) {
        x = -x;
    }
    snprintf(buf, len, "%s%ld.%04ld", neg ? "-" : "",
             (long)(x / 10000), (long)(x % 10000));
}

static int http_get_json(const char *url)
{
    HTTP_INFO *hi = NULL;
    int ret;

    g_http_len = 0;
    g_http_buf[0] = '\0';

    if (0 != http_init(&hi, 0)) {   /* R2: verify=0 for bring-up */
        LOG(LOG_LVL_ERROR, "[WEA] http_init failed\r\n");
        return APP_ERR_NO_MEM;
    }
    /* heap witness: the TLS handshake allocates ~21KB (16K in + 4K out
     * buffers) plus per-handshake contexts ON TOP of this snapshot - the
     * always-on SoftAP plane eats a chunk too. Correlate with failures. */
    LOG(LOG_LVL_INFO, "[WEA] get %s (heap free %ld)\r\n", url,
        (long)OS_GetFreeHeapSize());
    ret = http_get(hi, (char *)url, g_http_buf, (int)sizeof(g_http_buf) - 1);
    http_close(hi);
    /* http_close() only closes the connection/TLS state - the HTTP_INFO
     * allocated by http_init() must be freed here. Without this every
     * attempt (3 locate + 6 weather retries, then an hourly refresh)
     * leaks the struct plus its sub-buffers. */
    httpinfo_delete(hi);
    /* fw40 heap-leak witness: sample AFTER every free so consecutive
     * attempts' net loss is directly readable (bench 21:13:42 crashed at
     * 96 B free after 3 failed https attempts; the [HTTP] fail print from
     * httpsclient.c samples the pre-close heap). */
    LOG(LOG_LVL_INFO, "[WEA] attempt ret=%d heap=%ld\r\n",
        ret, (long)OS_GetFreeHeapSize());

    if (ret <= 0) {
        LOG(LOG_LVL_ERROR, "[WEA] http_get failed(%d)\r\n", ret);
        return APP_ERR_NETWORK;
    }
    if (ret >= (int)sizeof(g_http_buf)) {
        ret = (int)sizeof(g_http_buf) - 1;
    }
    g_http_buf[ret] = '\0';
    g_http_len = ret;
    return APP_ERR_NONE;
}

/* ARMCC V5 parses source files as GBK, which corrupts literal UTF-8 Chinese.
 * Keep this file pure ASCII: each string below is the UTF-8 byte sequence
 * written as 3-digit octal escapes, so AT/URC output stays UTF-8. */
const char *app_weather_wmo_text(int code)
{
    switch (code) {
        case 0:  return "\346\231\264";                                     /* qing */
        case 1:  return "\346\231\264\351\227\264\345\244\232\344\272\221"; /* qing jian duo yun */
        case 2:  return "\345\244\232\344\272\221";                         /* duo yun */
        case 3:  return "\351\230\264";                                     /* yin */
        case 45: case 48: return "\351\233\276";                            /* wu */
        case 51: case 53: case 55: return "\346\257\233\346\257\233\351\233\250";
        case 56: case 57: return "\345\206\273\346\257\233\346\257\233\351\233\250";
        case 61: case 63: case 65: return "\351\233\250";                    /* yu */
        case 66: case 67: return "\345\206\273\351\233\250";
        case 71: case 73: case 75: return "\351\233\252";                    /* xue */
        case 77: return "\347\261\263\351\233\252";
        case 80: case 81: case 82: return "\351\230\265\351\233\250";
        case 85: case 86: return "\351\230\265\351\233\252";
        case 95: return "\351\233\267\351\230\265\351\233\250";
        case 96: case 99: return "\351\233\267\351\230\265\351\233\250\344\274\264\345\206\260\351\233\271";
        default: return "\346\234\252\347\237\245";                         /* wei zhi */
    }
}

int app_weather_parse_loc(const char *json, app_location_t *out)
{
    cJSON *root;
    cJSON *item;

    if (!json || !out) {
        return APP_ERR_PARAM;
    }
    memset(out, 0, sizeof(*out));
    root = cJSON_Parse(json);
    if (!root) {
        return APP_ERR_PARSE;
    }

    item = cJSON_GetObjectItem(root, "status");
    if (!item || !item->valuestring || 0 != strcmp(item->valuestring, "success")) {
        cJSON_Delete(root);
        return APP_ERR_PARSE;
    }
    item = cJSON_GetObjectItem(root, "city");
    if (item && item->valuestring) {
        snprintf(out->city, sizeof(out->city), "%s", item->valuestring);
    }
    item = cJSON_GetObjectItem(root, "timezone");
    if (item && item->valuestring) {
        snprintf(out->timezone, sizeof(out->timezone), "%s", item->valuestring);
    }
    item = cJSON_GetObjectItem(root, "lat");
    if (item) {
        out->lat = (float)item->valuedouble;
    }
    item = cJSON_GetObjectItem(root, "lon");
    if (item) {
        out->lon = (float)item->valuedouble;
    }
    item = cJSON_GetObjectItem(root, "offset");
    if (item) {
        out->utc_offset_sec = (int32_t)item->valuedouble;
    }
    cJSON_Delete(root);

    out->tz_hour = app_time_tz_from_offset(out->utc_offset_sec);
    out->valid   = 1;
    return APP_ERR_NONE;
}

int app_weather_parse_now(const char *json, app_weather_t *out)
{
    cJSON *root;
    cJSON *cur;
    cJSON *item;
    double temp = 0.0;
    double wind = 0.0;
    double hum  = 0.0;
    int    code = -1;

    if (!json || !out) {
        return APP_ERR_PARAM;
    }
    memset(out, 0, sizeof(*out));
    root = cJSON_Parse(json);
    if (!root) {
        return APP_ERR_PARSE;
    }
    cur = cJSON_GetObjectItem(root, "current");
    if (!cur) {
        cJSON_Delete(root);
        return APP_ERR_PARSE;
    }

    item = cJSON_GetObjectItem(cur, "temperature_2m");
    if (item) { temp = item->valuedouble; }
    item = cJSON_GetObjectItem(cur, "relative_humidity_2m");
    if (item) { hum = item->valuedouble; }
    item = cJSON_GetObjectItem(cur, "wind_speed_10m");
    if (item) { wind = item->valuedouble; }
    item = cJSON_GetObjectItem(cur, "weather_code");
    if (item) { code = (int)item->valuedouble; }
    cJSON_Delete(root);

    out->temperature  = (int16_t)(temp >= 0 ? (int)(temp + 0.5) : (int)(temp - 0.5));
    out->humidity     = (uint8_t)((hum < 0) ? 0 : ((hum > 100) ? 100 : (int)hum));
    out->wind_speed   = (uint16_t)(wind * 10.0);   /* km/h -> 0.1 km/h */
    out->weather_code = code;
    snprintf(out->text, sizeof(out->text), "%s", app_weather_wmo_text(code));
    out->update_utc   = time(NULL);
    out->valid        = 1;
    return APP_ERR_NONE;
}

/* Serial protocol 0x83-0x85: parse the daily forecast arrays (3 days,
 * local day boundaries via timezone=auto). day[i] = today+i. */
int app_weather_parse_daily(const char *json, app_wx_day_t out[3])
{
    cJSON *root;
    cJSON *daily;
    cJSON *arr;
    cJSON *item;
    int i;

    if (!json || !out) {
        return APP_ERR_PARAM;
    }
    memset(out, 0, 3 * sizeof(app_wx_day_t));
    root = cJSON_Parse(json);
    if (!root) {
        return APP_ERR_PARSE;
    }
    daily = cJSON_GetObjectItem(root, "daily");
    if (!daily) {
        cJSON_Delete(root);
        return APP_ERR_PARSE;
    }

    for (i = 0; i < 3; i++) {
        double v = 0.0;
        int    c = -1;
        int    got = 0;

        arr = cJSON_GetObjectItem(daily, "weather_code");
        if (arr && cJSON_GetArraySize(arr) > i &&
            (item = cJSON_GetArrayItem(arr, i)) != NULL) {
            c = (int)item->valuedouble;
            got++;
        }
        arr = cJSON_GetObjectItem(daily, "temperature_2m_max");
        if (arr && cJSON_GetArraySize(arr) > i &&
            (item = cJSON_GetArrayItem(arr, i)) != NULL) {
            v = item->valuedouble;
            out[i].t_max = (int16_t)(v * 10.0);   /* 0.1 C */
            got++;
        }
        arr = cJSON_GetObjectItem(daily, "temperature_2m_min");
        if (arr && cJSON_GetArraySize(arr) > i &&
            (item = cJSON_GetArrayItem(arr, i)) != NULL) {
            v = item->valuedouble;
            out[i].t_min = (int16_t)(v * 10.0);
            got++;
        }
        if (got == 3) {
            out[i].code  = (uint8_t)app_weather_wmo_enum(c);
            out[i].valid = 1;
        }
    }
    cJSON_Delete(root);
    return (out[0].valid || out[1].valid || out[2].valid)
               ? APP_ERR_NONE : APP_ERR_PARSE;
}

/* AT/URC protocol enum (doc 6.3.3). Keep the case grouping in sync with
 * app_weather_wmo_text() above - same buckets, numeric wire format. */
app_wx_t app_weather_wmo_enum(int code)
{
    switch (code) {
        case 0:  return APP_WX_SUNNY;
        case 1:  return APP_WX_MOSTLY_SUNNY;
        case 2:  return APP_WX_PARTLY_CLOUDY;
        case 3:  return APP_WX_OVERCAST;
        case 45: case 48: return APP_WX_FOG;
        case 51: case 53: case 55: return APP_WX_DRIZZLE;
        case 56: case 57: return APP_WX_FREEZING_DRIZZLE;
        case 61: case 63: case 65: return APP_WX_RAIN;
        case 66: case 67: return APP_WX_FREEZING_RAIN;
        case 71: case 73: case 75: return APP_WX_SNOW;
        case 77: return APP_WX_SNOW_GRAINS;
        case 80: case 81: case 82: return APP_WX_RAIN_SHOWERS;
        case 85: case 86: return APP_WX_SNOW_SHOWERS;
        case 95: return APP_WX_THUNDERSTORM;
        case 96: case 99: return APP_WX_THUNDER_HAIL;
        default: return APP_WX_UNKNOWN;
    }
}

int app_weather_locate(app_location_t *out)
{
    uint8_t attempt;
    uint32_t backoff_ms = 1000;

    for (attempt = 0; attempt < 3; attempt++) {
        if (APP_ERR_NONE == http_get_json(LOCATE_URL) &&
            APP_ERR_NONE == app_weather_parse_loc(g_http_buf, out)) {
            LOG(LOG_LVL_INFO, "[WEA] locate: %s tz=%d offset=%ld\r\n",
                out->city, out->tz_hour, (long)out->utc_offset_sec);
            return APP_ERR_NONE;
        }
        OS_MsDelay(backoff_ms);
        backoff_ms *= 2;
    }
    return APP_ERR_NETWORK;
}

int app_weather_fetch(const app_location_t *loc, app_weather_t *out)
{
    char lat[24];
    char lon[24];
    char url[320];
    uint8_t attempt;
    uint32_t backoff_ms = 1000;

    if (!loc || !out || !loc->valid) {
        return APP_ERR_PARAM;
    }
    fmt_coord(lat, sizeof(lat), loc->lat);
    fmt_coord(lon, sizeof(lon), loc->lon);
    snprintf(url, sizeof(url),
             "%s?latitude=%s&longitude=%s"
             "&current=temperature_2m,relative_humidity_2m,wind_speed_10m,weather_code"
             "&daily=weather_code,temperature_2m_max,temperature_2m_min"
             "&forecast_days=3&timezone=auto", WEATHER_URL, lat, lon);

    for (attempt = 0; attempt < HTTP_RETRY_MAX; attempt++) {
        if (APP_ERR_NONE == http_get_json(url) &&
            APP_ERR_NONE == app_weather_parse_now(g_http_buf, out)) {
            /* same response carries the 3-day forecast - cache it */
            (void)app_weather_parse_daily(g_http_buf, g_days);
            LOG(LOG_LVL_INFO, "[WEA] %s %dC %d%% %d(0.1km/h) code=%ld\r\n",
                out->text, out->temperature, out->humidity,
                out->wind_speed, (long)out->weather_code);
            return APP_ERR_NONE;
        }
        if (attempt + 1 < HTTP_RETRY_MAX) {
            OS_MsDelay(backoff_ms);
            backoff_ms *= 2;
            if (backoff_ms > 30000) {
                backoff_ms = 30000;
            }
        }
    }
    return APP_ERR_NETWORK;
}

static void weather_do_refresh(uint8_t relocate)
{
    app_location_t loc;
    app_weather_t  w;
    app_msg_t      msg;

    /* fw131: portal pause. Re-arming the provisioning portal on an
     * ONLINE device (AT+WEBSERVER=1 after a successful join) must not
     * race new TLS fetches: bench 2026-11-26 18:21 (fw130) - the locate
     * + weather chain held its peak wolfSSL footprint while the portal
     * spawned, the heap hit 176 bytes and the next small allocation
     * asserted the device dead. While paused, skip the fetch entirely
     * (the hourly tick re-fires later); a pending relocate request is
     * kept for the resume. Cleared by the core on join success / web
     * stop. */
    if (g_weather.portal_pause) {
        LOG(LOG_LVL_INFO, "[WEA] fetch skipped - portal active (fw131)\r\n");
        return;
    }

    g_weather.busy = 1;
    OS_MutexLock(&g_weather.lock, OS_WAIT_FOREVER);
    w = g_weather.cache;
    OS_MutexUnlock(&g_weather.lock);

    if (APP_ERR_NONE != app_config_get_location(&loc)) {
        memset(&loc, 0, sizeof(loc));
    }

    /* D6: relocate ONLY on WiFi (re)connect, or when no cached location exists */
    if (relocate || !loc.valid) {
        app_location_t fresh;
        if (APP_ERR_NONE == app_weather_locate(&fresh)) {
            loc = fresh;
            (void)app_config_set_location(&loc);
            OS_MutexLock(&g_weather.lock, OS_WAIT_FOREVER);
            g_weather.loc = loc;
            OS_MutexUnlock(&g_weather.lock);
            (void)app_time_set_tz(loc.tz_hour);
            memset(&msg, 0, sizeof(msg));
            msg.id          = APP_EVT_LOCATION_READY;
            msg.u.location  = loc;
            (void)app_core_post(&msg);
        } else {
            LOG(LOG_LVL_WARN, "[WEA] locate failed, use cached\r\n");
        }
    }

    if (loc.valid) {
        if (APP_ERR_NONE == app_weather_fetch(&loc, &w)) {
            OS_MutexLock(&g_weather.lock, OS_WAIT_FOREVER);
            g_weather.cache = w;
            OS_MutexUnlock(&g_weather.lock);
            memset(&msg, 0, sizeof(msg));
            msg.id         = APP_EVT_WEATHER_UPDATED;
            msg.u.weather  = w;
            (void)app_core_post(&msg);
        } else {
            OS_MutexLock(&g_weather.lock, OS_WAIT_FOREVER);
            g_weather.cache.valid = 0;
            w = g_weather.cache;
            OS_MutexUnlock(&g_weather.lock);
            memset(&msg, 0, sizeof(msg));
            msg.id         = APP_EVT_WEATHER_UPDATED;
            msg.u.weather  = w;
            (void)app_core_post(&msg);
            LOG(LOG_LVL_WARN, "[WEA] fetch failed, cache marked invalid\r\n");
        }
    } else {
        LOG(LOG_LVL_WARN, "[WEA] no location available, skip fetch\r\n");
    }

    if (g_weather.cb) {
        g_weather.cb(&w, g_weather.cb_arg);
    }
    g_weather.busy = 0;
}

static void weather_task_entry(void *params)
{
    (void)params;

    while (1) {
        uint32_t wait_ms = app_time_secs_to_next_hour() * 1000u;
        uint8_t  relocate = 0;
        OS_Status st = OS_SemaphoreWait(&g_weather.sem, wait_ms);

        if (st == OS_OK) {
            OS_MutexLock(&g_weather.lock, OS_WAIT_FOREVER);
            relocate = g_weather.req_relocate;
            g_weather.req_relocate = 0;
            OS_MutexUnlock(&g_weather.lock);
            LOG(LOG_LVL_INFO, "[WEA] refresh requested (relocate=%d)\r\n", relocate);
        } else {
            /* timeout == local hour tick: weather only, no locate (D6) */
            LOG(LOG_LVL_INFO, "[WEA] hour tick refresh\r\n");
            (void)app_core_post_simple(APP_EVT_HOUR_TICK);
            relocate = 0;
        }
        weather_do_refresh(relocate);
    }
}

int app_weather_init(void)
{
    app_location_t loc;

    memset(&g_weather, 0, sizeof(g_weather));
    OS_SemaphoreCreate(&g_weather.sem, 0, 1);
    OS_MutexCreate(&g_weather.lock);
    memset(&g_weather.cache, 0, sizeof(g_weather.cache));
    g_weather.cache.temperature  = APP_TEMP_INVALID;
    g_weather.cache.humidity     = APP_HUM_INVALID;
    g_weather.cache.wind_speed   = APP_WIND_INVALID;
    g_weather.cache.valid        = 0;

    if (APP_ERR_NONE == app_config_get_location(&loc)) {
        g_weather.loc = loc;
    }
    if (OS_OK != OS_ThreadCreate(&g_weather.thread, "WeatherTask",
                                 weather_task_entry, NULL,
                                 OS_PRIORITY_BELOW_NORMAL, WEATHER_TASK_STACK)) {
        /* Silent failure here would leave app_weather_refresh_now() posting
         * to a semaphore nobody waits on - i.e. "connected but nothing is
         * ever fetched". Make it visible. */
        LOG(LOG_LVL_ERROR, "[WEA] WeatherTask create failed (heap?)\r\n");
        return APP_ERR_NO_MEM;
    }
    LOG(LOG_LVL_INFO, "[WEA] task up\r\n");
    return APP_ERR_NONE;
}

int app_weather_reg_update_cb(app_weather_update_cb_t cb, void *arg)
{
    g_weather.cb     = cb;
    g_weather.cb_arg = arg;
    return APP_ERR_NONE;
}

int app_weather_refresh_now(uint8_t relocate)
{
    OS_MutexLock(&g_weather.lock, OS_WAIT_FOREVER);
    if (relocate) {
        g_weather.req_relocate = 1;
    }
    OS_MutexUnlock(&g_weather.lock);
    OS_SemaphoreRelease(&g_weather.sem);
    return APP_ERR_NONE;
}

void app_weather_portal_pause(int on)
{
    /* fw131: see weather_do_refresh - the core pauses the TLS machinery
     * while the provisioning portal (re)arms on a live device. */
    g_weather.portal_pause = (on) ? 1 : 0;
    if (!on) {
        /* resume: fire one refresh so a paused tick is not lost */
        (void)app_weather_refresh_now(0);
    }
}

int app_weather_get(app_weather_t *out)
{
    if (!out) {
        return APP_ERR_PARAM;
    }
    OS_MutexLock(&g_weather.lock, OS_WAIT_FOREVER);
    *out = g_weather.cache;
    OS_MutexUnlock(&g_weather.lock);
    return APP_ERR_NONE;
}

int app_weather_get_days(app_wx_day_t out[3])
{
    if (!out) {
        return APP_ERR_PARAM;
    }
    OS_MutexLock(&g_weather.lock, OS_WAIT_FOREVER);
    memcpy(out, g_days, 3 * sizeof(app_wx_day_t));
    OS_MutexUnlock(&g_weather.lock);
    return APP_ERR_NONE;
}

int app_weather_get_location(app_location_t *out)
{
    if (!out) {
        return APP_ERR_PARAM;
    }
    OS_MutexLock(&g_weather.lock, OS_WAIT_FOREVER);
    *out = g_weather.loc;
    OS_MutexUnlock(&g_weather.lock);
    return APP_ERR_NONE;
}

int app_weather_is_refreshing(uint8_t *yes)
{
    if (!yes) {
        return APP_ERR_PARAM;
    }
    *yes = g_weather.busy;
    return APP_ERR_NONE;
}

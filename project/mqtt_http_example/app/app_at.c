#include <string.h>
#include <stdio.h>

#include "app_at.h"
#include "app_core.h"
#include "app_config.h"
#include "app_time.h"
#include "app_weather.h"
#include "app_wifi.h"
#include "ln_at.h"
#include "utils/debug/log.h"

static void at_ok(void)
{
    ln_at_printf(LN_AT_RET_OK_STR);
}

static void at_err(void)
{
    ln_at_printf(LN_AT_RET_ERR_STR);
}

/* ------------------------------- queries -------------------------------- */

static ln_at_err_t at_time_get(const char *name)
{
    char tstr[32] = {0};
    app_time_info_t info = {0};

    (void)name;
    (void)app_time_format_local(tstr, sizeof(tstr), "%Y-%m-%d %H:%M:%S");
    (void)app_time_get_info(&info);
    ln_at_printf("+TIME:\"%s\",%ld,%d\r\n",
                 tstr, (long)(info.tz_hour * 3600L), info.synced);
    at_ok();
    return LN_AT_ERR_NONE;
}

static ln_at_err_t at_netstate_get(const char *name)
{
    app_ctx_t ctx;

    (void)name;
    (void)app_core_get_ctx(&ctx);
    ln_at_printf("+NETSTATE:%d,\"%s\",\"%s\",%d\r\n",
                 (int)ctx.net_state, ctx.cred.ssid, ctx.ip, (int)ctx.rssi);
    at_ok();
    return LN_AT_ERR_NONE;
}

static ln_at_err_t at_weather_get(const char *name)
{
    app_weather_t w;

    (void)name;
    (void)app_weather_get(&w);
    /* wx enum per doc 6.3.3; valid=0 forces UNKNOWN(0) - no UTF-8 text
     * crosses the AT link, the MCU maps the enum itself. */
    ln_at_printf("+WEATHER:%d,%d,%d,%u,%ld,%d\r\n",
                 w.valid ? (int)app_weather_wmo_enum((int)w.weather_code)
                         : (int)APP_WX_UNKNOWN,
                 (int)w.temperature, (int)w.humidity,
                 (unsigned)w.wind_speed, (long)w.update_utc, (int)w.valid);
    at_ok();
    return LN_AT_ERR_NONE;
}

static ln_at_err_t at_location_get(const char *name)
{
    app_ctx_t ctx;

    (void)name;
    (void)app_core_get_ctx(&ctx);
    ln_at_printf("+LOCATION:\"%s\",\"%s\",%ld,%ld,%d\r\n",
                 ctx.location.city, ctx.location.timezone,
                 (long)(ctx.location.lat * 10000),
                 (long)(ctx.location.lon * 10000),
                 (int)ctx.location.tz_hour);
    at_ok();
    return LN_AT_ERR_NONE;
}

static ln_at_err_t at_webserver_get(const char *name)
{
    app_ctx_t ctx;
    uint8_t sta_num = 0;

    (void)name;
    (void)app_core_get_ctx(&ctx);
    (void)app_wifi_get_sta_num(&sta_num);
    ln_at_printf("+WEBSERVER:%d,%lu,%d\r\n",
                 (int)ctx.webcfg_running, (unsigned long)ctx.webcfg_timeout_sec,
                 (int)sta_num);
    at_ok();
    return LN_AT_ERR_NONE;
}

/* ------------------------------- settings ------------------------------- */

static ln_at_err_t at_webserver_set(uint8_t para_num, const char *name)
{
    bool is_default = false;
    int en = 0;
    int timeout = 0;
    app_msg_t msg;

    LOG(LOG_LVL_INFO, "!%s %d\r\n", name, para_num);
    (void)name;
    if (para_num < 1 || para_num > 2) {
        at_err();
        return LN_AT_ERR_NONE;
    }
    if (LN_AT_PSR_ERR_NONE != ln_at_parser_get_int_param(1, &is_default, &en)) {
        at_err();
        return LN_AT_ERR_NONE;
    }
    if (en != 0 && en != 1) {
        at_err();
        return LN_AT_ERR_NONE;
    }
    if (para_num == 2) {
        if (LN_AT_PSR_ERR_NONE != ln_at_parser_get_int_param(2, &is_default, &timeout) ||
            timeout <= 0) {
            at_err();
            return LN_AT_ERR_NONE;
        }
        (void)app_config_set_webcfg_timeout((uint32_t)timeout);
    }

    memset(&msg, 0, sizeof(msg));
    msg.id   = APP_EVT_AT_WEBCFG_REQ;
    msg.u.u8 = (uint8_t)en;
    (void)app_core_post(&msg);
    at_ok();
    return LN_AT_ERR_NONE;
}

/* ------------------------------- exec ----------------------------------- */

static ln_at_err_t at_weather_refresh_exec(const char *name)
{
    (void)name;
    (void)app_core_post_simple(APP_EVT_AT_REFRESH_REQ);
    at_ok();
    return LN_AT_ERR_NONE;
}

static ln_at_err_t at_factory_exec(const char *name)
{
    (void)name;
    (void)app_core_post_simple(APP_EVT_AT_FACTORY_REQ);
    at_ok();
    return LN_AT_ERR_NONE;
}

/* ------------------------------- URC ------------------------------------ */

int app_at_urc_netstate(app_net_state_t st, const char *ssid,
                        const char *ip, int8_t rssi)
{
    ln_at_printf("+NETSTATE:%d,\"%s\",\"%s\",%d\r\n",
                 (int)st, ssid ? ssid : "", ip ? ip : "", (int)rssi);
    return APP_ERR_NONE;
}

int app_at_urc_weather(const app_weather_t *w)
{
    if (!w) {
        return APP_ERR_PARAM;
    }
    ln_at_printf("+WEATHER:%d,%d,%d,%u,%ld,%d\r\n",
                 w->valid ? (int)app_weather_wmo_enum((int)w->weather_code)
                          : (int)APP_WX_UNKNOWN,
                 (int)w->temperature, (int)w->humidity,
                 (unsigned)w->wind_speed, (long)w->update_utc, (int)w->valid);
    return APP_ERR_NONE;
}

int app_at_urc_location(const app_location_t *loc)
{
    if (!loc) {
        return APP_ERR_PARAM;
    }
    ln_at_printf("+LOCATION:\"%s\",\"%s\",%ld,%ld,%d\r\n",
                 loc->city, loc->timezone,
                 (long)(loc->lat * 10000), (long)(loc->lon * 10000),
                 (int)loc->tz_hour);
    return APP_ERR_NONE;
}

int app_at_urc_webcfg(uint8_t event, const char *ssid)
{
    ln_at_printf("+WEBCFG:%d,\"%s\"\r\n", (int)event, ssid ? ssid : "");
    return APP_ERR_NONE;
}

int app_at_init(void)
{
    /* nothing to do: LN_AT_CMD_REG places handlers in the linker section */
    return APP_ERR_NONE;
}

LN_AT_CMD_REG(TIME,           at_time_get,        NULL,               NULL, NULL);
LN_AT_CMD_REG(NETSTATE,       at_netstate_get,    NULL,               NULL, NULL);
LN_AT_CMD_REG(WEATHER,        at_weather_get,     NULL,               NULL, NULL);
LN_AT_CMD_REG(LOCATION,       at_location_get,    NULL,               NULL, NULL);
LN_AT_CMD_REG(WEBSERVER,      at_webserver_get,   at_webserver_set,   NULL, NULL);
LN_AT_CMD_REG(WEATHERREFRESH, NULL,               NULL,               NULL, at_weather_refresh_exec);
LN_AT_CMD_REG(FACTORY,        NULL,               NULL,               NULL, at_factory_exec);

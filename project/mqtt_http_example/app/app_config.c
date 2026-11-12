#include <string.h>
#include <stdio.h>

#include "app_config.h"
#include "ln_kv_api.h"
#include "utils/system_parameter.h"
#include "utils/debug/log.h"
#include "wifi.h"

#define KV_STA_SSID        "duka.sta.ssid"
#define KV_STA_PWD         "duka.sta.pwd"
#define KV_LOCATION        "duka.loc"
#define KV_WEB_TIMEOUT     "duka.web.timeout"

#define DEFAULT_WEB_TIMEOUT (180u)

/* Factory/bench test credential burned into sysparam on test units
 * (components/utils/sysparam_factory_setting.h: TARGET_AP_SSID/PWD).
 * A device still carrying it was never actually provisioned: treat it as
 * "no credentials" - no boot join, no background reconnect. Reference the
 * SDK macro so a vendor change of the factory default auto-tracks. */
#include "utils/sysparam_factory_setting.h"
#define FACTORY_TEST_SSID TARGET_AP_SSID

static int cred_is_factory_test(const app_wifi_cred_t *c)
{
    return (0 == strcmp(c->ssid, FACTORY_TEST_SSID));
}

static int kv_get_str(const char *key, char *buf, size_t len)
{
    size_t vlen = 0;

    if (!key || !buf || len < 2) {
        return APP_ERR_PARAM;
    }
    memset(buf, 0, len);
    if (ln_kv_has_key(key) != 1) {
        return APP_ERR_NOT_READY;
    }
    if (KV_ERR_NONE != ln_kv_get(key, buf, len - 1, &vlen)) {
        return APP_ERR_STORE;
    }
    if (vlen >= len) {
        vlen = len - 1;
    }
    buf[vlen] = '\0';
    return APP_ERR_NONE;
}

static int kv_set_str(const char *key, const char *val)
{
    if (!key || !val) {
        return APP_ERR_PARAM;
    }
    if (KV_ERR_NONE != ln_kv_set(key, (const void *)val, strlen(val) + 1)) {
        return APP_ERR_STORE;
    }
    return APP_ERR_NONE;
}

static int sysparam_write_cred(const app_wifi_cred_t *cred)
{
    wifi_sta_connect_t conn = {0};

    conn.ssid      = (char *)cred->ssid;
    conn.pwd       = (char *)cred->pwd;
    conn.bssid     = NULL;
    conn.psk_value = NULL;

    /* sysparam_sta_conn_cfg_update() copies ssid/pwd out of cfg */
    if (SYSPARAM_ERR_NONE != sysparam_sta_conn_cfg_update(&conn)) {
        return APP_ERR_STORE;
    }
    sysparam_poweron_wifi_mode_update(WIFI_MODE_AP_STATION);
    sysparam_poweron_auto_conn_update(1);
    return APP_ERR_NONE;
}

int app_config_init(void)
{
    uint32_t timeout = 0;

    if (APP_ERR_NONE != app_config_get_webcfg_timeout(&timeout)) {
        (void)app_config_set_webcfg_timeout(DEFAULT_WEB_TIMEOUT);
    }
    return APP_ERR_NONE;
}

int app_config_get_cred(app_wifi_cred_t *out)
{
    char ssid[APP_SSID_MAX_LEN] = {0};
    char pwd[APP_PWD_MAX_LEN]   = {0};
    int kv_ssid_ok, kv_pwd_ok;

    if (!out) {
        return APP_ERR_PARAM;
    }
    memset(out, 0, sizeof(*out));

    /* KV stores ssid and pwd as two independent keys: a torn clear/write
     * (AT+FACTORY deletes them one by one, set_cred writes them one by
     * one) can leave ssid present with pwd missing. The old code ignored
     * the pwd read result and silently joined a WPA2 router with an EMPTY
     * password: association succeeds (802.11 auth is open under WPA2-PSK),
     * the EAPOL handshake never completes, and the AP deauths ~4 s later
     * - mapped to WRONG_PWD and retried forever (bench 2026-11-12 10:23).
     * A FAILED pwd read now means "KV torn" -> fall back to the stack's
     * own (sysparam) copy. An empty pwd that reads back fine is honored:
     * an open network is a legal configuration (web_parse_plain_body). */
    kv_ssid_ok = (APP_ERR_NONE == kv_get_str(KV_STA_SSID, ssid, sizeof(ssid)));
    kv_pwd_ok  = (APP_ERR_NONE == kv_get_str(KV_STA_PWD, pwd, sizeof(pwd)));

    if (kv_ssid_ok && kv_pwd_ok) {
        snprintf(out->ssid, sizeof(out->ssid), "%s", ssid);
        snprintf(out->pwd,  sizeof(out->pwd),  "%s", pwd);
        if (cred_is_factory_test(out)) {
            LOG(LOG_LVL_INFO, "[CFG] factory test cred \"%s\" ignored\r\n",
                FACTORY_TEST_SSID);
            memset(out, 0, sizeof(*out));
            return APP_ERR_NOT_READY;
        }
        return APP_ERR_NONE;
    }

    /* fall back to the Wi-Fi stack's own stored credentials */
    {
        char sp_ssid[SSID_MAX_LEN]       = {0};
        char sp_pwd[PASSWORD_MAX_LEN]    = {0};
        uint8_t sp_bssid[BSSID_LEN]      = {0};
        wifi_sta_connect_t conn = {0};

        conn.ssid  = sp_ssid;
        conn.pwd   = sp_pwd;
        conn.bssid = sp_bssid;
        if (SYSPARAM_ERR_NONE != sysparam_sta_conn_cfg_get(&conn)) {
            return APP_ERR_NOT_READY;
        }
        if (sp_ssid[0] == '\0') {
            return APP_ERR_NOT_READY;
        }
        snprintf(out->ssid, sizeof(out->ssid), "%s", sp_ssid);
        snprintf(out->pwd,  sizeof(out->pwd),  "%s", sp_pwd);
        if (cred_is_factory_test(out)) {
            LOG(LOG_LVL_INFO, "[CFG] factory test cred \"%s\" ignored\r\n",
                FACTORY_TEST_SSID);
            memset(out, 0, sizeof(*out));
            return APP_ERR_NOT_READY;
        }

        /* self-heal a torn KV pair so the next boot takes the KV path */
        if (kv_ssid_ok != kv_pwd_ok) {
            LOG(LOG_LVL_WARN,
                "[CFG] torn KV cred (ssid=%d pwd=%d), healed from sysparam\r\n",
                kv_ssid_ok, kv_pwd_ok);
            (void)kv_set_str(KV_STA_SSID, out->ssid);
            (void)kv_set_str(KV_STA_PWD, out->pwd);
        }
        return APP_ERR_NONE;
    }
}

int app_config_set_cred(const app_wifi_cred_t *in)
{
    if (!in || in->ssid[0] == '\0') {
        return APP_ERR_PARAM;
    }
    if (APP_ERR_NONE != sysparam_write_cred(in)) {
        LOG(LOG_LVL_ERROR, "[CFG] sysparam write cred failed\r\n");
        return APP_ERR_STORE;
    }
    if (APP_ERR_NONE != kv_set_str(KV_STA_SSID, in->ssid)) {
        return APP_ERR_STORE;
    }
    if (APP_ERR_NONE != kv_set_str(KV_STA_PWD, in->pwd)) {
        return APP_ERR_STORE;
    }
    return APP_ERR_NONE;
}

int app_config_clear_cred(void)
{
    app_wifi_cred_t empty = {0};

    (void)sysparam_write_cred(&empty);
    (void)ln_kv_del(KV_STA_SSID);
    (void)ln_kv_del(KV_STA_PWD);
    (void)app_config_clear_location();
    return APP_ERR_NONE;
}

int app_config_has_cred(uint8_t *yes)
{
    app_wifi_cred_t cred = {0};

    if (!yes) {
        return APP_ERR_PARAM;
    }
    *yes = (APP_ERR_NONE == app_config_get_cred(&cred) && cred.ssid[0] != '\0') ? 1 : 0;
    return APP_ERR_NONE;
}

int app_config_get_location(app_location_t *out)
{
    size_t vlen = 0;

    if (!out) {
        return APP_ERR_PARAM;
    }
    memset(out, 0, sizeof(*out));
    if (ln_kv_has_key(KV_LOCATION) != 1) {
        return APP_ERR_NOT_READY;
    }
    if (KV_ERR_NONE != ln_kv_get(KV_LOCATION, out, sizeof(*out), &vlen)) {
        return APP_ERR_STORE;
    }
    if (vlen != sizeof(*out) || !out->valid) {
        memset(out, 0, sizeof(*out));
        return APP_ERR_NOT_READY;
    }
    return APP_ERR_NONE;
}

int app_config_set_location(const app_location_t *in)
{
    if (!in) {
        return APP_ERR_PARAM;
    }
    if (KV_ERR_NONE != ln_kv_set(KV_LOCATION, (const void *)in, sizeof(*in))) {
        return APP_ERR_STORE;
    }
    return APP_ERR_NONE;
}

int app_config_clear_location(void)
{
    (void)ln_kv_del(KV_LOCATION);
    return APP_ERR_NONE;
}

int app_config_get_webcfg_timeout(uint32_t *sec)
{
    uint32_t v = 0;
    size_t vlen = 0;

    if (!sec) {
        return APP_ERR_PARAM;
    }
    if (ln_kv_has_key(KV_WEB_TIMEOUT) != 1) {
        return APP_ERR_NOT_READY;
    }
    if (KV_ERR_NONE != ln_kv_get(KV_WEB_TIMEOUT, &v, sizeof(v), &vlen) ||
        vlen != sizeof(v) || v == 0) {
        return APP_ERR_STORE;
    }
    *sec = v;
    return APP_ERR_NONE;
}

int app_config_set_webcfg_timeout(uint32_t sec)
{
    if (sec == 0) {
        return APP_ERR_PARAM;
    }
    if (KV_ERR_NONE != ln_kv_set(KV_WEB_TIMEOUT, (const void *)&sec, sizeof(sec))) {
        return APP_ERR_STORE;
    }
    return APP_ERR_NONE;
}

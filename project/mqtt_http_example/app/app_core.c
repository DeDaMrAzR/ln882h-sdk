#include <string.h>
#include <stdio.h>

#include "app_core.h"
#include "app_config.h"
#include "app_wifi.h"
#include "app_web.h"
#include "app_captive_dns.h"
#include "app_time.h"
#include "app_weather.h"
#include "app_at.h"
#include "osal/osal.h"
#include "utils/debug/log.h"

#define CORE_QUEUE_LEN        (16)
#define CORE_POLL_MS          (1000)
#define WEB_STOP_DELAY_MS     (1200)   /* plus 300ms in app_web = ~1.5s (A8) */

typedef struct {
    OS_Queue_t  queue;
    OS_Mutex_t  lock;
    app_ctx_t   ctx;
    uint32_t    webcfg_elapsed_s;
    /* Set on APP_EVT_WIFI_CRED_RECEIVED (POSTed credentials): the next
     * successful connect result closes the portal (D2). A boot/auto join
     * success keeps it - the portal is always-on at power-on (D7 v3). */
    uint8_t     portal_cred_pending;
    uint8_t     webcfg_timeout_reported;  /* one URC per webcfg session */
} app_core_ctx_t;

static app_core_ctx_t g_core = {0};

/* defined in app_wifi.c; set by the SDK AT layer (AT+CWSAP) */
extern volatile uint8_t g_apsta_need_restart;

int app_core_post(const app_msg_t *msg)
{
    if (!msg) {
        return APP_ERR_PARAM;
    }
    if (OS_OK != OS_QueueSend(&g_core.queue, (void *)msg, OS_WAIT_FOREVER)) {
        return APP_ERR_STATE;
    }
    return APP_ERR_NONE;
}

int app_core_post_simple(app_event_t id)
{
    app_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.id = id;
    return app_core_post(&msg);
}

int app_core_get_ctx(app_ctx_t *out)
{
    if (!out) {
        return APP_ERR_PARAM;
    }
    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    *out = g_core.ctx;
    OS_MutexUnlock(&g_core.lock);
    return APP_ERR_NONE;
}

app_net_state_t app_core_get_state(void)
{
    app_net_state_t st;
    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    st = g_core.ctx.net_state;
    OS_MutexUnlock(&g_core.lock);
    return st;
}

int app_core_set_net_state(app_net_state_t state)
{
    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    g_core.ctx.net_state = state;
    OS_MutexUnlock(&g_core.lock);
    return APP_ERR_NONE;
}

int app_core_set_ip(const char *ip)
{
    if (!ip) {
        return APP_ERR_PARAM;
    }
    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    snprintf(g_core.ctx.ip, sizeof(g_core.ctx.ip), "%s", ip);
    OS_MutexUnlock(&g_core.lock);
    return APP_ERR_NONE;
}

int app_core_set_cred(const app_wifi_cred_t *cred)
{
    if (!cred) {
        return APP_ERR_PARAM;
    }
    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    g_core.ctx.cred = *cred;
    OS_MutexUnlock(&g_core.lock);
    return APP_ERR_NONE;
}

/* D8: app_wifi only emits NET_STATE_CHANGED when the enum changes, so the
 * event itself is the debounce; publish every transition without dropping. */
static void core_publish_state(app_net_state_t st)
{
    app_ctx_t snap;

    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    if (g_core.ctx.net_state == st) {
        OS_MutexUnlock(&g_core.lock);
        return;
    }
    g_core.ctx.net_state = st;
    snap = g_core.ctx;
    OS_MutexUnlock(&g_core.lock);

    (void)app_at_urc_netstate(st, snap.cred.ssid, snap.ip, snap.rssi);
    LOG(LOG_LVL_INFO, "[CORE] net state -> %d\r\n", st);
}

/* D7 v4 (2026-11-12): the AP PLANE (SoftAP BSS + dhcpd) is power-on
 * always-on and is healed by the health check below; the WEB PLANE
 * (captive DNS + HTTP) is AT-gated only (AT+WEBSERVER=1/0) and never
 * starts at boot. The retired webcfg bring-up task/pacing (13.21) and
 * the quiesce/reconnect_stop at web start (13.17) are gone: the STA
 * reconnect task keeps running through web mode by design - only a
 * POST join briefly shares conn_lock with it. */
#define WEBCFG_HEALTH_PERIOD_S       (15)

/* WEB PLANE only (D7 v4): start the captive DNS + HTTP services. The AP
 * plane (BSS + dhcpd) has been up since power-on; both ensure-calls are
 * no-ops unless something tore it down (the health check heals that too).
 * Deliberately NO quiesce / NO reconnect_stop: the STA reconnect task
 * keeps retrying through web mode; a POST join only shares conn_lock. */
static void core_start_webcfg(void)
{
    uint32_t timeout = 180;
    int dns_ret;
    int web_ret;

    if (g_core.ctx.webcfg_running) {
        return;
    }
    /* The portal is ALWAYS served from PURE AP on this lib: any AP-role
     * data frame while the STA role is associated trips HW err EC=1 -
     * the FW kicks the phone, restarts the BSS on its DEFAULT channel
     * (invisible channel split) and every later association fails with
     * status 11. Seen with the DHCP OFFER (18:10) and the DNS reply
     * (18:18), both while the STA was associated/reconnecting. Pure AP
     * has no STA role and is proven reliable. start_ap_only() is
     * idempotent when pure AP is already up; otherwise it tears the
     * running APSTA (the uplink pauses for the session - the POST join
     * or the post-stop reconnect brings it back). */
    if (!app_wifi_in_pure_ap()) {
        LOG(LOG_LVL_INFO, "[CORE] portal served from pure AP\r\n");
    }
    (void)app_wifi_start_ap_only();

    /* While the web plane is up, provisioning owns the STA story: stop
     * the background reconnect loop - every retry's MAC reset tears the
     * BSS once (the SSID blink the bench complained about) right while a
     * phone may be provisioning. Clear an in-flight join's FW state too,
     * but only if a join was ever armed: a disconnect WID into a
     * never-armed STA wedges the SoftAP TX path (13.10 suspicion 2).
     * core_stop_webcfg() resumes the loop unless already online. */
    if (app_wifi_join_ever_issued()) {
        app_wifi_quiesce_sta();
    }
    app_wifi_reconnect_stop();

    (void)app_config_get_webcfg_timeout(&timeout);
    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    g_core.ctx.webcfg_running     = 1;
    g_core.ctx.webcfg_timeout_sec = timeout;
    OS_MutexUnlock(&g_core.lock);
    g_core.webcfg_elapsed_s        = 0;
    g_core.webcfg_timeout_reported = 0;

    (void)app_at_urc_webcfg(APP_WEBCFG_EVT_START, "");
    dns_ret = app_captive_dns_start();
    web_ret = app_web_start();
    LOG(LOG_LVL_INFO, "[CORE] web services up (dns=%d web=%d)\r\n",
        dns_ret, web_ret);
}

/* WEB PLANE only: stop DNS + HTTP. The SoftAP/dhcpd keep running (the AP
 * plane is power-on always-on); associated phones simply lose the portal. */
static void core_stop_webcfg(void)
{
    if (!g_core.ctx.webcfg_running) {
        return;
    }
    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    g_core.ctx.webcfg_running = 0;
    OS_MutexUnlock(&g_core.lock);
    g_core.webcfg_elapsed_s = 0;
    g_core.portal_cred_pending = 0;

    (void)app_web_stop();
    (void)app_captive_dns_stop();
    LOG(LOG_LVL_INFO, "[CORE] web services stopped (SoftAP untouched)\r\n");

    /* Resume the background reconnect that core_start_webcfg() paused,
     * unless already online (e.g. provisioning just succeeded - spawning
     * the task there would only fire a redundant reconnect URC). The
     * task self-exits at once on missing credentials. */
    {
        uint8_t online = 0;
        if (APP_ERR_NONE != app_wifi_is_online(&online) || !online) {
            (void)app_wifi_reconnect_start();
        }
    }
}

static void core_factory_reset(void)
{
    (void)app_config_clear_cred();
    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    memset(&g_core.ctx.cred, 0, sizeof(g_core.ctx.cred));
    memset(&g_core.ctx.location, 0, sizeof(g_core.ctx.location));
    OS_MutexUnlock(&g_core.lock);
    /* The running reconnect task still holds the OLD credential - stop it;
     * new credentials arrive via the portal POST join. */
    app_wifi_reconnect_stop();
    core_stop_webcfg();   /* restart a clean web session if one was running */
    core_start_webcfg();
}

static void core_check_ap_reload(void)
{
    if (g_apsta_need_restart) {
        g_apsta_need_restart = 0;
        LOG(LOG_LVL_INFO, "[CORE] AT+CWSAP requested SoftAP reload\r\n");
        (void)app_wifi_ap_reload();
    }
}

/* AP PLANE health (D7 v4): the SoftAP is power-on always-on, so this runs
 * regardless of the web services. A STA join / MAC reset can tear the AP
 * BSS down; the reference supervisor uses a hardware beacon witness, here
 * we use the observable equivalent (AP netif UP + dhcpd task running) and
 * reload. */
static void core_check_softap_health(void)
{
    static uint16_t ticks    = 0;
    static uint8_t  dead_cnt = 0;
    static uint8_t  cooldown = 0;
    uint8_t ready;
    uint8_t engine;

    if (++ticks < WEBCFG_HEALTH_PERIOD_S) {
        return;
    }
    ticks = 0;
    if (!app_wifi_ap_plane_active()) {
        dead_cnt = 0;
        return;
    }
    if (app_wifi_join_in_progress()) {
        /* A join (POST / reconnect retry) is driving the radio: its MAC
         * reset tears the BSS down BY DESIGN and the join's own settle
         * path re-arms the SoftAP afterwards (reference supervisor
         * contract). A reload fired from here would land inside the
         * join's scan/reset window and abort it. */
        dead_cnt = 0;
        return;
    }
    if (cooldown > 0) {
        cooldown--;
        return;
    }

    ready  = app_wifi_softap_is_ready();
    engine = app_wifi_softap_engine_alive();
    LOG(LOG_LVL_INFO, "[CORE] ap health: netif_ready=%d ap_engine=%d\r\n",
        ready, engine);

    if (ready && !engine) {
        /* netif/DHCP look fine but a join's MAC reset killed the BSS.
         * LIGHT rearm only (no deauth/netif cycle): the heavy reload tears
         * this lib's cross-wired router station entry and kills the
         * uplink (bench 17:39/17:59). Require 3 consecutive samples (45 s)
         * before touching the radio. */
        if (++dead_cnt >= 3) {
            dead_cnt = 0;
            cooldown = 4;   /* 4 * 15 s = 60 s between rearm attempts */
            LOG(LOG_LVL_WARN, "[CORE] SoftAP BSS torn down, rearming\r\n");
            (void)app_wifi_softap_rearm_bss();
        }
        return;
    }
    dead_cnt = 0;
    if (!ready) {
        cooldown = 4;
        LOG(LOG_LVL_WARN, "[CORE] webcfg SoftAP lost, reloading\r\n");
        (void)app_wifi_ap_reload();
    } else if (app_wifi_channel_split()) {
        /* Reference supervisor parity: the SoftAP must sit on the STA's
         * channel once it is associated - a split means the BSS started
         * before the join landed. start_softap() follows the STA channel,
         * so the reload re-homes it. */
        cooldown = 4;
        LOG(LOG_LVL_WARN, "[CORE] SoftAP channel split, reloading\r\n");
        (void)app_wifi_ap_reload();
    }
}

static void core_check_webcfg_timeout(void)
{
    app_ctx_t snap;

    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    snap = g_core.ctx;
    OS_MutexUnlock(&g_core.lock);

    if (!snap.webcfg_running) {
        return;
    }
    if (g_core.webcfg_timeout_reported) {
        /* One URC per webcfg session (A11): the portal is always-on at
         * power-on now (D7 v3) - repeating every 180 s forever would be
         * pure noise on the AT link. */
        return;
    }
    g_core.webcfg_elapsed_s += CORE_POLL_MS / 1000;
    if (g_core.webcfg_elapsed_s >= snap.webcfg_timeout_sec) {
        g_core.webcfg_timeout_reported = 1;
        /* D10=A / A11: report but KEEP the AP and web server alive */
        (void)app_at_urc_webcfg(APP_WEBCFG_EVT_TIMEOUT, "");
        LOG(LOG_LVL_INFO, "[CORE] web config session timeout\r\n");
    }
}

/* Set when APP_EVT_GOT_IP is first handled (normal or adopted); keeps the
 * late-success poll below from re-raising it every second afterwards. */
static uint8_t g_core_got_ip_seen = 0;

static void core_handle_got_ip(void)
{
    /* Chain marker: if this line is missing after "[WIFI] connected", the
     * GOT_IP event never reached the core task (queue/event bug); if it is
     * present but nothing follows, the break is in SNTP / weather task. */
    LOG(LOG_LVL_INFO, "[CORE] got IP -> SNTP + weather refresh\r\n");
    g_core_got_ip_seen = 1;
    (void)app_time_sync_sntp(2000);
    /* D6: first attach counts as a (re)connect -> location is refreshed */
    (void)app_weather_refresh_now(1);
}

/* app_wifi_connect() can only judge inside its window (+settle) budget, but
 * the FW join may land after the verdict (bench 2026-11-11 17:44: verdict
 * NO_IP at 43.506, DHCP address at 44.287). Poll for the late success and
 * adopt it: persist pending credentials, publish CONNECTED, raise GOT_IP,
 * and close the portal if one was opened by the misjudged failure. */
static void core_check_sta_online(void)
{
    app_ctx_t snap;
    uint8_t online = 0;
    char ip[APP_IP_MAX_LEN] = {0};

    if (g_core_got_ip_seen || app_wifi_join_in_progress()) {
        return;
    }
    if (APP_ERR_NONE != app_wifi_is_online(&online) || !online) {
        return;
    }

    (void)app_core_get_ctx(&snap);
    LOG(LOG_LVL_INFO, "[CORE] late STA online, adopting (webcfg=%d)\r\n",
        snap.webcfg_running);

    if (g_core.portal_cred_pending && snap.cred.ssid[0] != '\0') {
        (void)app_config_set_cred(&snap.cred);   /* POSTed creds may be unsaved */
    }
    if (APP_ERR_NONE == app_wifi_get_ip(ip, sizeof(ip))) {
        (void)app_core_set_ip(ip);
    }
    core_publish_state(APP_NET_CONNECTED);
    (void)app_core_post_simple(APP_EVT_GOT_IP);

    if (snap.webcfg_running && g_core.portal_cred_pending) {
        /* Late success of a POSTed provisioning join: close the WEB plane
         * and kick the phone (D2); the SoftAP stays. */
        g_core.portal_cred_pending = 0;
        (void)app_at_urc_webcfg(APP_WEBCFG_EVT_OK, snap.cred.ssid);
        core_stop_webcfg();
        app_wifi_softap_kick_stations();
    }
}

static void core_handle_connect_result(app_wifi_result_t result)
{
    app_ctx_t snap;

    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    snap = g_core.ctx;
    OS_MutexUnlock(&g_core.lock);

    if (result == APP_WIFI_OK) {
        if (g_core.portal_cred_pending) {
            /* POSTed provisioning success: persist, notify, close the WEB
             * plane and kick the phone (D2) - the SoftAP itself stays. */
            g_core.portal_cred_pending = 0;
            (void)app_config_set_cred(&snap.cred);
            (void)app_at_urc_webcfg(APP_WEBCFG_EVT_OK, snap.cred.ssid);
            OS_MsDelay(WEB_STOP_DELAY_MS);
            core_stop_webcfg();
            app_wifi_softap_kick_stations();
        } else {
            /* Boot / reconnect join succeeded: AP plane keeps running,
             * web services (if any) untouched. */
            LOG(LOG_LVL_INFO, "[CORE] STA up, AP plane kept\r\n");
        }
    } else {
        /* D10=A: never tear down the AP on failure */
        (void)app_at_urc_webcfg(APP_WEBCFG_EVT_FAIL, snap.cred.ssid);
        LOG(LOG_LVL_WARN, "[CORE] connect failed(%d), web config kept\r\n", result);
    }
}

static void core_handle_msg(const app_msg_t *msg)
{
    switch (msg->id) {
        case APP_EVT_WIFI_CRED_RECEIVED:
            (void)app_core_set_cred(&msg->u.cred);
            g_core.portal_cred_pending = 1;   /* next OK closes the portal */
            LOG(LOG_LVL_INFO, "[CORE] credentials received\r\n");
            break;

        case APP_EVT_NET_STATE_CHANGED:
            core_publish_state(msg->u.net_state);
            break;

        case APP_EVT_GOT_IP:
            core_handle_got_ip();
            break;

        case APP_EVT_STA_RECONNECTED:
            /* D6: relocation happens ONLY here */
            (void)app_weather_refresh_now(1);
            break;

        case APP_EVT_WIFI_CONNECT_RESULT:
            core_handle_connect_result(msg->u.wifi_result);
            break;

        case APP_EVT_LOCATION_READY:
            OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
            g_core.ctx.location = msg->u.location;
            OS_MutexUnlock(&g_core.lock);
            (void)app_at_urc_location(&msg->u.location);
            break;

        case APP_EVT_WEATHER_UPDATED:
            OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
            g_core.ctx.weather = msg->u.weather;
            OS_MutexUnlock(&g_core.lock);
            (void)app_at_urc_weather(&msg->u.weather);
            if (msg->u.weather.valid) {
                core_publish_state(APP_NET_READY);
            }
            break;

        case APP_EVT_HOUR_TICK:
            LOG(LOG_LVL_INFO, "[CORE] hour tick (weather only, no locate)\r\n");
            break;

        case APP_EVT_TIME_SYNCED:
            LOG(LOG_LVL_INFO, "[CORE] time synced\r\n");
            break;

        case APP_EVT_WEBCFG_TIMEOUT:
            (void)app_at_urc_webcfg(APP_WEBCFG_EVT_TIMEOUT, "");
            break;

        case APP_EVT_AT_REFRESH_REQ:
            /* D6: manual refresh does NOT relocate */
            (void)app_weather_refresh_now(0);
            break;

        case APP_EVT_AT_WEBCFG_REQ:
            if (msg->u.u8) {
                core_start_webcfg();
            } else {
                core_stop_webcfg();
            }
            break;

        case APP_EVT_AT_FACTORY_REQ:
            core_factory_reset();
            break;

        default:
            break;
    }
}

void app_core_task_entry(void *params)
{
    app_msg_t msg;

    (void)params;
    while (1) {
        if (OS_OK == OS_QueueReceive(&g_core.queue, (void *)&msg, CORE_POLL_MS)) {
            core_handle_msg(&msg);
        } else {
            core_check_ap_reload();
            core_check_softap_health();
            core_check_webcfg_timeout();
            core_check_sta_online();
        }
    }
}

int app_core_init(void)
{
    app_wifi_cred_t cred;
    app_wifi_result_t result = APP_WIFI_ERR_TIMEOUT;
    uint8_t has_cred = 0;

    memset(&g_core, 0, sizeof(g_core));
    OS_QueueCreate(&g_core.queue, CORE_QUEUE_LEN, sizeof(app_msg_t));
    OS_MutexCreate(&g_core.lock);

    g_core.ctx.net_state = APP_NET_UNCONFIGURED;
    g_core.ctx.weather.temperature = APP_TEMP_INVALID;
    g_core.ctx.weather.humidity    = APP_HUM_INVALID;
    g_core.ctx.weather.wind_speed  = APP_WIND_INVALID;
    g_core.ctx.weather.valid       = 0;
    g_core.ctx.rssi                = 0;
    g_core.ctx.ip[0]               = '\0';

    (void)app_config_init();
    (void)app_wifi_init();
    (void)app_at_init();
    (void)app_time_init();
    (void)app_web_init(0);       /* port 0 -> 80 */
    (void)app_weather_init();

    /* D7 v4 (2026-11-12): power-on brings up the AP PLANE (SoftAP BSS +
     * dhcpd, always-on) together with the STA join. The WEB PLANE (DNS +
     * HTTP portal) is NOT started here - it is AT-gated only
     * (AT+WEBSERVER=1 / AT+FACTORY). Vendor bench dfad110 proved an early
     * BSS is safe on this lib (only a join's MAC reset tears it, healed
     * by the post-join rearm / health check). */
    (void)app_config_has_cred(&has_cred);
    if (has_cred && APP_ERR_NONE == app_config_get_cred(&cred)) {
        (void)app_core_set_cred(&cred);
        (void)app_wifi_start_apsta();
        (void)app_wifi_start_softap();       /* sync, vendor-parity order */
        (void)app_wifi_connect(cred.ssid, cred.pwd, 15000, &result);
        if (result != APP_WIFI_OK) {
            LOG(LOG_LVL_WARN,
                "[CORE] auto join failed(%d), background retry started\r\n",
                result);
            (void)app_wifi_reconnect_start();
        }
    } else {
        /* No usable credentials: bring the BSS up in PURE AP mode. A
         * never-joined APSTA boot leaves the deferred-AP data path
         * unreliable on this FW (bench 17:09: associations rejected;
         * 17:14: assoc OK but DHCP OFFER never lands - only DISCOVER
         * loops), while pure AP is the vendor-validated portal path
         * (13.11). The first POST join switches to APSTA inside
         * app_wifi_connect(). */
        (void)app_wifi_start_ap_only();
        LOG(LOG_LVL_INFO, "[CORE] no credentials, pure AP up, web waits for AT\r\n");
    }

    LOG(LOG_LVL_INFO, "[CORE] init done\r\n");
    return APP_ERR_NONE;
}

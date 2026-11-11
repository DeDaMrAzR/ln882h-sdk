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

#define WEBCFG_BRINGUP_FIRST_DELAY_MS (15000)
#define WEBCFG_BRINGUP_SETTLE_MS     (1500)
#define WEBCFG_BRINGUP_PERIOD_MS     (5000)
#define WEBCFG_BRINGUP_MAX_RETRY     (10)
#define WEBCFG_HEALTH_PERIOD_S       (15)

/* Set/cleared across tasks; volatile so ARMCC does not cache them in loops. */
static volatile uint8_t g_webcfg_bringup_running = 0;
static volatile uint8_t g_webcfg_bringup_abort   = 0;

/* APSTA SoftAP cannot start immediately after wifi_apsta_start(): the FW
 * runs an internal scan / MAC reset that tears down an early AP BSS. The
 * reference supervisor waits 15 s (idle STA) / 45 s (fallback) for the
 * same reason. Run this on its own task so app_core_init() and the AT
 * console stay responsive, and only expose DNS/HTTP once the AP netif is
 * UP and the DHCP server task is actually running. */
static void webcfg_bringup_task(void *params)
{
    int i;
    int ret;
    int dns_ret;
    int web_ret;

    (void)params;
    g_webcfg_bringup_running = 1;

    OS_MsDelay(WEBCFG_BRINGUP_FIRST_DELAY_MS);

    for (i = 0; i < WEBCFG_BRINGUP_MAX_RETRY; i++) {
        if (g_webcfg_bringup_abort) {
            LOG(LOG_LVL_INFO, "[CORE] webcfg cancelled during SoftAP bring-up\r\n");
            goto out;
        }

        ret = app_wifi_start_softap();
        LOG(LOG_LVL_INFO, "[CORE] SoftAP bring-up attempt %d/%d start=%d\r\n",
            i + 1, WEBCFG_BRINGUP_MAX_RETRY, ret);

        /* dhcpd_is_running() is set by the dhcpd TASK, not by dhcpd_start(),
         * so give the scheduler time before judging readiness. */
        OS_MsDelay(WEBCFG_BRINGUP_SETTLE_MS);
        if (app_wifi_softap_is_ready()) {
            break;
        }

        LOG(LOG_LVL_WARN, "[CORE] SoftAP not ready (netif/dhcpd), reloading\r\n");
        (void)app_wifi_ap_reload();
        OS_MsDelay(WEBCFG_BRINGUP_PERIOD_MS);
    }
    if (i >= WEBCFG_BRINGUP_MAX_RETRY) {
        LOG(LOG_LVL_ERROR, "[CORE] SoftAP bring-up gave up; portal unavailable\r\n");
        goto out;
    }

    /* Serialize with core_stop_webcfg(): if it already flipped the abort
     * flag, it owns stopping the services; do not resurrect them here. */
    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    if (g_webcfg_bringup_abort || !g_core.ctx.webcfg_running) {
        OS_MutexUnlock(&g_core.lock);
        goto out;
    }
    dns_ret = app_captive_dns_start();
    web_ret = app_web_start();
    OS_MutexUnlock(&g_core.lock);

    LOG(LOG_LVL_INFO, "[CORE] dns_start=%d web_start=%d\r\n", dns_ret, web_ret);
    LOG(LOG_LVL_INFO, "[CORE] webcfg services up\r\n");

out:
    g_webcfg_bringup_running = 0;
    OS_ThreadDelete(NULL);
}

/* usr_app.c calls app_core_init() and app_core_task_entry() in the SAME
 * task, so any event emitted by the boot-time STA join is still queued when
 * init finishes. Drop them before entering the portal, otherwise the core
 * task later replays CONNECTING/FAILED over APP_NET_WEB_CONFIG. */
static void core_drop_stale_events(void)
{
    app_msg_t msg;

    while (OS_QueueMessagesWaiting(&g_core.queue) > 0) {
        if (OS_OK != OS_QueueReceive(&g_core.queue, (void *)&msg, 0)) {
            break;
        }
    }
}

static void core_start_webcfg(void)
{
    static OS_Thread_t bringup_th;
    uint32_t timeout = 180;
    int ret;

    if (g_core.ctx.webcfg_running) {
        return;
    }
    ret = app_wifi_start_apsta();
    if (APP_ERR_NONE != ret) {
        LOG(LOG_LVL_ERROR, "[CORE] APSTA start failed(%d)\r\n", ret);
        return;
    }

    (void)app_config_get_webcfg_timeout(&timeout);
    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    g_core.ctx.webcfg_running     = 1;
    g_core.ctx.webcfg_timeout_sec = timeout;
    g_webcfg_bringup_abort        = 0;
    OS_MutexUnlock(&g_core.lock);
    g_core.webcfg_elapsed_s = 0;

    (void)app_at_urc_webcfg(APP_WEBCFG_EVT_START, "");
    core_publish_state(APP_NET_WEB_CONFIG);
    LOG(LOG_LVL_INFO, "[CORE] web config starting, SoftAP bring-up in background\r\n");

    if (g_webcfg_bringup_running) {
        LOG(LOG_LVL_WARN, "[CORE] bring-up task already running\r\n");
        return;
    }
    if (OS_OK != OS_ThreadCreate(&bringup_th, "WebCfgUp", webcfg_bringup_task,
                                 NULL, OS_PRIORITY_BELOW_NORMAL, 2 * 1024)) {
        LOG(LOG_LVL_ERROR, "[CORE] bring-up task create failed\r\n");
        OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
        g_core.ctx.webcfg_running = 0;
        OS_MutexUnlock(&g_core.lock);
    }
}

static void core_stop_webcfg(void)
{
    if (!g_core.ctx.webcfg_running) {
        return;
    }
    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    g_webcfg_bringup_abort    = 1;
    g_core.ctx.webcfg_running = 0;
    OS_MutexUnlock(&g_core.lock);
    g_core.webcfg_elapsed_s = 0;

    (void)app_web_stop();
    (void)app_captive_dns_stop();
    (void)app_wifi_stop_softap();   /* D2: deauth phone, STA untouched */
    LOG(LOG_LVL_INFO, "[CORE] web config stopped\r\n");
}

static void core_factory_reset(void)
{
    (void)app_config_clear_cred();
    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    memset(&g_core.ctx.cred, 0, sizeof(g_core.ctx.cred));
    memset(&g_core.ctx.location, 0, sizeof(g_core.ctx.location));
    OS_MutexUnlock(&g_core.lock);
    core_stop_webcfg();   /* restart a clean portal even if one was running */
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

/* A STA join / MAC reset can tear the AP BSS down after bring-up finished.
 * The reference supervisor uses a hardware beacon witness; here we use the
 * observable equivalent (AP netif UP + dhcpd task running) and reload. */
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
    if (!g_core.ctx.webcfg_running || g_webcfg_bringup_running ||
        g_webcfg_bringup_abort) {
        dead_cnt = 0;
        return;
    }
    if (app_wifi_join_in_progress()) {
        /* A portal join (POST) is driving the radio: its MAC reset tears
         * the BSS down BY DESIGN and the join's own settle path re-arms
         * the SoftAP afterwards (reference supervisor contract). A reload
         * fired from here would land inside the join's scan/reset window
         * and abort it - exactly the "POST never connects" failure. */
        dead_cnt = 0;
        return;
    }
    if (cooldown > 0) {
        cooldown--;
        return;
    }

    ready  = app_wifi_softap_is_ready();
    engine = app_wifi_softap_engine_alive();
    LOG(LOG_LVL_INFO, "[CORE] webcfg health: netif_ready=%d ap_engine=%d\r\n",
        ready, engine);

    if (ready && !engine) {
        /* netif/DHCP look fine but a STA join / MAC reset killed the BSS.
         * Require 3 consecutive samples (45 s) before touching a live AP. */
        if (++dead_cnt >= 3) {
            dead_cnt = 0;
            cooldown = 4;   /* 4 * 15 s = 60 s between reloads */
            LOG(LOG_LVL_WARN, "[CORE] SoftAP BSS torn down, rearming\r\n");
            (void)app_wifi_ap_reload();
        }
        return;
    }
    dead_cnt = 0;
    if (!ready) {
        cooldown = 4;
        LOG(LOG_LVL_WARN, "[CORE] webcfg SoftAP lost, reloading\r\n");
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
    g_core.webcfg_elapsed_s += CORE_POLL_MS / 1000;
    if (g_core.webcfg_elapsed_s >= snap.webcfg_timeout_sec) {
        g_core.webcfg_elapsed_s = 0;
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

    if (g_core_got_ip_seen || g_webcfg_bringup_running ||
        app_wifi_join_in_progress()) {
        return;
    }
    if (APP_ERR_NONE != app_wifi_is_online(&online) || !online) {
        return;
    }

    (void)app_core_get_ctx(&snap);
    LOG(LOG_LVL_INFO, "[CORE] late STA online, adopting (webcfg=%d)\r\n",
        snap.webcfg_running);

    if (snap.cred.ssid[0] != '\0') {
        (void)app_config_set_cred(&snap.cred);   /* POSTed creds may be unsaved */
    }
    if (APP_ERR_NONE == app_wifi_get_ip(ip, sizeof(ip))) {
        (void)app_core_set_ip(ip);
    }
    core_publish_state(APP_NET_CONNECTED);
    (void)app_core_post_simple(APP_EVT_GOT_IP);

    if (snap.webcfg_running) {
        (void)app_at_urc_webcfg(APP_WEBCFG_EVT_OK, snap.cred.ssid);
        core_stop_webcfg();   /* portal was opened by the misjudged failure */
    }
}

static void core_handle_connect_result(app_wifi_result_t result)
{
    app_ctx_t snap;

    OS_MutexLock(&g_core.lock, OS_WAIT_FOREVER);
    snap = g_core.ctx;
    OS_MutexUnlock(&g_core.lock);

    if (result == APP_WIFI_OK) {
        /* A10: persist only after a confirmed association + DHCP */
        (void)app_config_set_cred(&snap.cred);
        (void)app_at_urc_webcfg(APP_WEBCFG_EVT_OK, snap.cred.ssid);
        OS_MsDelay(WEB_STOP_DELAY_MS);
        core_stop_webcfg();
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

    /* D7: with valid credentials try STA first; only serve the portal when
     * there is nothing stored or the join failed. */
    (void)app_config_has_cred(&has_cred);
    {
        uint8_t enter_webcfg = 0;

        if (has_cred && APP_ERR_NONE == app_config_get_cred(&cred)) {
            (void)app_core_set_cred(&cred);
            (void)app_wifi_start_apsta();
            (void)app_wifi_connect(cred.ssid, cred.pwd, 15000, &result);
            if (result != APP_WIFI_OK) {
                LOG(LOG_LVL_WARN, "[CORE] auto join failed(%d), enter web config\r\n", result);
                /* Clear the failed join BEFORE the deferred SoftAP starts: a
                 * lingering FW join retry triggers a full MAC reset that tears
                 * the AP BSS down. ONLY after a real join attempt: with no
                 * credentials (AT+FACTORY path) the FW never armed a join, and
                 * an unconditional wifi_sta_disconnect() wedges the SoftAP
                 * data-TX path in APSTA mode (DHCP ACK stuck in the FW, vhost
                 * mem_alloc failures). */
                app_wifi_quiesce_sta();
                enter_webcfg = 1;
            }
        } else {
            enter_webcfg = 1;
        }

        if (enter_webcfg) {
            core_drop_stale_events();
            core_start_webcfg();
        }
    }

    LOG(LOG_LVL_INFO, "[CORE] init done\r\n");
    return APP_ERR_NONE;
}

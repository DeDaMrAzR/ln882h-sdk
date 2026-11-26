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
#include "utils/reboot_trace/reboot_trace.h"
#include "hal/hal_wdt.h"
#include "netif/ethernetif.h"
#include "lwip/dns.h"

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
    /* fw126: bounded send. With OS_WAIT_FOREVER every poster (AT console,
     * wifi-manager callbacks, timers) blocks one by one once the core task
     * stalls - bench 2026-11-26 16:43: after AT+FACTORY wedged the core
     * (vhost pool exhaustion starved the WID path), the queue filled and
     * the console itself went dead ("AT+WEBSERVER=1" no response), leaving
     * only the WDT prints speaking. Fail fast instead: the WDT hard-reset
     * below recovers the device, and a dropped event during that window
     * costs nothing a reboot does not already cost. */
    if (OS_OK != OS_QueueSend(&g_core.queue, (void *)msg, 200)) {
        LOG(LOG_LVL_ERROR, "[CORE] queue full - event %d dropped (fw126)\r\n",
            (int)msg->id);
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
    /* fw45: the portal is served from the ALWAYS-UP APSTA SoftAP (boot
     * brings it up before any join; joins no longer tear it down - CSA
     * first). The old pure-AP switch existed because any AP-role data
     * frame while the STA was associated tripped HW err EC=1 (bench
     * 18:10/18:18, October FW); the lib's APSTA data-plane fixes since
     * (entry role map, staged mgmt RX filter, open-session pin, the
     * APRX-DROP sec chain) carry that now - watch the bench for EC=1
     * with the phone passing traffic during/after the join.
     * Mode-aware ensure, both idempotent: a fallback pure-AP boot keeps
     * serving from pure AP (no mid-session switch - that would kick the
     * phone); an APSTA boot just re-raises the SoftAP if it was down. */
    if (app_wifi_in_pure_ap()) {
        (void)app_wifi_start_ap_only();
    } else {
        (void)app_wifi_start_apsta();
        (void)app_wifi_start_softap();
    }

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
    /* fw61: the portal now owns the STA story - drop the preempt flag the
     * AT/proto task raised, or the portal's own POST join (which runs
     * through the same app_wifi_connect()) would abort itself. */
    app_wifi_portal_preempt(0);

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
    /* fw61: any residual preempt flag goes too - reconnect joins below
     * must run unmolested. */
    app_wifi_portal_preempt(0);

    (void)app_web_stop();
    (void)app_captive_dns_stop();
    LOG(LOG_LVL_INFO, "[CORE] web services stopped (SoftAP untouched)\r\n");

    /* fw131: the portal gave the heap back - resume the weather/locate
     * machinery (fires one refresh; a no-op when still offline). */
    app_weather_portal_pause(0);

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
    /* fw131: entering provisioning pauses the weather/locate TLS machinery
     * - its peak wolfSSL footprint (bench 2026-11-26 18:21: heap at
     * 176 B) starves the portal spawns and any small allocation asserts.
     * AFTER the stop (which resumes on its way down), BEFORE the new
     * portal session starts. Resumed by the next real web-plane close
     * (verdict hold end / timeout / AT+WEBSERVER=0). */
    app_weather_portal_pause(1);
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
    /* fw90: uplink DNS pin. The lwip port never defined LWIP_DHCP_GET_DNS,
     * so the resolver option in T's DHCP ACK was dropped and the global
     * resolver started empty - dns_gethostbyname failed synchronously
     * without sending a single query (bench 16:11:32: http_get ->
     * -0x0052 UNKNOWN_HOST, zero DNS frames on llout[STA]). If the primary
     * slot is still empty at IP-up, pin the STA gateway; slot 1 always
     * carries a public fallback. lwipopts now also enables
     * LWIP_DHCP_GET_DNS, so a proper ACK-provided server wins. */
    {
        tcpip_ip_info_t st;
        const ip_addr_t *s0 = dns_getserver(0);

        memset(&st, 0, sizeof(st));
        if (netdev_get_ip_info(NETIF_IDX_STA, &st) == 0)
        {
            if (((s0 == NULL) || (s0->addr == 0)) && (st.gw.addr != 0))
            {
                dns_setserver(0, (const ip_addr_t *)&st.gw);
            }
            {
                ip4_addr_t pub;
                IP4_ADDR(&pub, 223, 5, 5, 5);
                dns_setserver(1, (const ip_addr_t *)&pub);
            }
            s0 = dns_getserver(0);
            LOG(LOG_LVL_INFO,
                "[CORE] dns wit: s0=%s s1=223.5.5.5 gw=%s (fw90)\r\n",
                ((s0 != NULL) && (s0->addr != 0)) ? ip4addr_ntoa(s0)
                                                  : "0.0.0.0",
                ip4addr_ntoa(&st.gw));
        }
    }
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
        /* Late success of a POSTed provisioning join: close the WEB plane;
         * the SoftAP stays. fw44: NO kick - wifi_softap_deauth_all() also
         * evicts the B0-mirrored router pseudo-station and destroys the
         * shared station entry (SE NULL storm, bench 07:21:55), and the
         * phone must STAY associated to fetch the 204 / success page. */
        g_core.portal_cred_pending = 0;
        (void)app_at_urc_webcfg(APP_WEBCFG_EVT_OK, snap.cred.ssid);
        core_stop_webcfg();
    }
}

/* fw109: layered STA-down recovery. Bench 11:32 proved the wedge is
 * recoverable IN-BAND (a manual AT+CWJAP joined in 1.2 s - the radio was
 * already healed by the tx-unwedge FULL MAC reset; only the connect
 * dispatch was missing). So: 15 s offline -> start the existing
 * reconnect_task (the exact CWJAP path); only if the link stays down for
 * 180 s despite those attempts -> SoC reset (the truly-dead-radio case,
 * cold boot is the last proven cure). False-fire guards:
 *  - only after at least one GOT_IP since boot (connected-then-lost is
 *    the wedge signature; a boot that never joins keeps its normal
 *    backoff);
 *  - needs configured credentials (AT+WEBSERVER/FACTORY wipes them);
 *  - the LIVE link probe (app_wifi_is_online: manager status + IP), NOT
 *    ctx.net_state: net_state is verdict-driven and never notices a
 *    mid-session drop (bench 11:24: wedge with net_state still READY).
 * A long router outage rides the reconnect_task's 30 s backoff and only
 * reboots after 3 minutes; the always-on SoftAP keeps the portal up. */
#define STA_DOWN_RECONNECT_S      (15)
#define STA_DOWN_RESET_S          (180)
#define STA_DOWN_WARN_S           (60)
/* fw110: only a STABLE online window clears the down-counter. Bench
 * 13:04: after the EC-19 restart the radio could complete a join (4-way
 * OK, got IP) but could not HOLD the link - the device flapped
 * up(<30 s)->down->15 s->rejoin forever, and every brief success reset
 * the 180 s counter, starving the SoC-reset last resort. Require
 * STA_ONLINE_STABLE_S of continuous online before forgiving the outage;
 * a flapping link keeps the counter climbing to the cold-boot cure. */
#define STA_ONLINE_STABLE_S       (30)

static void core_check_sta_down_watchdog(void)
{
    static uint32_t s_down_s       = 0;
    static uint32_t s_online_streak = 0;
    app_ctx_t snap;
    uint8_t online = 0;

    if (!g_core_got_ip_seen) {
        s_down_s        = 0;
        s_online_streak = 0;
        return;
    }
    (void)app_core_get_ctx(&snap);
    if (snap.cred.ssid[0] == '\0') {
        s_down_s        = 0;
        s_online_streak = 0;
        return;
    }
    if ((APP_ERR_NONE == app_wifi_is_online(&online)) && online) {
        if (++s_online_streak >= STA_ONLINE_STABLE_S) {
            s_down_s = 0;
        }
        return;
    }

    s_online_streak = 0;
    s_down_s++;

    /* fw109: bench 11:32 - a manual AT+CWJAP revived the wedge in 1.2 s:
     * the tx-unwedge FULL MAC reset had already healed the radio, the
     * FW-internal rejoin just never dispatched a connect (manager parked
     * in CONNECTING, the same-params gate starved every TARGET_BSS). So
     * the FIRST response to a down link is that same host connect: start
     * the existing reconnect_task (app_wifi_connect -> force-flag
     * dispatch, 1->30 s backoff, exits when online). Idempotent. */
    if (s_down_s == STA_DOWN_RECONNECT_S) {
        LOG(LOG_LVL_WARN, "[CORE] sta-down %u s - starting reconnect (fw109)\r\n",
            (unsigned int)s_down_s);
        (void)app_wifi_reconnect_start();
        return;
    }

    if (s_down_s == STA_DOWN_WARN_S) {
        LOG(LOG_LVL_WARN, "[CORE] sta-down %u s (state=%d) - SoC reset in "
            "%u s if no rejoin (fw109)\r\n",
            (unsigned int)s_down_s, (int)snap.net_state,
            (unsigned int)(STA_DOWN_RESET_S - STA_DOWN_WARN_S));
    }

    if (s_down_s >= STA_DOWN_RESET_S) {
        LOG(LOG_LVL_ERROR, "[CORE] sta-down watchdog: %u s without rejoin "
            "-> SoC reset (fw109)\r\n", (unsigned int)s_down_s);
        OS_MsDelay(300);   /* let the log drain to the UART */
        ln_chip_reboot();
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
             * plane - the SoftAP itself stays. fw44: NO kick (see the late
             * -success handler above for why deauth_all is poison here).
             * fw96: the phone polls GET /result every 2 s now (async join)
             * - keep the web plane up long enough for one poll cycle to
             * fetch the OK page before it stops. */
            g_core.portal_cred_pending = 0;
            (void)app_config_set_cred(&snap.cred);
            (void)app_at_urc_webcfg(APP_WEBCFG_EVT_OK, snap.cred.ssid);
            /* fw118: hold the portal for 60 s after success (was 6 s). The
             * phone's BROWSER page often dies in the join churn (zero
             * /result polls, bench 17:56), but its OS captive probe
             * (/generate_204) reliably arrives within seconds of the join
             * and the fw46 always-redirect lands it on "/" - which renders
             * the Chinese success page while online. 6 s closed the server
             * before that popup could render. Feed the fw113 WDT during
             * the hold (plain delay would trip it). */
            {
                int held_ms = 0;

                while (held_ms < 60000) {
                    hal_wdt_cnt_restart(WDT_BASE);
                    OS_MsDelay(1000);
                    held_ms += 1000;
                }
            }
            core_stop_webcfg();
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

/* fw121: the blocking portal join runs in this thread - the 20 s
 * app_wifi_connect() window must never stall the CORE task (the fw113
 * WDT fired mid-join when it did, bench 19:53). Mirrors reconnect_task:
 * verdict latch, fw97 quiesce on failure, result event back to core. */
static uint8_t g_portal_join_running = 0;

static void portal_join_task(void *params)
{
    app_wifi_cred_t cred = *(app_wifi_cred_t *)params;
    app_wifi_result_t r  = APP_WIFI_ERR_TIMEOUT;
    app_msg_t res_msg;

    /* fw120: 20 s window - the wrong-password verdict must land inside
     * Android's captive patience (wrong-pwd 4-way fails in seconds,
     * healthy joins measure 8-15 s). */
    (void)app_wifi_connect(cred.ssid, cred.pwd, 20000, &r);
    app_web_join_verdict_set((r == APP_WIFI_OK) ? 0 : (int8_t)r);

    /* fw97: quiesce the FW rejoin churn on failure so the radio rests
     * while the phone reads the retry page. */
    if (r != APP_WIFI_OK) {
        app_wifi_quiesce_sta();
    }

    memset(&res_msg, 0, sizeof(res_msg));
    res_msg.id            = APP_EVT_WIFI_CONNECT_RESULT;
    res_msg.u.wifi_result = r;
    (void)app_core_post(&res_msg);

    g_portal_join_running = 0;
    OS_ThreadDelete(NULL);
}

static void core_handle_msg(const app_msg_t *msg)
{
    switch (msg->id) {
        case APP_EVT_WIFI_CRED_RECEIVED:
        {
            /* fw96: the provisioning join runs async, not in the web
             * task. The POST returns a wait page instantly; the phone
             * polls while the fw121 join thread runs and the web task
             * keeps answering it. */

            (void)app_core_set_cred(&msg->u.cred);
            g_core.portal_cred_pending = 1;   /* next OK closes the portal */
            LOG(LOG_LVL_INFO, "[CORE] credentials received, join async\r\n");

            /* fw116: gate the join on the phone's FIRST /result poll. The
             * wait page auto-refreshes every 2 s but Android renders it
             * slowly - bench 17:01: with only the fw114 1.5 s head start the
             * CSA fired at exactly the phone's first-poll instant, the
             * browser's TCP died mid-handshake (ERR_CONNECTION_ABORTED,
             * zero /result polls ever logged) and a SUCCESSFUL join still
             * showed as a page error. A phone whose poll loop is RUNNING
             * rides out the CSA (bench 10:19). Wait up to 8 s for the
             * poll-ack; feed the fw113 WDT while waiting. */
            {
                int waited_ms = 0;

                while ((waited_ms < 8000) && (0 == app_web_wait_seen())) {
                    hal_wdt_cnt_restart(WDT_BASE);
                    OS_MsDelay(100);
                    waited_ms += 100;
                }
                if (app_web_wait_seen()) {
                    LOG(LOG_LVL_INFO,
                        "[CORE] wait-ack: phone polling, join now "
                        "(+%d ms, fw116)\r\n", waited_ms);
                } else {
                    LOG(LOG_LVL_WARN,
                        "[CORE] wait-ack timeout 8 s - join anyway (fw116)\r\n");
                }
            }

            /* fw121: run the blocking join in its own thread. The 20 s
             * app_wifi_connect() window used to block the CORE task with
             * no WDT feeding - the fw113 watchdog's FIRST overflow fired
             * mid-join (bench 19:53 "[WDT] core stall" during a wrong-
             * password attempt; a slower join would have reset the SoC).
             * The thread posts the verdict + result event exactly like
             * the old inline path; core keeps polling and feeding. */
            {
                static app_wifi_cred_t s_join_cred;
                static OS_Thread_t     s_join_thread;

                if (g_portal_join_running) {
                    LOG(LOG_LVL_WARN, "[CORE] join already running\r\n");
                    break;
                }
                s_join_cred           = msg->u.cred;
                g_portal_join_running = 1;
                if (OS_OK != OS_ThreadCreate(&s_join_thread, "PortalJoin",
                                             portal_join_task, &s_join_cred,
                                             OS_PRIORITY_BELOW_NORMAL,
                                             2 * 1024)) {
                    g_portal_join_running = 0;
                    LOG(LOG_LVL_ERROR, "[CORE] join thread create failed\r\n");
                }
            }
            break;
        }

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
                /* fw91 (product): entering provisioning wipes the saved
                 * credentials first - AT+WEBSERVER=1 == AT+FACTORY + portal
                 * open, so pairing always starts from a clean slate and the
                 * MCU issues one command, not two. core_factory_reset()
                 * ends in core_stop_webcfg() + core_start_webcfg(), which
                 * also restarts a stale portal session cleanly. */
                core_factory_reset();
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

/* fw113: hardware watchdog. Bench 2026-11-24 15:53: the EC-12 storm during
 * a portal re-provision ended in a TOTAL silent freeze - both UARTs dead,
 * no WID rsp-timeout, no reboot: a task/hard-fault class death that no
 * software watchdog can catch (the software dies with the system). Arm the
 * independent 32 kHz WDT: fed from the 1 s core loop below; RMOD_1 so the
 * first overflow raises an IRQ that prints the death signature, the second
 * (~16 s later) resets the SoC. Freeze -> ~33 s self-recovery instead of a
 * permanently dead device. */
static void app_wdt_init(void)
{
    wdt_init_t_def wdt_init;

    memset(&wdt_init, 0, sizeof(wdt_init));
    wdt_init.wdt_rmod = WDT_RMOD_1;       /* interrupt first, then reset */
    wdt_init.wdt_rpl  = WDT_RPL_32_PCLK;
    wdt_init.top      = WDT_TOP_VALUE_11; /* 16.38 s per overflow        */

    NVIC_SetPriority(WDT_IRQn, 4);
    NVIC_EnableIRQ(WDT_IRQn);

    hal_wdt_init(WDT_BASE, &wdt_init);
    hal_wdt_en(WDT_BASE, HAL_ENABLE);
    hal_wdt_cnt_restart(WDT_BASE);
}

void WDT_IRQHandler(void)
{
    /* Death signature, then let the second overflow reset the SoC.
     * fw126: the "natural" second-overflow reset does NOT fire as long as
     * the handler keeps clearing the flag each time - bench 2026-11-26
     * 16:43+: ten consecutive "reset imminent" prints over minutes while
     * a wedged core (vhost-starved WID path after AT+FACTORY) sat dead
     * and the phone bounced assoc/disassoc forever. Count the stalls and
     * hard-reset on the second one: ~33 s worst case, guaranteed. */
    static uint8_t s_stall_n = 0;

    LOG(LOG_LVL_ERROR, "[WDT] core stall #%d - system reset imminent "
                       "(fw113/fw126)\r\n", (int)++s_stall_n);
    hal_wdt_clr_it_flag(WDT_BASE, WDT_IT_FLAG_ACTIVE);

    if (s_stall_n >= 2) {
        NVIC_SystemReset();
    }
}

void app_core_task_entry(void *params)
{
    app_msg_t msg;

    (void)params;
    while (1) {
        hal_wdt_cnt_restart(WDT_BASE);   /* fw113: feed every loop (~1 s) */
        if (OS_OK == OS_QueueReceive(&g_core.queue, (void *)&msg, CORE_POLL_MS)) {
            core_handle_msg(&msg);
        } else {
            core_check_ap_reload();
            core_check_softap_health();
            core_check_webcfg_timeout();
            core_check_sta_online();
            core_check_sta_down_watchdog();
        }
    }
}

int app_core_init(void)
{
    app_wifi_cred_t cred;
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
        /* fw45: unified boot - APSTA + SoftAP up BEFORE any join, then the
         * join runs with the BSS alive (lib CSA-first: hold at scan-match,
         * CSA onto the router channel, join co-channel, no MAC reset).
         * This is the bench-validated CWSAP+CWJAP sequence (30e4f4cb).
         * The old fw40 pure-AP boot + SoftAP-down join existed because a
         * join's MAC reset tore the BSS (SE NULL / light-rearm deaths,
         * bench 21:12) - the CSA-first reset-guard removed that whole
         * class. If the APSTA bring-up fails, fall back to the proven
         * pure-AP portal (join from there does the old switch). */
        /* fw92->fw93 rollback: the fw92 experiment (keep SoftAP on the
         * configured channel + 2 s pre-start delay) left the SoftAP
         * beaconless from boot - the phone could not even find the SSID
         * (bench 18:11, +WEBCFG timeout URCs, zero associations). Back to
         * the proven bring-up: APSTA + SoftAP immediately; the lib borrows
         * the strongest scanned channel and CSA-follows the router at
         * join. */
        if (APP_ERR_NONE != app_wifi_start_apsta() ||
            APP_ERR_NONE != app_wifi_start_softap()) {
            LOG(LOG_LVL_WARN, "[CORE] APSTA boot failed, pure AP fallback\r\n");
            (void)app_wifi_start_ap_only();
        }
        /* fw128: the boot auto-join runs ASYNC. It used to block inside
         * app_core_init() - synchronously, for the whole 15 s x 3 connect
         * window plus the FW's internal SAE rejoin backoffs - while the
         * fw113 WDT is only fed by the core message loop that STARTS AFTER
         * init returns. Bench 2026-11-26 17:12 (fw127): cred boot + a slow
         * "123" SAE join = zero feeding for 30 s+ -> double WDT overflow
         * -> SoC reset 39 s in, with an AT+WEBSERVER=1 that got its OK
         * from the parser but no +WEBCFG:0 (the event sat queued behind
         * the stuck init). The reconnect task does the same first join
         * (1 s initial backoff) in its own thread; the core loop is up
         * within ~2 s of boot and feeds. */
        (void)app_wifi_reconnect_start();
    } else {
        /* No usable credentials: same APSTA + SoftAP bring-up (fw45) - the
         * portal is served from the always-up SoftAP and the first POST
         * join runs CSA-first with the phone still connected. Pure AP only
         * as the bring-up fallback (the old fw40 path, still proven).
         *
         * fw49 (bench 2026-11-19): with the STA idle the whole MACHW TX
         * engine stays dead - under sta_with_ap_mode TSF0 starts ONLY by
         * adopt (the R4 kick proved even a single-pipeline start is inert
         * in this HW state), and a frozen TSF0 pins TRC tx-done at 1: no
         * beacon after the first, phone auth/assoc responses never leave
         * the radio, the dscr pool exhausts. The BSSID0-lend in the lib
         * (start_bss_ap) feeds TSF0 an adopt source, but a credential-free
         * boot skips the scan ("Channel scanning not needed") leaving the
         * table empty - nothing to lend. So run ONE STA scan before the
         * SoftAP start here: it fills the lib scan table, the lend pins
         * BSSID0 to the strongest same-channel entry and TSF0 adopts
         * within one beacon interval (E1-C bench). ~2 s boot cost, this
         * branch only; a boot WITH credentials joins straight away and
         * skips all of it. */
        if (APP_ERR_NONE != app_wifi_start_apsta()) {
            LOG(LOG_LVL_WARN, "[CORE] APSTA boot failed, pure AP fallback\r\n");
            (void)app_wifi_start_ap_only();
        } else {
            app_ap_item_t items[APP_SCAN_MAX_ITEMS];
            uint8_t n     = 0;
            int      rc   = app_wifi_scan(items, APP_SCAN_MAX_ITEMS, &n, 8000);

            LOG(LOG_LVL_INFO,
                "[CORE] fw49 pre-AP scan: rc=%d APs=%d (TSF0 adopt feed)\r\n",
                rc, (int)n);
            if (APP_ERR_NONE != app_wifi_start_softap()) {
                LOG(LOG_LVL_WARN,
                    "[CORE] SoftAP start failed, pure AP fallback\r\n");
                (void)app_wifi_start_ap_only();
            }
        }
        LOG(LOG_LVL_INFO, "[CORE] no credentials, SoftAP up, web waits for AT\r\n");
    }

    /* fw113: freeze-class deaths (bench 15:53) must self-recover. Arm the
     * hardware watchdog LAST - after this point only the core task loop
     * feeds it. Also surface the reboot cause so post-mortem boots (WDT,
     * soft reset, power-on) are distinguishable in the bench log. */
    LOG(LOG_LVL_INFO, "[CORE] reboot cause=%d\r\n", (int)ln_chip_get_reboot_cause());
    app_wdt_init();

    LOG(LOG_LVL_INFO, "[CORE] init done\r\n");
    return APP_ERR_NONE;
}

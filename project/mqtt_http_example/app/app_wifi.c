#include <string.h>
#include <stdio.h>

#include "app_wifi.h"
#include "app_config.h"
#include "app_core.h"
#include "app_web.h"
#include "proj_config.h"
#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/ln_list.h"
#include "utils/system_parameter.h"
#include "wifi.h"
#include "wifi_manager.h"
#include "wifi_port.h"
#include "netif/ethernetif.h"
#include "lwip/ip4_addr.h"
#include "dhcpd_api.h"
#include "utils/ln_psk_calc.h"
#include "hal/hal_flash.h"
#include "hal/hal_wdt.h"   /* fw127: WDT feed inside the reconnect drain */
#include "ln_wifi_err.h"

#ifndef CFG_WIFI_CONN_TIMEOUT_MS
#define CFG_WIFI_CONN_TIMEOUT_MS   (30000)
#endif
#ifndef CFG_AP_SSID_PREFIX
#define CFG_AP_SSID_PREFIX         "DUKA_"
#endif

#define AP_SCAN_DEFAULT_TIMEOUT_MS  (3000)
#define AP_SOFTAP_CHANNEL           (6)
#define AP_IP_ADDR                  "192.168.4.1"
#define AP_NETMASK                  "255.255.255.0"
#define AP_DHCP_START               "192.168.4.100"
#define AP_DHCP_END                 "192.168.4.150"
#define AP_DHCP_CLIENT_MAX          (3)
#define CONNECT_POLL_MS             (200)
/* fw44: how long after association the early SoftAP BSS return waits, so
 * the deferred-AP-start register writes never land inside the 802.11i
 * handshake window (WPA3 bench 07:25:11: they did, and the STA RX path
 * never recovered - zero data frames after assoc). WPA2-PSK completes its
 * 4WHS in ~20 ms, so the proven fast-return flow keeps working. */
#define EARLY_RETURN_DELAY_MS       (400)

typedef struct {
    volatile uint8_t    scan_done;
    volatile uint8_t    sta_up;
    volatile uint8_t    sta_down;
    volatile uint8_t    sta_fail;
    wifi_sta_connect_failed_reason_t fail_reason;

    OS_Semaphore_t scan_sem;
    OS_Mutex_t     lock;
    OS_Mutex_t     conn_lock;

    uint8_t   sta_mac[6];
    uint8_t   ap_mac[6];
    char      ap_ssid[SSID_MAX_LEN];

    char      cur_ssid[SSID_MAX_LEN];
    char      cur_pwd[PASSWORD_MAX_LEN];
    uint8_t   cur_bssid[BSSID_LEN];

    app_net_state_t     state;
    uint8_t             sta_num;
    uint8_t             apsta_started;
    uint8_t             softap_started;
    uint8_t             softap_ever_started;
    uint8_t             softap_netif_up;
    volatile uint8_t    softap_netif_hold;  /* fw42: BSS is up, netif+dhcpd deliberately deferred */
    volatile uint8_t    softap_startup_evt;
    uint8_t             reconnect_running;
    volatile uint8_t    reconnect_stop;  /* ask reconnect_task to exit */
    volatile uint8_t    sta_joining;     /* app_wifi_connect() in progress */
    volatile uint8_t    portal_preempt;  /* fw61: portal REQ aborts the join */
    uint8_t             join_ever_issued; /* a join WID has armed the FW */
    app_wifi_state_cb_t state_cb;
    void               *state_cb_arg;
} app_wifi_ctx_t;

static app_wifi_ctx_t g_wifi = {0};
static wifi_softap_cfg_t g_ap_cfg;

/* Required by the SDK AT layer (ln_at_cmd_wifi.c declares these extern):
 * AT+CWSAP reads g_apsta_ap_started and sets g_apsta_need_restart. */
uint8_t          g_apsta_ap_started   = 0;
volatile uint8_t g_apsta_need_restart = 0;

/* Exported by ln882h_wifi.lib (used by wifi_mcu_basic_example's APSTA
 * supervisor): 1 while the SoftAP beacon engine (TSF1/TBTT1) is alive. */
extern uint8_t machw_apsta_ap_engine_alive(void);

static void wifi_set_state(app_net_state_t st)
{
    if (g_wifi.state == st) {
        return;
    }
    g_wifi.state = st;
    if (g_wifi.state_cb) {
        g_wifi.state_cb(st, g_wifi.state_cb_arg);
    }
    {
        app_msg_t msg;
        memset(&msg, 0, sizeof(msg));
        msg.id         = APP_EVT_NET_STATE_CHANGED;
        msg.u.net_state = st;
        (void)app_core_post(&msg);
    }
}

static void on_sta_scan_complete(void *arg)
{
    (void)arg;
    g_wifi.scan_done = 1;
    OS_SemaphoreRelease(&g_wifi.scan_sem);
}

/* Completion callback for the pure-AP scan (wifi_softap_scan), same
 * contract as on_sta_scan_complete: the waiter blocks on scan_sem. */
static void on_softap_scan_complete(void *arg)
{
    (void)arg;
    g_wifi.scan_done = 1;
    OS_SemaphoreRelease(&g_wifi.scan_sem);
}

static void on_sta_connected(void *arg)
{
    (void)arg;
    g_wifi.sta_up = 1;
}

static void on_sta_disconnected(void *arg)
{
    (void)arg;
    g_wifi.sta_down = 1;
}

static void on_sta_connect_failed(void *arg)
{
    if (arg) {
        g_wifi.fail_reason = *(wifi_sta_connect_failed_reason_t *)arg;
    }
    g_wifi.sta_fail = 1;
}

/* netdev_set_state(NETIF_IDX_AP, NETDEV_UP) already does
 * dhcpd_stop() + dhcpd_start() internally (ethernetif.c). Calling it twice
 * restarts the DHCP server in the middle of a phone's DISCOVER, so both the
 * startup callback and app_wifi_start_softap() share this one-shot helper. */
static void softap_netif_bring_up(void)
{
    if (g_wifi.softap_netif_up) {
        return;
    }
    g_wifi.softap_netif_up = 1;
    (void)netdev_set_state(NETIF_IDX_AP, NETDEV_UP);
}

static void on_softap_startup(void *arg)
{
    (void)arg;
    g_wifi.softap_startup_evt = 1;
    if (!g_wifi.softap_netif_hold) {
        softap_netif_bring_up();
    }
}

static void on_ap_associated(void *arg)
{
    (void)arg;
    if (g_wifi.sta_num < 255) {
        g_wifi.sta_num++;
    }
    LOG(LOG_LVL_INFO, "[WIFI] AP station associated, num=%d, ap_engine=%d\r\n",
        g_wifi.sta_num, machw_apsta_ap_engine_alive());
}

static void on_ap_disassociated(void *arg)
{
    (void)arg;
    if (g_wifi.sta_num > 0) {
        g_wifi.sta_num--;
    }
    LOG(LOG_LVL_INFO, "[WIFI] AP station disassociated, num=%d\r\n", g_wifi.sta_num);
}

static void chip_uuid_generate_mac(uint8_t mac[6])
{
    uint8_t uid[16] = {0};
    uint32_t hash = 5381;
    uint32_t i;

    hal_flash_read_unique_id(uid);
    for (i = 0; i < sizeof(uid); i++) {
        hash = ((hash << 5) + hash) + uid[i];
    }
    mac[0] = 0x00;
    mac[1] = 0x50;
    mac[2] = (uint8_t)(hash & 0xFF);
    mac[3] = (uint8_t)((hash >> 8) & 0xFF);
    mac[4] = (uint8_t)((hash >> 16) & 0xFF);
    mac[5] = (uint8_t)((hash >> 24) & 0xFF);
}

/* ln882h_wifi.lib export (wpa_sae/ln_wpa_sae.c): the shipped lib contains
 * the full WPA3-SAE supplicant but exposes no header in the duka SDK drop,
 * so the prototype is declared locally. */
extern void ln_wpa_sae_enable(void);

int app_wifi_init(void)
{
    memset(&g_wifi, 0, sizeof(g_wifi));
    OS_SemaphoreCreate(&g_wifi.scan_sem, 0, 1);
    OS_MutexCreate(&g_wifi.lock);
    OS_MutexCreate(&g_wifi.conn_lock);
    g_wifi.state = APP_NET_UNCONFIGURED;

    /* wifi_manager_init() returns LN_TRUE(1), not WIFI_ERR_NONE(0) */
    (void)wifi_manager_init();

    /* fw41: flip the lib's SAE supplicant switch. Nothing in the SDK ever
     * calls ln_wpa_sae_enable(), so the beacon parse never arms the SAE
     * join and a WPA3-SAE-only hotspot (e.g. bench "123") is rejected by
     * the FW's PSK-only AKM policy on every scan cycle - the join
     * death-loops on "Target AP found" (bench 21:15). Idempotent; WPA2 /
     * transitional APs are unaffected (the lib arms SAE for SAE-only
     * beacons only, fw41 wifi_cfg.c). */
    ln_wpa_sae_enable();

    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_SCAN_COMPLETE,    on_sta_scan_complete);
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_CONNECTED,        on_sta_connected);
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_DISCONNECTED,     on_sta_disconnected);
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_CONNECT_FAILED,   on_sta_connect_failed);
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_SOFTAP_STARTUP,       on_softap_startup);
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_SOFTAP_ASSOCIATED,    on_ap_associated);
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_SOFTAP_DISASSOCIATED, on_ap_disassociated);
    wifi_manager_set_ap_list_sort_rule(RSSI_SORT);

    chip_uuid_generate_mac(g_wifi.sta_mac);
    memcpy(g_wifi.ap_mac, g_wifi.sta_mac, 6);
    g_wifi.ap_mac[5] += 1;
    snprintf(g_wifi.ap_ssid, sizeof(g_wifi.ap_ssid), "%s%02X%02X",
             CFG_AP_SSID_PREFIX, g_wifi.sta_mac[4], g_wifi.sta_mac[5]);

    sysparam_sta_mac_update((const uint8_t *)g_wifi.sta_mac);
    sysparam_softap_mac_update((const uint8_t *)g_wifi.ap_mac);
    netdev_set_mac_addr(NETIF_IDX_STA, g_wifi.sta_mac);
    netdev_set_mac_addr(NETIF_IDX_AP,  g_wifi.ap_mac);
    netdev_set_active(NETIF_IDX_STA);

    LOG(LOG_LVL_INFO, "[WIFI] SoftAP SSID=%s (open)\r\n", g_wifi.ap_ssid);
    return APP_ERR_NONE;
}

int app_wifi_reg_state_cb(app_wifi_state_cb_t cb, void *arg)
{
    g_wifi.state_cb     = cb;
    g_wifi.state_cb_arg = arg;
    return APP_ERR_NONE;
}

int app_wifi_start_apsta(void)
{
    tcpip_ip_info_t ip_info;
    server_config_t dhcp_cfg;

    if (g_wifi.apsta_started) {
        return APP_ERR_NONE;
    }
    if (WIFI_MODE_AP == wifi_current_mode_get()) {
        /* Pure AP (no-cred boot) -> APSTA: full stop first, the caller
         * (app_wifi_connect) re-creates the BSS after the switch. */
        wifi_stop();
        /* The pure-AP portal leaves its dhcpd bound to the AP netif. With
         * the SoftAP down for the whole join it must not stay alive: it
         * NAKs the STA's DHCP exchanges with the upstream router (bench
         * 21:07:54 - the join's REQUEST-confirm was answered "not the
         * allocate IP" by OUR dhcpd and no IP ever arrived). Bring the AP
         * netif down (this stops dhcpd); app_wifi_start_softap()'s
         * softap_netif_bring_up() re-raises both after the join. */
        (void)netdev_set_state(NETIF_IDX_AP, NETDEV_DOWN);
        app_wifi_reset_runtime_state();
    }
    memset(&ip_info, 0, sizeof(ip_info));
    ip_info.ip.addr      = ipaddr_addr(AP_IP_ADDR);
    ip_info.gw.addr      = ipaddr_addr(AP_IP_ADDR);
    ip_info.netmask.addr = ipaddr_addr(AP_NETMASK);

    memset(&dhcp_cfg, 0, sizeof(dhcp_cfg));
    dhcp_cfg.server.addr   = ip_info.ip.addr;
    dhcp_cfg.port          = 67;
    dhcp_cfg.lease         = 2880;
    dhcp_cfg.renew         = 2880;
    dhcp_cfg.ip_start.addr = ipaddr_addr(AP_DHCP_START);
    dhcp_cfg.ip_end.addr   = ipaddr_addr(AP_DHCP_END);
    dhcp_cfg.client_max    = AP_DHCP_CLIENT_MAX;
    (void)dhcpd_curr_config_set(&dhcp_cfg);

    netdev_set_ip_info(NETIF_IDX_AP, &ip_info);
    netdev_set_active(NETIF_IDX_STA); /* STA stays the route default in APSTA */

    if (WIFI_ERR_NONE != wifi_apsta_start(g_wifi.sta_mac, WIFI_NO_POWERSAVE)) {
        LOG(LOG_LVL_ERROR, "[WIFI] wifi_apsta_start failed\r\n");
        return APP_ERR_STATE;
    }
    g_wifi.apsta_started = 1;
    LOG(LOG_LVL_INFO, "[WIFI] APSTA started\r\n");
    return APP_ERR_NONE;
}

/* fw83: the lib's BSS start ADOPTS a channel (the STA's join channel, or
 * the strongest scanned neighbour on a credential-free boot) and moves its
 * own MIB - but this app-side copy g_ap_cfg.ext_cfg.channel keeps the
 * REQUESTED value (6). The health check's split detector compares the STA
 * channel against this stale copy: bench 14:27:15 it fired a false
 * "channel split sta=1 ap=6" right after a 30 s portal POST, the reload
 * deauthed both phones mid-response and the page died with
 * ERR_CONNECTION_ABORTED. Re-read the (now adopted) channel via the WID
 * query after every successful BSS start and keep the app copy honest. */
static void softap_sync_actual_channel(void)
{
    uint8_t ch = 0;

    if ((WIFI_ERR_NONE == wifi_get_channel(&ch)) && (ch != 0) &&
        (ch != g_ap_cfg.ext_cfg.channel)) {
        LOG(LOG_LVL_INFO, "[WIFI] SoftAP ch sync: %d -> %d (lib adopt)\r\n",
            g_ap_cfg.ext_cfg.channel, ch);
        g_ap_cfg.ext_cfg.channel = ch;
    }
}

int app_wifi_start_softap(void)
{
    uint8_t ch = 0;
    wifi_sta_status_t sta_status = WIFI_STA_STATUS_DISCONNECTED;

    if (g_wifi.softap_started) {
        return APP_ERR_NONE;
    }

    /* APSTA SoftAP is deferred: wifi_apsta_start() kicks off an internal
     * scan / MAC reset that tears down an AP BSS started too early (see
     * wifi_mcu_basic_example supervisor: 15 s idle / 45 s hard fallback).
     * The caller (webcfg_bringup_task in app_core.c) paces and retries,
     * so this function is a single attempt only. */
    if (g_wifi.softap_ever_started) {
        (void)wifi_apsta_softap_rearm();
    }

    g_wifi.softap_startup_evt = 0;

    memset(&g_ap_cfg, 0, sizeof(g_ap_cfg));
    g_ap_cfg.ssid  = g_wifi.ap_ssid;
    g_ap_cfg.pwd   = "";
    g_ap_cfg.bssid = g_wifi.ap_mac;
    g_ap_cfg.ext_cfg.channel         = AP_SOFTAP_CHANNEL;
    g_ap_cfg.ext_cfg.authmode        = WIFI_AUTH_OPEN; /* D3: WPA chain not ported for mode 3 */
    g_ap_cfg.ext_cfg.ssid_hidden     = 0;
    g_ap_cfg.ext_cfg.beacon_interval = 100;
    g_ap_cfg.ext_cfg.psk_value       = NULL;

    if ((WIFI_ERR_NONE == wifi_get_sta_status(&sta_status)) &&
        (WIFI_STA_STATUS_CONNECTED == sta_status) &&
        (WIFI_ERR_NONE == wifi_get_channel(&ch)) && (ch != 0)) {
        g_ap_cfg.ext_cfg.channel = ch;
    }

    if (WIFI_ERR_NONE != wifi_apsta_softap_start(&g_ap_cfg)) {
        LOG(LOG_LVL_WARN, "[WIFI] wifi_apsta_softap_start failed (ch=%d)\r\n",
            g_ap_cfg.ext_cfg.channel);
        return APP_ERR_STATE;
    }

    /* Do not rely solely on WIFI_MGR_EVENT_SOFTAP_STARTUP: if that callback
     * is missed the AP netif stays DOWN and DHCP/HTTP are unreachable.
     * This also starts the DHCP server (see softap_netif_bring_up). */
    softap_netif_bring_up();

    softap_sync_actual_channel();   /* fw83: adopt made the MIB truth */

    g_wifi.softap_started      = 1;
    g_wifi.softap_ever_started = 1;
    g_apsta_ap_started         = 1;

    /* dhcpd task is created by netdev_set_state() but has not been scheduled
     * yet, so dhcpd_is_running() is still 0 here on purpose; core checks it
     * 1.5 s later via app_wifi_softap_is_ready(). */
    LOG(LOG_LVL_INFO, "[WIFI] SoftAP up ch=%d, netif_up=%d, startup_evt=%d, ap_engine=%d\r\n",
        g_ap_cfg.ext_cfg.channel, g_wifi.softap_netif_up,
        g_wifi.softap_startup_evt, machw_apsta_ap_engine_alive());
    return APP_ERR_NONE;
}

/* Pure AP portal bring-up: mirrors the bench-validated sequence of
 * wifi_mcu_basic_example usr_app.c mode==WIFI_MODE_AP - dhcpd config, AP
 * MAC/IP, netif UP (starts dhcpd), AP as route default, then the BSS start.
 * No STA role means no deferred start and no MAC-reset interplay, and the
 * broadcast OFFER path is the one the stock pure-AP examples rely on. */
int app_wifi_start_ap_only(void)
{
    tcpip_ip_info_t ip_info;
    server_config_t dhcp_cfg;

    /* D7 v4 contract: the portal is ALWAYS served from pure AP. The old
     * softap_started guard no-op'd here when the APSTA SoftAP was up, so a
     * webcfg start over a running (or SE-wedged) APSTA left the portal on
     * the APSTA BSS: the phone associates fine but the data plane is dead
     * (DHCP times out, phone gives up and deauths ~18 s later; the
     * "SE NULL, Cant Send NULL Frame" ~1 Hz spam is the STA-role keepalive
     * on a broken router SE - bench 2026-11-18 16:03). Only an ALREADY
     * pure-AP SoftAP may return early. */
    if (g_wifi.softap_started &&
        (WIFI_MODE_AP == wifi_current_mode_get())) {
        return APP_ERR_NONE;
    }

    /* Switching from a running APSTA stack (or any zombie SoftAP state)
     * to pure AP: full stop first. */
    if (g_wifi.apsta_started || g_wifi.softap_started) {
        wifi_stop();
        app_wifi_reset_runtime_state();
    }

    memset(&ip_info, 0, sizeof(ip_info));
    ip_info.ip.addr      = ipaddr_addr(AP_IP_ADDR);
    ip_info.gw.addr      = ipaddr_addr(AP_IP_ADDR);
    ip_info.netmask.addr = ipaddr_addr(AP_NETMASK);

    memset(&dhcp_cfg, 0, sizeof(dhcp_cfg));
    dhcp_cfg.server.addr   = ip_info.ip.addr;
    dhcp_cfg.port          = 67;
    dhcp_cfg.lease         = 2880;
    dhcp_cfg.renew         = 2880;
    dhcp_cfg.ip_start.addr = ipaddr_addr(AP_DHCP_START);
    dhcp_cfg.ip_end.addr   = ipaddr_addr(AP_DHCP_END);
    dhcp_cfg.client_max    = AP_DHCP_CLIENT_MAX;
    (void)dhcpd_curr_config_set(&dhcp_cfg);

    netdev_set_mac_addr(NETIF_IDX_AP, g_wifi.ap_mac);
    netdev_set_ip_info(NETIF_IDX_AP, &ip_info);

    g_wifi.softap_startup_evt = 0;
    softap_netif_bring_up();             /* netif UP + dhcpd start */
    netdev_set_active(NETIF_IDX_AP);     /* AP owns the route default */

    memset(&g_ap_cfg, 0, sizeof(g_ap_cfg));
    g_ap_cfg.ssid  = g_wifi.ap_ssid;
    g_ap_cfg.pwd   = "";
    g_ap_cfg.bssid = g_wifi.ap_mac;
    g_ap_cfg.ext_cfg.channel         = AP_SOFTAP_CHANNEL;
    g_ap_cfg.ext_cfg.authmode        = WIFI_AUTH_OPEN; /* D3: WPA chain not ported for mode 3 */
    g_ap_cfg.ext_cfg.ssid_hidden     = 0;
    g_ap_cfg.ext_cfg.beacon_interval = 100;
    g_ap_cfg.ext_cfg.psk_value       = NULL;

    if (WIFI_ERR_NONE != wifi_softap_start(&g_ap_cfg)) {
        LOG(LOG_LVL_WARN, "[WIFI] wifi_softap_start failed (ch=%d)\r\n",
            g_ap_cfg.ext_cfg.channel);
        return APP_ERR_STATE;
    }

    g_wifi.softap_started      = 1;
    g_wifi.softap_ever_started = 1;

    LOG(LOG_LVL_INFO, "[WIFI] PureAP up ch=%d, netif_up=%d, startup_evt=%d\r\n",
        g_ap_cfg.ext_cfg.channel, g_wifi.softap_netif_up,
        g_wifi.softap_startup_evt);
    return APP_ERR_NONE;
}

/* Deauth all associated stations without touching the BSS or the AP plane
 * (D2's "kick the phone" on provisioning success - the always-on SoftAP
 * keeps broadcasting). */
void app_wifi_softap_kick_stations(void)
{
    (void)wifi_softap_deauth_all();
}

/* Reference-supervisor post-join restart (usr_app.c:609-611): re-arm and
 * restart the BSS ONLY. Deliberately NO wifi_softap_deauth_all() and NO
 * netif/dhcpd down-up cycle: on this lib the APSTA station table is
 * cross-wired (the router MAC shows up as a SoftAP station), so the
 * deauth tears the STA's own uplink SE - "SE NULL, Cant Send NULL Frame"
 * every second and ALL uplink TX dead (bench 17:39/17:59). The netif and
 * dhcpd never need to cycle for a BSS restart. */
int app_wifi_softap_rearm_bss(void)
{
    uint8_t ch = 0;
    wifi_sta_status_t st = WIFI_STA_STATUS_DISCONNECTED;

    if (!g_wifi.softap_started) {
        return APP_ERR_STATE;
    }

    /* channel-follow: same rule as app_wifi_start_softap() - only while
     * the STA is actually associated does wifi_get_channel() report the
     * live channel worth following. */
    if ((WIFI_ERR_NONE == wifi_get_sta_status(&st)) &&
        (WIFI_STA_STATUS_CONNECTED == st) &&
        (WIFI_ERR_NONE == wifi_get_channel(&ch)) && (ch != 0)) {
        g_ap_cfg.ext_cfg.channel = ch;
    }

    g_wifi.softap_startup_evt = 0;
    (void)wifi_apsta_softap_rearm();     /* softap_ever_started == 1 here */
    if (WIFI_ERR_NONE != wifi_apsta_softap_start(&g_ap_cfg)) {
        LOG(LOG_LVL_WARN, "[WIFI] BSS rearm start failed (ch=%d)\r\n",
            g_ap_cfg.ext_cfg.channel);
        return APP_ERR_STATE;
    }
    softap_sync_actual_channel();       /* fw83 */
    LOG(LOG_LVL_INFO, "[WIFI] BSS rearmed ch=%d\r\n", g_ap_cfg.ext_cfg.channel);
    return APP_ERR_NONE;
}

/* fw42: bring the SoftAP BSS back the moment the STA ASSOCIATES - but the
 * AP netif + dhcpd stay DOWN until the join verdict. The phone was kicked
 * at the join start and its captive session is the UX clock: it gives up
 * on a network whose link stays gone for seconds (bench 21:52: the phone
 * never saw the success verdict). With the beacon back ~3 s after the
 * kick the phone re-associates and just retries its DHCP until the
 * verdict raises dhcpd. The netif hold is mandatory: a dhcpd alive on the
 * AP netif NAKs the STA's own in-flight DHCP REQUEST-confirm and no IP
 * ever arrives (bench 21:07:54 - that is why the join sequence brings the
 * netif down in the first place). */
static int app_wifi_softap_early_return(void)
{
    uint8_t ch = 0;
    wifi_sta_status_t st = WIFI_STA_STATUS_DISCONNECTED;

    if (g_wifi.softap_started || !g_wifi.apsta_started) {
        return APP_ERR_NONE;
    }
    if ((WIFI_ERR_NONE == wifi_get_sta_status(&st)) &&
        (WIFI_STA_STATUS_CONNECTED == st) &&
        (WIFI_ERR_NONE == wifi_get_channel(&ch)) && (ch != 0)) {
        g_ap_cfg.ext_cfg.channel = ch;   /* follow the freshly joined STA */
    }

    g_wifi.softap_startup_evt = 0;
    g_wifi.softap_netif_hold  = 1;      /* on_softap_startup() must not raise */
    if (WIFI_ERR_NONE != wifi_apsta_softap_start(&g_ap_cfg)) {
        g_wifi.softap_netif_hold = 0;
        LOG(LOG_LVL_WARN, "[WIFI] early BSS return failed (ch=%d)\r\n",
            g_ap_cfg.ext_cfg.channel);
        return APP_ERR_STATE;
    }
    softap_sync_actual_channel();       /* fw83 */
    g_wifi.softap_started      = 1;     /* BSS up; netif+dhcpd still held */
    g_wifi.softap_ever_started = 1;
    g_apsta_ap_started         = 1;
    LOG(LOG_LVL_INFO, "[WIFI] early BSS up ch=%d (netif+dhcpd held until verdict)\r\n",
        g_ap_cfg.ext_cfg.channel);
    return APP_ERR_NONE;
}

/* fw42 verdict tail for the early return: the STA's DHCP is done (or the
 * attempt failed), so releasing the hold can no longer NAK it. */
static void app_wifi_softap_release_hold(void)
{
    if (g_wifi.softap_netif_hold) {
        g_wifi.softap_netif_hold = 0;
        softap_netif_bring_up();
        LOG(LOG_LVL_INFO, "[WIFI] SoftAP netif up at verdict\r\n");
    }
}

/* Portal-cred join tail, step 2: the phone was deauthenticated when the
 * pure-AP BSS was torn for the APSTA switch, and the SoftAP is only now
 * back. The web task sends the verdict page on the phone's ORIGINAL TCP
 * connection - it only lands if the phone has reassociated before the
 * page write hits its 10 s SO_SNDTIMEO. Wait (portal sessions only) for
 * the first reassociation; the assoc callback bumps g_wifi.sta_num,
 * which reset_runtime_state() zeroed at the cred-time switch. */
static void app_wifi_portal_wait_phone_rejoin(void)
{
    uint32_t waited = 0;

    if (!app_web_is_running()) {
        return;    /* boot/background join - nobody is watching */
    }
    while ((waited < 15000) && (0 == g_wifi.sta_num)) {
        OS_MsDelay(250);
        waited += 250;
    }
    LOG(LOG_LVL_INFO, "[WIFI] phone rejoin: sta_num=%d after %u ms\r\n",
        (int)g_wifi.sta_num, (unsigned int)waited);
}

/* Portal-cred join tail, step 1: the SoftAP was kept down through the
 * join (see the APSTA switch in app_wifi_connect). Bring it back now -
 * a FULL start (config + BSS + netif + dhcpd) that channel-follows the
 * STA when associated. Runs while sta_joining is still set so the core
 * health check stays out of the radio. No-op for every other join path
 * (boot join / background rejoin have the SoftAP up already). */
static void app_wifi_portal_softap_return(void)
{
    if (g_wifi.softap_started || !g_wifi.apsta_started) {
        return;    /* not the portal-cred path */
    }
    LOG(LOG_LVL_INFO, "[WIFI] portal join ended, starting SoftAP\r\n");
    if (APP_ERR_NONE != app_wifi_start_softap()) {
        LOG(LOG_LVL_ERROR, "[WIFI] SoftAP return after join failed\r\n");
        return;
    }
    app_wifi_portal_wait_phone_rejoin();
}

int app_wifi_stop_softap(void)
{
    if (!g_wifi.softap_started) {
        return APP_ERR_NONE;
    }
    (void)wifi_softap_deauth_all();
    (void)netdev_set_state(NETIF_IDX_AP, NETDEV_DOWN); /* also stops dhcpd */
    g_wifi.sta_num             = 0;
    g_wifi.softap_started      = 0;
    g_wifi.softap_netif_up     = 0;
    g_wifi.softap_netif_hold   = 0;   /* fw42: no pending dhcpd release */
    g_wifi.softap_startup_evt  = 0;
    g_apsta_ap_started         = 0;
    LOG(LOG_LVL_INFO, "[WIFI] SoftAP stopped, STA untouched (D2)\r\n");
    return APP_ERR_NONE;
}

uint8_t app_wifi_softap_is_ready(void)
{
    if (!g_wifi.softap_started || !g_wifi.softap_netif_up) {
        return 0;
    }
    if (NETDEV_LINK_UP != netdev_get_link_state(NETIF_IDX_AP)) {
        return 0;
    }
    return dhcpd_is_running() ? 1 : 0;
}

uint8_t app_wifi_softap_engine_alive(void)
{
    /* TSF1/TBTT1 is the AP beacon pipeline only in APSTA mode; pure AP runs
     * the BSS on TSF0 (see the mute-rework lib commit notes), so the hardware
     * witness does not apply there - report alive to avoid false reloads. */
    if (WIFI_MODE_AP == wifi_current_mode_get()) {
        return 1;
    }
    return machw_apsta_ap_engine_alive() ? 1 : 0;
}

/* Channel-split witness (reference supervisor parity, usr_app.c:714-730):
 * a SoftAP started while the STA was down sits on the configured channel;
 * if the STA later associates on a different channel, both roles fight for
 * the radio. wifi_get_channel() is meaningful only while CONNECTED, and
 * app_wifi_start_softap() follows the STA channel, so the caller's reload
 * re-homes the BSS. */
uint8_t app_wifi_channel_split(void)
{
    uint8_t ch = 0;
    wifi_sta_status_t st = WIFI_STA_STATUS_DISCONNECTED;

    if (!g_wifi.softap_started) {
        return 0;
    }

    /* fw106: adopt the lib MIB channel into the app copy BEFORE comparing.
     * The single radio means the SoftAP physically sits on the MIB channel,
     * so a "split" against the stale requested copy (boot value 6 vs CSA'd 11)
     * is always false - bench 21:09: the false split fired a SoftAP reload
     * whose deauth path ate the router station entry and killed the uplink
     * forever (ping dead until power cycle). Sync first; only a genuine
     * MIB-vs-copy mismatch (cannot happen on this radio) reports a split. */
    softap_sync_actual_channel();
    if ((WIFI_ERR_NONE != wifi_get_sta_status(&st)) ||
        (WIFI_STA_STATUS_CONNECTED != st)) {
        return 0;
    }
    if ((WIFI_ERR_NONE != wifi_get_channel(&ch)) || (ch == 0) ||
        (ch == g_ap_cfg.ext_cfg.channel)) {
        return 0;
    }
    LOG(LOG_LVL_WARN, "[WIFI] channel split: sta ch=%d, ap ch=%d\r\n",
        ch, g_ap_cfg.ext_cfg.channel);
    return 1;
}

/* fw61 portal preemption. The boot auto-join blocks the core task inside
 * app_wifi_connect() (up to 15 s in the FW join + poll windows), and the
 * APP_EVT_AT_WEBCFG_REQ posted by AT+WEBSERVER=1 / F5 F1 can only queue
 * behind it - bench 19:58: the portal's DNS/HTTP came up 23 s after the
 * request while the phone was already browsing into a dead port.
 * Called from the AT/proto task on a portal-open request: raise the flag
 * AND knock any in-flight FW join over right now (disconnect WID, the same
 * call AT+CWJAP itself makes before joining) so the blocked connect()
 * unwinds within ~1 s and the queued webcfg REQ is processed.
 * Cleared by core_start_webcfg()/core_stop_webcfg() so the portal's own
 * POST join (which also runs through app_wifi_connect) is never preempted. */
void app_wifi_portal_preempt(int on)
{
    if (on) {
        /* fw127: FLAG-ONLY. The old path called wifi_sta_disconnect()
         * synchronously - on the AT task that is a hostage risk: the fw
         * cfg layer's cmd_lock is held by whatever join is in flight
         * (the 15 s reconnect connect, an SAE retry chain), and the
         * disconnect's WID exchange blocks on it with an infinite wait -
         * bench 2026-11-26 16:58: the second AT+WEBSERVER=1 killed the
         * whole console this way. The flag unwinds the in-flight join
         * by itself (app_wifi_connect checks it between retries and
         * aborts), and the core's factory_reset does the real teardown
         * AFTER app_wifi_reconnect_stop() has drained the task. */
        g_wifi.portal_preempt = 1;
        if (g_wifi.sta_joining) {
            LOG(LOG_LVL_INFO, "[WIFI] portal preempt: flag set, in-flight "
                              "join will unwind\r\n");
        }
    } else {
        g_wifi.portal_preempt = 0;
    }
}

void app_wifi_quiesce_sta(void)
{
    wifi_sta_status_t st = WIFI_STA_STATUS_DISCONNECTED;

    /* A failed join leaves the FW join state armed; its background retry
     * triggers a full MAC reset that tears the APSTA SoftAP BSS down (see
     * wifi_apsta_softap_rearm() contract in wifi.h). Clear it BEFORE the
     * deferred SoftAP starts, but never drop a working uplink. */
    if ((WIFI_ERR_NONE == wifi_get_sta_status(&st)) &&
        (WIFI_STA_STATUS_CONNECTED != st)) {
        (void)wifi_sta_disconnect();
        LOG(LOG_LVL_INFO, "[WIFI] STA join state cleared for portal\r\n");
    }
}

/* Shared RSSI-descending sort for both scan paths. */
static void scan_sort_by_rssi(app_ap_item_t *out, uint8_t cnt)
{
    uint8_t i, j;
    for (i = 0; i < cnt; i++) {
        for (j = (uint8_t)(i + 1); j < cnt; j++) {
            if (out[j].rssi > out[i].rssi) {
                app_ap_item_t tmp = out[i];
                out[i] = out[j];
                out[j] = tmp;
            }
        }
    }
}

/* fw81: scan-result cache for the portal AP list. Serving /wifi_scan with a
 * LIVE sweep while a portal client is associated gaps the SoftAP beacons
 * for ~0.7 s - bench 2026-11-21 12:45: page load -> sweep -> the phone's
 * directed probe got rsp=0 mid-sweep, an EC12 RX-queue storm (~25 hits)
 * dropped its captive-check frames, and the phone auto-left the "flaky no
 * internet" AP before the user could submit. Every successful STA-path
 * app_wifi_scan() refreshes this cache (the boot pre-AP scan seeds it);
 * the web layer serves the cache instead of sweeping while a client is
 * associated. Single-writer (scan callers), single-reader (WebSvr task),
 * plain struct copies - no extra locking needed. */
static app_ap_item_t g_wifi_scan_cache[APP_SCAN_MAX_ITEMS];
static uint8_t       g_wifi_scan_cache_cnt   = 0;
static uint8_t       g_wifi_scan_cache_valid = 0;

int app_wifi_scan_cached(app_ap_item_t *out, uint8_t max_items,
                         uint8_t *out_cnt)
{
    uint8_t i;
    uint8_t n;

    if ((0 == g_wifi_scan_cache_valid) || (NULL == out) ||
        (NULL == out_cnt) || (0 == max_items)) {
        return APP_ERR_STATE;
    }

    n = (g_wifi_scan_cache_cnt < max_items) ? g_wifi_scan_cache_cnt
                                            : max_items;
    for (i = 0; i < n; i++) {
        out[i] = g_wifi_scan_cache[i];
    }
    *out_cnt = n;
    return APP_ERR_NONE;
}

/* A5 scan. STA mode uses the wifi_manager AP list; pure AP (portal) uses
 * wifi_softap_scan() because the STA role does not exist in that mode. */
int app_wifi_scan(app_ap_item_t *out, uint8_t max_items, uint8_t *out_cnt,
                  uint32_t timeout_ms)
{
    wifi_scan_cfg_t scan_cfg;
    ln_list_t *list = NULL;
    uint8_t node_count = 0;
    uint8_t cnt = 0;
    ap_info_node_t *pnode;

    if (!out || !out_cnt || max_items == 0) {
        return APP_ERR_PARAM;
    }
    *out_cnt = 0;
    if (max_items > APP_SCAN_MAX_ITEMS) {
        max_items = APP_SCAN_MAX_ITEMS;
    }
    if (timeout_ms == 0) {
        timeout_ms = AP_SCAN_DEFAULT_TIMEOUT_MS;
    }

    OS_MutexLock(&g_wifi.lock, OS_WAIT_FOREVER);

    memset(&scan_cfg, 0, sizeof(scan_cfg));
    scan_cfg.channel   = 0;
    scan_cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    scan_cfg.scan_time = 50;

    if (WIFI_MODE_AP == wifi_current_mode_get()) {
        /* Pure AP portal: same contract as the AT+CWLAP pure-AP path in
         * ln_at_cmd_wifi.c - caller-supplied ap_info_t buffer, completion
         * callback, then wifi_softap_scan_results_get(). */
        ap_info_t *buf = NULL;
        ap_info_t *rst = NULL;
        int  n   = 0;
        int  i;

        buf = OS_Malloc((uint32_t)max_items * sizeof(ap_info_t));
        if (NULL == buf) {
            OS_MutexUnlock(&g_wifi.lock);
            return APP_ERR_NO_MEM;
        }
        g_wifi.scan_done = 0;
        if (WIFI_ERR_NONE != wifi_softap_scan(&scan_cfg, buf, max_items,
                                              on_softap_scan_complete)) {
            OS_Free(buf);
            OS_MutexUnlock(&g_wifi.lock);
            return APP_ERR_STATE;
        }
        if (OS_OK != OS_SemaphoreWait(&g_wifi.scan_sem, timeout_ms)) {
            OS_Free(buf);
            OS_MutexUnlock(&g_wifi.lock);
            LOG(LOG_LVL_WARN, "[WIFI] AP scan timeout\r\n");
            return APP_ERR_TIMEOUT;
        }
        wifi_softap_scan_results_get(&rst, &n);
        if (NULL == rst) {
            OS_Free(buf);
            OS_MutexUnlock(&g_wifi.lock);
            return APP_ERR_STATE;
        }
        if (n > (int)max_items) {
            n = (int)max_items;
        }
        for (i = 0; i < n; i++) {
            ap_info_t *ap = &rst[i];
            uint8_t dup = 0;
            uint8_t k;

            if (ap->ssid[0] == '\0' || ap->rssi < -95) {
                continue;
            }
            for (k = 0; k < cnt; k++) {
                if (0 == strcmp(out[k].ssid, (const char *)ap->ssid)) {
                    dup = 1;
                    break;
                }
            }
            if (dup) {
                continue;
            }
            snprintf(out[cnt].ssid, sizeof(out[cnt].ssid), "%s", (const char *)ap->ssid);
            out[cnt].rssi     = ap->rssi;
            out[cnt].channel  = ap->channel;
            out[cnt].authmode = (uint8_t)ap->authmode;
            cnt++;
        }
        OS_Free(buf);
        OS_MutexUnlock(&g_wifi.lock);

        scan_sort_by_rssi(out, cnt);
        *out_cnt = cnt;
        LOG(LOG_LVL_INFO, "[WIFI] AP scan -> %d APs\r\n", cnt);
        return APP_ERR_NONE;
    }

    g_wifi.scan_done = 0;
    if (WIFI_ERR_NONE != wifi_sta_scan(&scan_cfg)) {
        OS_MutexUnlock(&g_wifi.lock);
        return APP_ERR_STATE;
    }
    if (OS_OK != OS_SemaphoreWait(&g_wifi.scan_sem, timeout_ms)) {
        OS_MutexUnlock(&g_wifi.lock);
        LOG(LOG_LVL_WARN, "[WIFI] STA scan timeout\r\n");
        return APP_ERR_TIMEOUT;
    }

    wifi_manager_ap_list_update_enable(0);   /* freeze list while walking */
    if (WIFI_ERR_NONE == wifi_manager_get_ap_list(&list, &node_count)) {
        LN_LIST_FOR_EACH_ENTRY(pnode, ap_info_node_t, list, list) {
            ap_info_t *ap = &pnode->info;

            if (cnt >= max_items) {
                break;
            }
            if (ap->ssid[0] == '\0' || ap->rssi < -95) {
                continue;
            }
            {
                uint8_t i;
                uint8_t dup = 0;
                for (i = 0; i < cnt; i++) {
                    if (0 == strcmp(out[i].ssid, (const char *)ap->ssid)) {
                        dup = 1;
                        break;
                    }
                }
                if (dup) {
                    continue;
                }
            }
            snprintf(out[cnt].ssid, sizeof(out[cnt].ssid), "%s", (const char *)ap->ssid);
            out[cnt].rssi     = ap->rssi;
            out[cnt].channel  = ap->channel;
            out[cnt].authmode = (uint8_t)ap->authmode;
            cnt++;
        }
    }
    wifi_manager_ap_list_update_enable(1);
    OS_MutexUnlock(&g_wifi.lock);

    /* RSSI descending (list is already RSSI-sorted, keep deterministic here) */
    scan_sort_by_rssi(out, cnt);
    *out_cnt = cnt;

    /* fw81: refresh the portal scan cache (see g_wifi_scan_cache note) */
    memcpy(g_wifi_scan_cache, out, (uint32_t)cnt * sizeof(app_ap_item_t));
    g_wifi_scan_cache_cnt   = cnt;
    g_wifi_scan_cache_valid = 1;

    LOG(LOG_LVL_INFO, "[WIFI] STA scan -> %d APs\r\n", cnt);
    return APP_ERR_NONE;
}

static app_wifi_result_t map_fail_reason(void)
{
    wifi_sta_connect_failed_reason_t r = WIFI_STA_CONN_TIMEOUT;

    (void)wifi_get_sta_conn_fail_reason(&r);
    switch (r) {
        case WIFI_STA_CONN_WRONG_PWD:          return APP_WIFI_ERR_WRONG_PWD;
        case WIFI_STA_CONN_TARGET_AP_NOT_FOUND: return APP_WIFI_ERR_AP_NOT_FOUND;
        case WIFI_STA_CONN_TIMEOUT:            return APP_WIFI_ERR_TIMEOUT;
        case WIFI_STA_CONN_REFUSED:            return APP_WIFI_ERR_REFUSED;
        default:                               return (app_wifi_result_t)g_wifi.fail_reason;
    }
}

/* Synchronous. Called by the WebSvr task; may block up to timeout_ms. */
int app_wifi_connect(const char *ssid, const char *pwd,
                     uint32_t timeout_ms, app_wifi_result_t *result)
{
    wifi_sta_connect_t conn;
    wifi_scan_cfg_t scan_cfg;
    uint32_t waited = 0;
    uint8_t got_ip = 0;

    if (!ssid || !pwd || !result) {
        return APP_ERR_PARAM;
    }
    if (ssid[0] == '\0' || strlen(ssid) >= SSID_MAX_LEN ||
        strlen(pwd) >= PASSWORD_MAX_LEN) {
        *result = APP_WIFI_ERR_PARAM;
        return APP_ERR_PARAM;
    }
    if (timeout_ms == 0) {
        timeout_ms = CFG_WIFI_CONN_TIMEOUT_MS;
    }

    OS_MutexLock(&g_wifi.conn_lock, OS_WAIT_FOREVER);
    g_wifi.sta_joining = 1;

    /* Pure AP portal (no-cred boot): joining needs the STA role. Switch
     * to APSTA first - wifi_stop() tears the pure-AP BSS (phone kicked,
     * same known blink as any join). The SoftAP deliberately STAYS DOWN
     * for the whole join: starting it here lets the deferred AP start
     * arm TSF1 with BSSID0==0 before the join writes BSSID0, and that
     * write kills TBTT1 + the radio for ~43 s (bench 20:01:52; fw35's
     * 19:01 "success" was the same wedge hidden by a stale netif IP).
     * The SoftAP comes back post-join instead - app_wifi_start_softap()
     * on the live associated STA, the exact sequence of the proven
     * 16:15 boot-join rearm. */
    if (WIFI_MODE_AP == wifi_current_mode_get()) {
        LOG(LOG_LVL_INFO, "[WIFI] pure AP -> APSTA for join (SoftAP stays down)\r\n");
        if (APP_ERR_NONE != app_wifi_start_apsta()) {
            g_wifi.sta_joining = 0;
            OS_MutexUnlock(&g_wifi.conn_lock);
            *result = APP_WIFI_ERR_REFUSED;
            return APP_ERR_STATE;
        }
    } else if (g_wifi.softap_started) {
        /* fw45: the SoftAP STAYS UP through the join. The lib's CSA-first
         * provisioning (committed 30e4f4cb, in the shipped lib) holds the
         * join at the scan-match, moves the BSS - and the phone, which
         * follows the CSA without reassociating - onto the router's
         * channel, then joins co-channel with NO MAC reset. The BSS and
         * the phone's portal TCP session survive the join end to end.
         *
         * The old "down for join" sequence (fw41-44) kicked the phone for
         * the whole join and the fw44 bench (07:41 "T", 07:42 "123")
         * showed phones NEVER come back: they move to a known network
         * (TP-LINK_C0DE_5G) instead of rejoining an internet-less SoftAP,
         * so the 204/status page was undeliverable on every path.
         *
         * dhcpd also stays up: fw44's SO_BINDTODEVICE pins it to the AP
         * netif, so it can no longer NAK the STA's own exchange with the
         * upstream router (the old reason for tearing it, bench 21:07:54). */
        LOG(LOG_LVL_INFO, "[WIFI] join with SoftAP up (CSA-first, phone stays)\r\n");
    }

    memset(g_wifi.cur_ssid, 0, sizeof(g_wifi.cur_ssid));
    memset(g_wifi.cur_pwd,  0, sizeof(g_wifi.cur_pwd));
    memset(g_wifi.cur_bssid, 0, sizeof(g_wifi.cur_bssid));
    snprintf(g_wifi.cur_ssid, sizeof(g_wifi.cur_ssid), "%s", ssid);
    snprintf(g_wifi.cur_pwd,  sizeof(g_wifi.cur_pwd),  "%s", pwd);

    conn.ssid      = g_wifi.cur_ssid;
    conn.pwd       = g_wifi.cur_pwd;
    conn.bssid     = NULL;

    /* SDK AT+CWJAP parity (ln_at_cmd_wifi.c:694-703): precompute the PMK
     * and hand it to the FW. With psk_value=NULL the FW derives the PMK
     * itself, and in the APSTA boot state that derivation yields wrong
     * key material: the 4-way handshake dies with a perfect wrong-
     * password signature (assoc OK, AP deauths ~4 s later, status 0xc4)
     * even though the password is correct - while CWJAP (psk passed) on
     * the same FW state connects (bench 17:34). This retroactively
     * explains every pwd_len=9 deauth loop since 10:23. Static so it
     * outlives this call for the post-scan join WID. */
    conn.psk_value = NULL;
    if (g_wifi.cur_pwd[0] != '\0') {
        static uint8_t join_psk[40];
        if (0 == ln_psk_calc(g_wifi.cur_ssid, g_wifi.cur_pwd,
                             join_psk, sizeof(join_psk))) {
            conn.psk_value = join_psk;
        } else {
            LOG(LOG_LVL_WARN, "[WIFI] ln_psk_calc failed, FW derives PMK\r\n");
        }
    }

    memset(&scan_cfg, 0, sizeof(scan_cfg));
    scan_cfg.channel   = 0;
    scan_cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    scan_cfg.scan_time = 20;

    /* Pre-join disconnect: clear any FW join/scan/transitional state.
     * Reference-supervisor parity (usr_app.c:784) - and the SDK's own
     * AT+CWJAP does the same (ln_at_cmd_wifi.c:705). Bench 17:29: the
     * boot join issued right after the deferred-AP start was SWALLOWED
     * by the FW without a single scan on air (result=2 after 30 s),
     * while the reconnect attempt WITH this disconnect associated at
     * once, and CWJAP (disconnect-first) works - same credentials. The
     * old join_ever_issued gate (13.10 wedge suspicion) only covered
     * the never-armed case; quiesce-at-web-start keeps that gate. */
    (void)wifi_sta_disconnect();
    g_wifi.join_ever_issued = 1;

    g_wifi.sta_up   = 0;
    g_wifi.sta_down = 0;
    g_wifi.sta_fail = 0;
    wifi_set_state(APP_NET_CONNECTING);

    /* Bench discriminator for the "assoc OK -> AP deauths ~4 s later ->
     * WRONG_PWD" signature: pwd_len=0 means an empty password reached the
     * join (torn/mis-stored credential), pwd_len>0 but failing means the
     * stored password no longer matches the router. */
    LOG(LOG_LVL_INFO, "[WIFI] join ssid=%s pwd=%s\r\n",
        g_wifi.cur_ssid, g_wifi.cur_pwd);
    LOG(LOG_LVL_INFO, "[WIFI] join ssidlen=%d pwdlen=%d\r\n",
        strlen(g_wifi.cur_ssid), strlen(g_wifi.cur_pwd));
    {
        int  jrc  = WIFI_ERR_NONE;
        uint8_t jtry;

        for (jtry = 0; jtry < 3; jtry++) {
            jrc = wifi_sta_connect_v2(&conn, &scan_cfg,
                                      (uint16_t)(timeout_ms / 1000));
            if (WIFI_ERR_NONE == jrc) {
                break;
            }
            LOG(LOG_LVL_ERROR, "[WIFI] connect_v2 rc=%d (try %d/3)\r\n",
                jrc, jtry + 1);
            if (g_wifi.portal_preempt) {
                /* fw61: a portal request knocked the FW join over (see
                 * app_wifi_portal_preempt) - no retries, unwind now. */
                LOG(LOG_LVL_WARN, "[WIFI] join aborted for portal (no retry)\r\n");
                break;
            }
            /* fw129: TARGET_AP_NOT_FOUND fails FAST. A completed sweep
             * without the desired SSID is definitive for this moment -
             * the classic case is a typo'd SSID from the portal (bench
             * 2026-11-26 18:08: ssid "123p" burned the FULL 3x20 s
             * retry window before the failure verdict, the phone's wait
             * page had long given up and never showed the retry form).
             * Retrying identical parameters cannot find an AP the sweep
             * already missed; the reconnect task re-attempts later with
             * its own backoff anyway. */
            {
                wifi_sta_connect_failed_reason_t freason =
                    WIFI_STA_CONN_TIMEOUT;

                if ((WIFI_ERR_NONE == wifi_get_sta_conn_fail_reason(&freason)) &&
                    (freason == WIFI_STA_CONN_TARGET_AP_NOT_FOUND)) {
                    LOG(LOG_LVL_WARN, "[WIFI] target AP not found - "
                                      "no retry (fw129)\r\n");
                    break;
                }
            }
            (void)wifi_sta_disconnect();
            OS_MsDelay(800);
            /* fw128: insurance for any task that hosts this join
             * synchronously - a join is legitimate progress, the WDT
             * must not read its wait as a core stall (see the boot-join
             * note in app_core_init). */
            hal_wdt_cnt_restart(WDT_BASE);
        }
        if (WIFI_ERR_NONE != jrc) {
            g_wifi.sta_joining = 0;
            OS_MutexUnlock(&g_wifi.conn_lock);
            *result = APP_WIFI_ERR_TIMEOUT;
            return APP_ERR_STATE;
        }
    }

    /* fw44: timestamp of association landing (sta_up first observed). Used
     * by both poll loops to hold the deferred SoftAP BSS-up off for
     * EARLY_RETURN_DELAY_MS after association. */
    uint32_t sta_up_at = 0;

    while (waited < timeout_ms) {
        /* fw128: feed while polling - see the connect_v2 retry note above. */
        hal_wdt_cnt_restart(WDT_BASE);
        if (g_wifi.sta_fail) {
            break;
        }
        if (g_wifi.portal_preempt && !g_wifi.sta_up) {
            /* fw61: portal REQ while the boot join is still winding up -
             * stop waiting, the webcfg REQ is already queued. */
            LOG(LOG_LVL_WARN, "[WIFI] join wait aborted for portal (%u ms)\r\n",
                (unsigned int)waited);
            break;
        }
        if (g_wifi.sta_up && (sta_up_at == 0)) {
            sta_up_at = OS_GetTicks();
        }
        if (g_wifi.sta_up && !g_wifi.softap_started && g_wifi.apsta_started &&
            (sta_up_at != 0) && ((OS_GetTicks() - sta_up_at) >= EARLY_RETURN_DELAY_MS)) {
            /* fw44: association landed, but hold the BSS-up off for
             * EARLY_RETURN_DELAY_MS so the 802.11i handshake window is
             * clear of it: the deferred-AP-start register writes landing
             * mid-4WHS killed the STA RX path on the WPA3 join (bench
             * 07:25:11: assoc OK, then ZERO data frames ever after). WPA2
             * PSK completes its 4WHS in ~20 ms, well inside the delay. */
            (void)app_wifi_softap_early_return();
        }
        if (g_wifi.sta_up && netdev_got_ip()) {
            got_ip = 1;
            break;
        }
        /* fw83: IP-acquisition witness, every ~2 s while associated. Three
         * live theories for the SoftAP-up join's 30 s NO-IP (bench 12:15 /
         * 14:27, while the fw76 SoftAP-down join got its IP in 0.4 s): the
         * local dhcpd NAKs the STA's exchange, the STA unicast TX (PTK) is
         * broken so the router never answers, or a stale fastconn static
         * IP confuses the client. This line shows whether DHCP ever STARTS
         * (ip stays 0.0.0.0), lands then drops, or never moves. */
        if (g_wifi.sta_up && ((waited % 2000) < CONNECT_POLL_MS)) {
            char ipw_buf[16] = {0};
            (void)app_wifi_get_ip(ipw_buf, sizeof(ipw_buf));
            LOG(LOG_LVL_INFO, "[WIFI] joinwait %ums: ip=%s got=%d\r\n",
                (unsigned int)waited, ipw_buf, (int)netdev_got_ip());
        }
        OS_MsDelay(CONNECT_POLL_MS);
        waited += CONNECT_POLL_MS;
    }

    /* APSTA contract (reference supervisor): the join WIDs trigger an
     * internal MAC reset + rescan, ~30 s end to end - the attempt can
     * finish just past the poll window. Keep following while the FW is
     * still busy OR already associated (association completes before the
     * DHCP reply: bench log 2026-11-11 had the verdict NO_IP at 43.506
     * and the IP arrive at 44.287 - 0.78 s later). Only a status back to
     * idle (or a failure callback) settles the attempt as failed. */
    if (!got_ip && !g_wifi.sta_fail) {
        uint32_t settle = 0;
        while (settle < 15000) {
            wifi_sta_status_t st = WIFI_STA_STATUS_DISCONNECTED;
            if (g_wifi.sta_fail) {
                break;
            }
            if (g_wifi.portal_preempt && !g_wifi.sta_up) {
                /* fw61: same portal preemption as the main poll loop. */
                LOG(LOG_LVL_WARN, "[WIFI] settle wait aborted for portal\r\n");
                break;
            }
            if (g_wifi.sta_up && (sta_up_at == 0)) {
                sta_up_at = OS_GetTicks();
            }
            if (g_wifi.sta_up && !g_wifi.softap_started && g_wifi.apsta_started &&
                (sta_up_at != 0) && ((OS_GetTicks() - sta_up_at) >= EARLY_RETURN_DELAY_MS)) {
                /* fw44: association landed inside the settle window - same
                 * DELAYED early BSS return as the main poll loop above
                 * (sta_up_at is shared with it, so the 400 ms runs from
                 * first observation, not twice). */
                (void)app_wifi_softap_early_return();
            }
            if (g_wifi.sta_up && netdev_got_ip()) {
                got_ip = 1;
                break;
            }
            /* fw83: same IP witness as the main wait loop (settle window) */
            if (g_wifi.sta_up && ((settle % 2000) < CONNECT_POLL_MS)) {
                char ipw_buf[16] = {0};
                (void)app_wifi_get_ip(ipw_buf, sizeof(ipw_buf));
                LOG(LOG_LVL_INFO, "[WIFI] settle %ums: ip=%s got=%d\r\n",
                    (unsigned int)settle, ipw_buf, (int)netdev_got_ip());
            }
            if (WIFI_ERR_NONE == wifi_get_sta_status(&st) &&
                WIFI_STA_STATUS_SCANING    != st &&
                WIFI_STA_STATUS_CONNECTING != st &&
                WIFI_STA_STATUS_CONNECTED  != st) {
                break;   /* attempt gave up: not busy, not associated */
            }
            OS_MsDelay(CONNECT_POLL_MS);
            settle += CONNECT_POLL_MS;
        }
    }

    if (!got_ip && !g_wifi.sta_fail && netdev_got_ip()) {
        got_ip = 1;
    }

    OS_MutexUnlock(&g_wifi.conn_lock);

    if (!got_ip) {
        *result = g_wifi.sta_fail ? map_fail_reason() : APP_WIFI_ERR_NO_IP;
        wifi_set_state(APP_NET_FAILED);
        LOG(LOG_LVL_WARN, "[WIFI] connect failed, result=%d\r\n", *result);

        if (!g_wifi.softap_started && g_wifi.apsta_started) {
            /* Portal-cred path: the SoftAP was kept down through the join
             * - bring it back so the phone can reassociate and the FAIL
             * page is deliverable on the original TCP connection. */
            app_wifi_portal_softap_return();
        } else if (g_wifi.softap_netif_hold) {
            /* fw42 early-return tail on a FAILED join: the BSS has been up
             * since association time (phone reassociated, its DHCP stalled
             * against the held dhcpd). Grace first: an IP that lands just
             * past the verdict window is adopted by core_check_sta_online()
             * (bench 17:44: verdict NO_IP, IP arrived 0.8 s later) - do not
             * raise dhcpd into that window, it would NAK the completing
             * exchange. The phone retries DHCP on its own after release. */
            OS_MsDelay(3000);
            app_wifi_softap_release_hold();
        }

        /* fw46: same beacon-engine check as the success tail - a failed
         * join can leave TSF1 dead as well, and without beacons the phone
         * cannot find DUKA to retry the provisioning. Runs while
         * sta_joining is still set so the health check stays out of the
         * radio. */
        if (g_wifi.softap_started && !app_wifi_softap_engine_alive()) {
            LOG(LOG_LVL_WARN, "[WIFI] portal join failed, BSS engine down, rearming\r\n");
            (void)app_wifi_softap_rearm_bss();
        }
        g_wifi.sta_joining = 0;
        return APP_ERR_NONE;
    }

    *result = APP_WIFI_OK;
    {
        tcpip_ip_info_t info;
        char ip[APP_IP_MAX_LEN] = {0};
        if (0 == netdev_get_ip_info(NETIF_IDX_STA, &info)) {
            snprintf(ip, sizeof(ip), "%s", ip4addr_ntoa(&info.ip));
        }
        (void)app_core_set_ip(ip);
    }
    wifi_set_state(APP_NET_CONNECTED);

    (void)app_core_post_simple(APP_EVT_GOT_IP);

    if (!g_wifi.softap_started && g_wifi.apsta_started) {
        /* Portal-cred path: bring the SoftAP back now, channel-following
         * the freshly associated STA - the exact sequence of the proven
         * 16:15 boot-join rearm (deferred AP start on a live radio). */
        app_wifi_portal_softap_return();
    } else if (g_wifi.softap_netif_hold) {
        /* fw42 early-return tail: BSS has been up since association time
         * (phone already reassociated); the STA IP just settled - release
         * the AP netif + dhcpd, then the phone's captive probe gets the
         * verdict and the portal serves the success status page. */
        app_wifi_softap_release_hold();
    }

    /* fw46: beacon-engine check for EVERY tail. The fw45 bench showed the
     * join leaves the SoftAP data plane alive but TSF1 (beacon engine)
     * dead: associated phones stop seeing beacons and drop on their own
     * timeout, new phones cannot discover DUKA at all. A LIGHT rearm
     * restores the beacons - the phone rides it out (fw45 bench:
     * reassociated 8 s later and still got the online verdict). With the
     * fw46 lib SE guard the BSS restart no longer deletes the router's
     * cross-wired entry, so the uplink survives the rearm. Runs after the
     * hold release so the portal join tail is covered too. */
    if (g_wifi.softap_started && !app_wifi_softap_engine_alive()) {
        LOG(LOG_LVL_INFO, "[WIFI] join done, BSS engine down, rearming\r\n");
        (void)app_wifi_softap_rearm_bss();
    }

    g_wifi.sta_joining = 0;
    LOG(LOG_LVL_INFO, "[WIFI] connected to \"%s\"\r\n", g_wifi.cur_ssid);
    return APP_ERR_NONE;
}

app_net_state_t app_wifi_get_state(void)
{
    return g_wifi.state;
}

/* Portal pacing input: whether the APSTA stack is already running. A
 * FRESHLY started FW needs the conservative SoftAP delay (its internal
 * scan / MAC reset tears an early BSS); one that has been up since boot
 * and just got quiesced only needs a short settle. */
uint8_t app_wifi_apsta_is_started(void)
{
    return g_wifi.apsta_started ? 1 : 0;
}

/* See header. Gate for core_start_webcfg()'s quiesce. */
uint8_t app_wifi_join_ever_issued(void)
{
    return g_wifi.join_ever_issued ? 1 : 0;
}

/* True while the portal BSS runs in pure AP mode (no-cred boot). */
uint8_t app_wifi_in_pure_ap(void)
{
    return (WIFI_MODE_AP == wifi_current_mode_get()) ? 1 : 0;
}

/* True when any AP plane is up (APSTA SoftAP or pure AP) - health-check
 * gate, independent of the web plane. */
uint8_t app_wifi_ap_plane_active(void)
{
    return (g_wifi.softap_started || g_wifi.apsta_started) ? 1 : 0;
}

/* True while a STA join attempt is driving the FW. The join WIDs carry a
 * full MAC reset that (by design on this lib) tears the SoftAP BSS down -
 * callers driving the SoftAP (health check / reload) must stay out of the
 * radio until the attempt settles. Covers both our explicit join window
 * and the FW's own scan/connect phase. */
uint8_t app_wifi_join_in_progress(void)
{
    wifi_sta_status_t st = WIFI_STA_STATUS_DISCONNECTED;

    if (g_wifi.sta_joining) {
        return 1;
    }
    if (WIFI_ERR_NONE == wifi_get_sta_status(&st) &&
        (WIFI_STA_STATUS_SCANING    == st ||
         WIFI_STA_STATUS_CONNECTING == st)) {
        return 1;
    }
    return 0;
}

int app_wifi_get_ip(char *buf, size_t len)
{
    tcpip_ip_info_t info;

    if (!buf || len < 8) {
        return APP_ERR_PARAM;
    }
    if (0 != netdev_get_ip_info(NETIF_IDX_STA, &info)) {
        snprintf(buf, len, "%s", "");
        return APP_ERR_NOT_READY;
    }
    snprintf(buf, len, "%s", ip4addr_ntoa(&info.ip));
    return APP_ERR_NONE;
}

int app_wifi_get_rssi(int8_t *rssi)
{
    if (!rssi) {
        return APP_ERR_PARAM;
    }
    if (WIFI_ERR_NONE != wifi_sta_get_rssi(rssi)) {
        *rssi = 0;
        return APP_ERR_NOT_READY;
    }
    return APP_ERR_NONE;
}

int app_wifi_is_online(uint8_t *yes)
{
    wifi_sta_status_t st = WIFI_STA_STATUS_DISCONNECTED;

    if (!yes) {
        return APP_ERR_PARAM;
    }
    *yes = 0;
    if (WIFI_ERR_NONE == wifi_get_sta_status(&st) &&
        WIFI_STA_STATUS_CONNECTED == st && netdev_got_ip()) {
        *yes = 1;
    }
    return APP_ERR_NONE;
}

int app_wifi_get_sta_num(uint8_t *num)
{
    if (!num) {
        return APP_ERR_PARAM;
    }
    *num = g_wifi.sta_num;
    return APP_ERR_NONE;
}

static void reconnect_task(void *params)
{
    uint32_t backoff_ms = 1000;
    app_wifi_cred_t cred;
    app_wifi_result_t res;

    (void)params;
    if (APP_ERR_NONE != app_config_get_cred(&cred)) {
        g_wifi.reconnect_running = 0;
        return;
    }

    while (!g_wifi.reconnect_stop) {
        uint8_t online = 0;

        OS_MsDelay(backoff_ms);
        if (g_wifi.reconnect_stop) {
            break;
        }
        if (APP_ERR_NONE == app_wifi_is_online(&online) && online) {
            break;
        }
        (void)app_wifi_connect(cred.ssid, cred.pwd, 15000, &res);
        if (res == APP_WIFI_OK) {
            break;
        }
        backoff_ms *= 2;
        if (backoff_ms > 30000) {
            backoff_ms = 30000;
        }
    }

    if (!g_wifi.reconnect_stop) {
        /* D6: only a WiFi reconnect triggers relocation */
        (void)app_core_post_simple(APP_EVT_STA_RECONNECTED);
    }
    g_wifi.reconnect_running = 0;
    OS_ThreadDelete(NULL);
}

int app_wifi_reconnect_start(void)
{
    static OS_Thread_t th;

    if (g_wifi.reconnect_running) {
        return APP_ERR_NONE;
    }
    g_wifi.reconnect_stop    = 0;
    g_wifi.reconnect_running = 1;
    if (OS_OK != OS_ThreadCreate(&th, "WifiReconn", reconnect_task, NULL,
                                 OS_PRIORITY_BELOW_NORMAL, 2 * 1024)) {
        g_wifi.reconnect_running = 0;
        return APP_ERR_NO_MEM;
    }
    return APP_ERR_NONE;
}

void app_wifi_reconnect_stop(void)
{
    /* Portal owns the radio from here (AT+WEBSERVER=1 / AT+FACTORY): stop
     * the boot retry loop so it does not fight the portal's POST join with
     * stale credentials. The task exits within one backoff window.
     * fw127: WAIT for it. The old flag-only stop let the task sit inside
     * its 15 s connect holding the fw cfg cmd_lock while the caller (the
     * core's factory_reset) immediately ran quiesce -> wifi_sta_disconnect
     * -> the same cmd_lock with an infinite wait - the core stalled past
     * the WDT window (bench 2026-11-26 16:58, AT console died with it).
     * Bounded drain, WDT fed while waiting: the core is progressing, not
     * stalled. */
    int wait_n = 0;

    g_wifi.reconnect_stop = 1;

    while (g_wifi.reconnect_running && (wait_n++ < 200)) {
        hal_wdt_cnt_restart(WDT_BASE);
        OS_MsDelay(100);
    }

    if (g_wifi.reconnect_running) {
        LOG(LOG_LVL_WARN, "[WIFI] reconnect task still draining after 20 s "
                          "(fw127)\r\n");
    }
}

void app_wifi_reset_runtime_state(void)
{
    /* AT+CWMODE already called wifi_stop() and put both netifs down.
     * Drop our bookkeeping so app_wifi_start_apsta() does a clean bring-up;
     * the wifi_manager callbacks registered in app_wifi_init() stay valid. */
    g_wifi.apsta_started       = 0;
    g_wifi.softap_started      = 0;
    g_wifi.softap_ever_started = 0;
    g_wifi.softap_netif_up     = 0;
    g_wifi.softap_netif_hold   = 0;   /* fw42 */
    g_wifi.softap_startup_evt  = 0;
    g_wifi.sta_num             = 0;
    g_wifi.reconnect_running   = 0;
    g_wifi.join_ever_issued    = 0;   /* FW is fresh after wifi_stop() */
    g_apsta_ap_started         = 0;
    g_apsta_need_restart       = 0;
}

int app_wifi_ap_reload(void)
{
    /* AT+CWSAP changed the SoftAP config while it was up: tear the BSS down
     * and start it again from the fresh KV config. Mode-aware: the pure-AP
     * portal must reload through the same path that started it. */
    (void)app_wifi_stop_softap();
    OS_MsDelay(200);
    if (WIFI_MODE_AP == wifi_current_mode_get()) {
        return app_wifi_start_ap_only();
    }
    return app_wifi_start_softap();
}

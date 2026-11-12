#include <string.h>
#include <stdio.h>

#include "app_wifi.h"
#include "app_config.h"
#include "app_core.h"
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
    volatile uint8_t    softap_startup_evt;
    uint8_t             reconnect_running;
    volatile uint8_t    reconnect_stop;  /* ask reconnect_task to exit */
    volatile uint8_t    sta_joining;     /* app_wifi_connect() in progress */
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
    softap_netif_bring_up();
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

int app_wifi_init(void)
{
    memset(&g_wifi, 0, sizeof(g_wifi));
    OS_SemaphoreCreate(&g_wifi.scan_sem, 0, 1);
    OS_MutexCreate(&g_wifi.lock);
    OS_MutexCreate(&g_wifi.conn_lock);
    g_wifi.state = APP_NET_UNCONFIGURED;

    /* wifi_manager_init() returns LN_TRUE(1), not WIFI_ERR_NONE(0) */
    (void)wifi_manager_init();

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

    if (g_wifi.softap_started) {
        return APP_ERR_NONE;
    }

    /* Switching from a running APSTA stack to pure AP: full stop first. */
    if (g_wifi.apsta_started) {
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
    LOG(LOG_LVL_INFO, "[WIFI] BSS rearmed ch=%d\r\n", g_ap_cfg.ext_cfg.channel);
    return APP_ERR_NONE;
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
     * same known blink as any join), then bring APSTA + SoftAP back so
     * the join's own rearm path has the roles it expects. */
    if (WIFI_MODE_AP == wifi_current_mode_get()) {
        LOG(LOG_LVL_INFO, "[WIFI] pure AP -> APSTA for join\r\n");
        if ((APP_ERR_NONE != app_wifi_start_apsta()) ||
            (APP_ERR_NONE != app_wifi_start_softap())) {
            g_wifi.sta_joining = 0;
            OS_MutexUnlock(&g_wifi.conn_lock);
            *result = APP_WIFI_ERR_REFUSED;
            return APP_ERR_STATE;
        }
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
            (void)wifi_sta_disconnect();
            OS_MsDelay(800);
        }
        if (WIFI_ERR_NONE != jrc) {
            g_wifi.sta_joining = 0;
            OS_MutexUnlock(&g_wifi.conn_lock);
            *result = APP_WIFI_ERR_TIMEOUT;
            return APP_ERR_STATE;
        }
    }

    while (waited < timeout_ms) {
        if (g_wifi.sta_fail) {
            break;
        }
        if (g_wifi.sta_up && netdev_got_ip()) {
            got_ip = 1;
            break;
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
            if (g_wifi.sta_up && netdev_got_ip()) {
                got_ip = 1;
                break;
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

        if (g_wifi.softap_started && !app_wifi_softap_engine_alive()) {
            /* The join's MAC reset tore the SoftAP BSS down; bring it back
             * with the LIGHT rearm (no deauth/netif cycle - see
             * app_wifi_softap_rearm_bss) so the phone can reassociate.
             * Must run while sta_joining is still set so the health check
             * stays out of the radio. */
            LOG(LOG_LVL_WARN, "[WIFI] portal join failed, BSS down, rearming\r\n");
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

    if (g_wifi.softap_started && !app_wifi_softap_engine_alive()) {
        /* The join's MAC reset tore the BSS; bring it back with the LIGHT
         * rearm following the now-known STA channel (reference supervisor
         * parity). The heavy reload (deauth_all + netif cycle) is poison
         * here: it tears the cross-wired router SE and kills the uplink
         * (bench 17:39/17:59). */
        LOG(LOG_LVL_INFO, "[WIFI] join done, BSS down, rearming\r\n");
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
     * stale credentials. The task exits within one backoff window. */
    g_wifi.reconnect_stop = 1;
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

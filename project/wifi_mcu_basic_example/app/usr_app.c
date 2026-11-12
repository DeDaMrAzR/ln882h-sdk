#include "osal/osal.h"
#include "utils/debug/log.h"
#include "wifi.h"
#include "wifi_port.h"
#include "netif/ethernetif.h"
#include "wifi_manager.h"
#include "lwip/tcpip.h"
#include "drv_adc_measure.h"
#include "utils/debug/ln_assert.h"
#include "utils/system_parameter.h"
#include "utils/sysparam_factory_setting.h"
#include "utils/ln_psk_calc.h"
#include "utils/power_mgmt/ln_pm.h"
#include "hal/hal_adc.h"
#include "ln_nvds.h"
#include "ln_wifi_err.h"
#include "ln_misc.h"
#include "ln882h.h"
#include "hal/hal_flash.h"
#include "usr_app.h"

#define PM_DEFAULT_SLEEP_MODE             (ACTIVE)
#define PM_WIFI_DEFAULT_PS_MODE           (WIFI_NO_POWERSAVE)
#define WIFI_TEMP_CALIBRATE               (1)

#define WIFI_USER_USE_WPA3                (1) /* 0: Not use; 1: Use */

/* AP-first bench (2026-09-02): bring the SoftAP up ALONE on the configured */
/* channel, hold it AP-only so beacon / phone-assoc / DHCP can be verified  */
/* with zero STA activity, and only then connect the STA. This flips the    */
/* original STA-first order and is the decisive split for the missing-      */
/* beacon symptom: beacon alive in the AP-only window -> the STA-join-then- */
/* AP path is what breaks it; beacon dead here too -> the beacon pipeline   */
/* itself. Set 0 to restore the STA-first order (hold + fallback loop).     */
#define APSTA_AP_FIRST                  0
/* AP-only verification window before the first STA join (seconds). */
#define APSTA_STA_START_HOLD_S          10

#define USR_APP_TASK_STACK_SIZE           (8*256) //Byte

#if (LWIP_DHCP == 0)
    #define LOCAL_STATIC_IP_ADDR "192.168.1.123"
    #define LOCAL_STATIC_GW_ADDR "192.168.1.1"
    #define LOCAL_STATIC_NM_ADDR "255.255.255.0"
#endif

#if WIFI_TEMP_CALIBRATE
static OS_Thread_t g_temp_cal_thread;
#define TEMP_APP_TASK_STACK_SIZE          (4*256) //Byte
#endif

static OS_Thread_t g_usr_app_thread;

/* declaration */
static void wifi_connect_status_dump(void);
static void apsta_start_softap_now(void);
static void usr_app_task_entry(void *params);
static void temp_cal_app_task_entry(void *params);

/* AP+STA debug (mh.c): periodic snapshot of the shared HW registers the   */
/* STA role depends on - called from the status loop to catch clobbering. */
extern void machw_apsta_dump_shared_regs(void);
/* AP+STA: hardware witness for the SoftAP beacon engine (TSF1/TBTT1 on?). */
extern uint8_t machw_apsta_ap_engine_alive(void);

/* AP+STA coexistence: the two roles need independent MAC addresses and    */
/* independent PSK buffers (a shared buffer would be clobbered when the    */
/* deferred SoftAP start recalculates while the STA is using it).          */
static uint8_t sta_mac_addr[6]    = {0x0};
static uint8_t ap_mac_addr[6]     = {0x0};
static uint8_t psk_value_sta[40]  = {0x0};
static uint8_t psk_value_ap[40]   = {0x0};

/* Visible to the AT layer (ln_at_cmd_wifi.c): CWSAP in mode 3 checks     */
/* whether the SoftAP is already up before requesting the full reload.    */
uint8_t g_apsta_ap_started = 0;
/* Set by AT (CWSAP reconfig with the AP up) or by the supervisor's       */
/* channel-conflict check; consumed by the supervisor's reload path.      */
volatile uint8_t g_apsta_need_restart = 0;
/* Mode-3 only: KV station credentials were found at bring-up - the retry */
/* loop must not issue an empty-ssid join when they are absent.           */
static uint8_t g_apsta_sta_cred_ok = 0;

/* KV-backed credential buffers: sysparam_*_cfg_get() writes THROUGH the  */
/* caller's pointers, so the global connect / ap_cfg must point at        */
/* persistent storage, not at string literals or parser temporaries.      */
static char    sta_ssid[SSID_MAX_LEN]      = {0};
static char    sta_pwd[PASSWORD_MAX_LEN]   = {0};
static uint8_t sta_bssid[BSSID_LEN]        = {0};
static char    ap_kv_ssid[SSID_MAX_LEN]    = {0};
static char    ap_kv_pwd[PASSWORD_MAX_LEN] = {0};

#define DEFAULT_SSID_PREFIX   "LN_WiFi-"
char g_softap_ssid[SSID_MAX_LEN]    = DEFAULT_SSID_PREFIX;
char g_softap_pwd[PASSWORD_MAX_LEN] = "12345678";

wifi_sta_connect_t connect = {
    //.ssid    = "LN_LAB_TEST",
    .ssid    = "T",
    //.ssid    = "MiWrt_2.4G",
    .pwd     = "12345678",
    .bssid   = NULL,
    .psk_value = NULL,
};

wifi_scan_cfg_t scan_cfg = {
        .channel   = 0,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time = 20,
};

wifi_softap_cfg_t ap_cfg = {
    .ssid            = "882HC",//g_softap_ssid,
    //.pwd             = "12345678",//g_softap_pwd,
    .pwd             = "",//g_softap_pwd,
    //.bssid           = mac_addr,
    .ext_cfg = {
        .channel         = 1,
        .authmode        = WIFI_AUTH_OPEN,//WIFI_AUTH_WPA2_PSK,//WIFI_AUTH_OPEN,//WIFI_AUTH_WPA_WPA2_PSK,//WIFI_AUTH_OPEN,
        .ssid_hidden     = 0,
        .beacon_interval = 100,
        .psk_value = NULL,
    }
};

static uint32_t djb_hash_hexdata(const char *input, uint32_t len)
{
    uint32_t hash = 5381;
    int c = *input;

    for (uint32_t i = 0; i < len; i++)
    {
        hash = ((hash << 5) + hash) + c; /* hash * 33 + c */
        input++;
        c = *input;
    }
    return hash;
}

static void chip_uuid_generate_mac(uint8_t mac[6])
{
    uint8_t chip_uid[16] = {0};
    uint32_t hash = 0;
    hal_flash_read_unique_id(chip_uid);
    hash = djb_hash_hexdata((const char *)chip_uid, sizeof(chip_uid));
    mac[0] = 0x00;
    mac[1] = 0x50;
    mac[2] = (uint8_t)((hash) & 0xFF);
    mac[3] = (uint8_t)((hash >> 8) & 0xFF);
    mac[4] = (uint8_t)((hash >> 16) & 0xFF);
    mac[5] = (uint8_t)((hash >> 24) & 0xFF);
}

static void wifi_scan_complete_cb(void * arg)
{
    LN_UNUSED(arg);

    ln_list_t *list;
    uint8_t node_count = 0;
    ap_info_node_t *pnode;

    wifi_manager_ap_list_update_enable(LN_FALSE);

    // 1.get ap info list.
    wifi_manager_get_ap_list(&list, &node_count);

    // 2.print all ap info in the list.
    LN_LIST_FOR_EACH_ENTRY(pnode, ap_info_node_t, list,list)
    {
        uint8_t * mac = (uint8_t*)pnode->info.bssid;
        ap_info_t *ap_info = &pnode->info;

        LOG(LOG_LVL_INFO, "\tCH=%2d,RSSI= %3d,", ap_info->channel, ap_info->rssi);
        LOG(LOG_LVL_INFO, "BSSID:[%02X:%02X:%02X:%02X:%02X:%02X],SSID:\"%s\"\r\n", \
                           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], ap_info->ssid);
    }

    wifi_manager_ap_list_update_enable(LN_TRUE);
}

static void wifi_connect_failed_cb(void * arg)
{
    wifi_sta_connect_failed_reason_t reason = *(wifi_sta_connect_failed_reason_t*)arg;
    LOG(LOG_LVL_INFO, "############ wifi_connect_failed!, reason = %d, please retry. ############\r\n", reason);
    wifi_connect_status_dump();
}

/* wifi_init_sta / wifi_init_ap / wifi_init_apsta (bench direct-call       */
/* bring-up with compile-time credentials) were folded into               */
/* usr_app_wifi_mode_bringup() below - power-on KV dispatch and AT+CWMODE  */
/* switching now share that single entry point.                           */

static void ap_startup_cb(void * arg)
{
    netdev_set_state(NETIF_IDX_AP, NETDEV_UP);
}

/* AP+STA coexistence: start the deferred SoftAP role. Runs in the usr_app */
/* task only - the channel query is a WID transaction and must not happen  */
/* from a wifi_cfg callback context (it would deadlock on rxcmd_sem).      */
static void apsta_start_softap_now(void)
{
    uint8_t ch = 0;
    wifi_sta_status_t sta_status = WIFI_STA_STATUS_DISCONNECTED;

    if (g_apsta_ap_started != 0)
    {
        return;
    }
    g_apsta_ap_started = 1;

    LOG(LOG_LVL_INFO, "APSTA: softap start now, querying channel...\r\n");

    /* Follow the STA's channel only while it is actually associated.     */
    /* Before association wifi_get_channel() reports the scan-residue    */
    /* channel, which must not override the configured SoftAP channel.   */
    if ((WIFI_ERR_NONE == wifi_get_sta_status(&sta_status)) &&
        (WIFI_STA_STATUS_CONNECTED == sta_status) &&
        (WIFI_ERR_NONE == wifi_get_channel(&ch)) && (ch != 0))
    {
        ap_cfg.ext_cfg.channel = ch;
    }
    LOG(LOG_LVL_INFO, "APSTA: channel query done, ch=%d\r\n", ch);
    LOG(LOG_LVL_INFO, "APSTA: starting SoftAP \"%s\" on channel %d   password: %s\r\n",
        ap_cfg.ssid, ap_cfg.ext_cfg.channel, ap_cfg.pwd);

    if (WIFI_ERR_NONE != wifi_apsta_softap_start(&ap_cfg))
    {
        LOG(LOG_LVL_ERROR, "[%s, %d]wifi_apsta_softap_start() fail.\r\n", __func__, __LINE__);
    }
}

/* Load the SoftAP configuration from KV (factory defaults on miss) and    */
/* repoint the global ap_cfg at persistent buffers, so the deferred start   */
/* (channel-follow / fallback) and the AT CWSAP path see the same stored    */
/* credentials. Called on every bring-up, never with the FW running.        */
/* apsta_open_only: mode-3 guard - the APSTA WPA authenticator chain is    */
/* not yet ported to this tree, so a WPA/WPA2 SoftAP in AP+STA mode        */
/* dead-ends the client at the 4-way (M1 leaves through the STA uplink     */
/* toward the upstream router). Until that lands, mode 3 forces OPEN no    */
/* matter what KV holds; pure AP (mode 2) keeps full WPA support.          */
static void apsta_softap_cfg_load_from_kv(uint8_t apsta_open_only)
{
    if (0 != sysparam_softap_ssidpwd_cfg_get(ap_kv_ssid, ap_kv_pwd))
    {
        snprintf(ap_kv_ssid, sizeof(ap_kv_ssid), "%s", SOFTAP_SSID);
        ap_kv_pwd[0] = '\0';
    }
    if (0 != sysparam_softap_ext_cfg_get(&ap_cfg.ext_cfg))
    {
        ap_cfg.ext_cfg.channel         = SOFTAP_CHANNEL;
        ap_cfg.ext_cfg.authmode        = WIFI_AUTH_OPEN;
        ap_cfg.ext_cfg.ssid_hidden     = SOFTAP_SSID_HIDDEN;
        ap_cfg.ext_cfg.beacon_interval = 100;
    }

    if ((apsta_open_only != 0) && (ap_cfg.ext_cfg.authmode != WIFI_AUTH_OPEN))
    {
        LOG(LOG_LVL_WARN, "APSTA: SoftAP forced OPEN in mode 3 "
            "(WPA chain not ported yet)\r\n");
        ap_kv_pwd[0] = '\0';
        ap_cfg.ext_cfg.authmode = WIFI_AUTH_OPEN;
        ap_cfg.ext_cfg.psk_value = NULL;
    }

    ap_cfg.ssid  = ap_kv_ssid;
    ap_cfg.pwd   = ap_kv_pwd;
    ap_cfg.bssid = ap_mac_addr;

    ap_cfg.ext_cfg.psk_value = NULL;
    if ((strlen(ap_cfg.pwd) != 0) &&
        (ap_cfg.ext_cfg.authmode != WIFI_AUTH_OPEN) &&
        (ap_cfg.ext_cfg.authmode != WIFI_AUTH_WEP)) {
        if (0 == ln_psk_calc(ap_cfg.ssid, ap_cfg.pwd, psk_value_ap, sizeof (psk_value_ap))) {
            ap_cfg.ext_cfg.psk_value = psk_value_ap;
            hexdump(LOG_LVL_INFO, "ap psk value ", psk_value_ap, sizeof(psk_value_ap));
        }
    } else if (strlen(ap_cfg.pwd) == 0) {
        ap_cfg.ext_cfg.authmode = WIFI_AUTH_OPEN;
    }
}

/* (Re)load the STA credentials from KV into the static buffers and        */
/* recompute the psk; maintains g_apsta_sta_cred_ok. Returns 1 when usable */
/* credentials were found. Pure KV + RAM work (no WID), so the AT task may */
/* call the refresh wrapper below directly.                                */
static uint8_t apsta_sta_cred_load_from_kv(void)
{
    memset(sta_ssid, 0, sizeof(sta_ssid));
    memset(sta_pwd, 0, sizeof(sta_pwd));
    memset(sta_bssid, 0, sizeof(sta_bssid));
    connect.ssid      = sta_ssid;
    connect.pwd       = sta_pwd;
    connect.bssid     = sta_bssid;
    connect.psk_value = NULL;

    if ((0 == sysparam_sta_conn_cfg_get(&connect)) && (strlen(sta_ssid) != 0))
    {
        g_apsta_sta_cred_ok = 1;
        if (strlen(sta_pwd) != 0) {
            if (0 == ln_psk_calc(connect.ssid, connect.pwd,
                                 psk_value_sta, sizeof (psk_value_sta))) {
                connect.psk_value = psk_value_sta;
                hexdump(LOG_LVL_INFO, "sta psk value ", psk_value_sta, sizeof(psk_value_sta));
            }
        }
        return 1;
    }

    g_apsta_sta_cred_ok = 0;
    return 0;
}

/* AT (CWJAP in mode 3) rewrote the stored STA credentials: reload them so */
/* the supervisor retry loop uses the new ones without a mode re-enter or  */
/* reboot. No-op outside AP+STA mode.                                      */
void usr_app_apsta_sta_cfg_refresh(void)
{
    if (WIFI_MODE_AP_STATION != wifi_current_mode_get()) {
        return;
    }
    if (apsta_sta_cred_load_from_kv()) {
        LOG(LOG_LVL_INFO, "APSTA: sta cfg refreshed from kv (\"%s\")\r\n", connect.ssid);
    } else {
        LOG(LOG_LVL_INFO, "APSTA: sta cfg refresh - kv empty\r\n");
    }
}

/* Single mode bring-up entry, shared by the power-on KV dispatch and      */
/* AT+CWMODE switching (and by the supervisor's APSTA reload path).        */
/* Precondition: the FW is already stopped (wifi_stop) - the AT switch     */
/* path and the reload path both do it, and at power-on nothing runs yet.  */
/* Only synchronous WID start transactions execute here (seconds at       */
/* most); everything deferred - SoftAP start, STA retry, fallback,        */
/* reloads - belongs to the supervisor loop in usr_app_task_entry.        */
int usr_app_wifi_mode_bringup(wifi_mode_t mode)
{
    sta_ps_mode_t ps_mode = PM_WIFI_DEFAULT_PS_MODE;

    g_apsta_ap_started   = 0;
    g_apsta_need_restart = 0;
    g_apsta_sta_cred_ok  = 0;

    if (0 != sysparam_sta_powersave_get(&ps_mode)) {
        ps_mode = PM_WIFI_DEFAULT_PS_MODE;
    }

    /* STA MAC: honor KV (CIPSTAMAC / a previous bring-up wrote it);      */
    /* derive from the chip UUID on a miss so the first boot always has   */
    /* one. The UUID hash is deterministic, so both paths agree anyway.   */
    if (0 != sysparam_sta_mac_get(sta_mac_addr)) {
        chip_uuid_generate_mac(sta_mac_addr);
        sysparam_sta_mac_update((const uint8_t *)sta_mac_addr);
    }
    netdev_set_mac_addr(NETIF_IDX_STA, sta_mac_addr);

    LOG(LOG_LVL_INFO, "BRINGUP: mode=%d, sta_mac=%02X:%02X:%02X:%02X:%02X:%02X\r\n",
        (int)mode, sta_mac_addr[0], sta_mac_addr[1], sta_mac_addr[2],
        sta_mac_addr[3], sta_mac_addr[4], sta_mac_addr[5]);

    if (mode == WIFI_MODE_AP)
    {
        /* Pure AP: mirror the AT CWSAP configuration path - KV ip/dhcpd, */
        /* KV softap MAC (fallback STA+1), netdev AP up, then BSS start.  */
        tcpip_ip_info_t ip_info = {0};
        server_config_t server_config = {0};

        apsta_softap_cfg_load_from_kv(0);

        if (0 != sysparam_softap_mac_get(ap_mac_addr)) {
            memcpy(ap_mac_addr, sta_mac_addr, 6);
            ap_mac_addr[5] += 1;
            sysparam_softap_mac_update((const uint8_t *)ap_mac_addr);
        }

        sysparam_softap_ip_info_get(&ip_info);
        sysparam_dhcpd_cfg_get(&server_config);
        if (LN_FALSE != dhcpd_is_running()) {
            dhcpd_stop();
        }
        dhcpd_curr_config_set(&server_config);

        netdev_set_mac_addr(NETIF_IDX_AP, ap_mac_addr);
        netdev_set_ip_info(NETIF_IDX_AP, &ip_info);
        netdev_set_state(NETIF_IDX_AP, NETDEV_UP);
        netdev_set_active(NETIF_IDX_AP);
        wifi_manager_reg_event_callback(WIFI_MGR_EVENT_SOFTAP_STARTUP, &ap_startup_cb);

        LOG(LOG_LVL_INFO, "BRINGUP: softAP \"%s\" ch=%d auth=%d\r\n",
            ap_cfg.ssid, ap_cfg.ext_cfg.channel, ap_cfg.ext_cfg.authmode);
        if (WIFI_ERR_NONE != wifi_softap_start(&ap_cfg)) {
            LOG(LOG_LVL_ERROR, "[%s, %d]wifi_softap_start() fail.\r\n", __func__, __LINE__);
            return -1;
        }
        return 0;
    }

    /* STA-capable modes share the event callbacks + WPA3 enable. */
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_SCAN_COMPLETE, &wifi_scan_complete_cb);
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_CONNECT_FAILED, &wifi_connect_failed_cb);
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_SOFTAP_STARTUP, &ap_startup_cb);
#if (WIFI_USER_USE_WPA3 == 1)
    extern void ln_wpa_sae_enable(void);
    ln_wpa_sae_enable();
#endif

#if (LWIP_DHCP == 0)
    /* static STA ip when the dhcp client is compiled out (old wifi_init_sta parity) */
    {
        tcpip_ip_info_t ip_info;
        ip_info.ip.addr      = ipaddr_addr((const char *)LOCAL_STATIC_IP_ADDR);
        ip_info.gw.addr      = ipaddr_addr((const char *)LOCAL_STATIC_GW_ADDR);
        ip_info.netmask.addr = ipaddr_addr((const char *)LOCAL_STATIC_NM_ADDR);
        netdev_set_ip_info(NETIF_IDX_STA, &ip_info);
    }
#endif

    if (mode == WIFI_MODE_STATION)
    {
        netdev_set_active(NETIF_IDX_STA);
        if (WIFI_ERR_NONE != wifi_sta_start(sta_mac_addr, ps_mode)) {
            LOG(LOG_LVL_ERROR, "[%s]wifi sta start failed!!!\r\n", __func__);
            return -1;
        }
        return 0; /* idle - AT+CWJAP owns the connect */
    }

    /* AP+STA coexistence: STA primary, SoftAP deferred to the supervisor. */
    {
        tcpip_ip_info_t ip_info;
        server_config_t server_config;

        /* SoftAP side network configuration (applied before the BSS comes up) */
        ip_info.ip.addr      = ipaddr_addr((const char *)"192.168.4.1");
        ip_info.gw.addr      = ipaddr_addr((const char *)"192.168.4.1");
        ip_info.netmask.addr = ipaddr_addr((const char *)"255.255.255.0");

        server_config.server.addr   = ip_info.ip.addr;
        server_config.port          = 67;
        server_config.lease         = 2880;
        server_config.renew         = 2880;
        server_config.ip_start.addr = ipaddr_addr((const char *)"192.168.4.100");
        server_config.ip_end.addr   = ipaddr_addr((const char *)"192.168.4.150");
        server_config.client_max    = 3;
        dhcpd_curr_config_set(&server_config);

        /* MAC pairing: SoftAP = STA + 1 (byte5). The same-MAC A/B bench   */
        /* (2026-09-01) excluded the address dimension; the +1 pairing is */
        /* the verified HW contract for the shared CE/own-MAC slots.      */
        memcpy(ap_mac_addr, sta_mac_addr, 6);
        ap_mac_addr[5] += 1;
        sysparam_sta_mac_update((const uint8_t *)sta_mac_addr);
        sysparam_softap_mac_update((const uint8_t *)ap_mac_addr);

        netdev_set_mac_addr(NETIF_IDX_AP, ap_mac_addr);
        netdev_set_ip_info(NETIF_IDX_AP, &ip_info);
        netdev_set_active(NETIF_IDX_STA); /* APSTA: STA stays the route default */

        /* STA primary: powersave is forced to NONE by wifi_apsta_start */
        if (WIFI_ERR_NONE != wifi_apsta_start(sta_mac_addr, ps_mode)) {
            LOG(LOG_LVL_ERROR, "[%s]wifi apsta start failed!!!\r\n", __func__);
            return -1;
        }

        apsta_softap_cfg_load_from_kv(1);

        /* Power-on SoftAP: start it HERE. The old deferred design (the     */
        /* supervisor fallback window: 15 s idle / 45 s hard) made the AP   */
        /* wait ~40 s at power-on whenever the STA join was busy failing -  */
        /* that restriction is removed. The first join WID still carries    */
        /* the MAC reset that tears this BSS down (HW behavior); the        */
        /* supervisor's existing heal paths (CONNECTED-without-AP restart,  */
        /* TSF1 engine watchdog, post-settle restart) bring it back once    */
        /* the join settles.                                                */
        apsta_start_softap_now();

        /* STA credentials from KV (written by AT+CWJAP). No credentials   */
        /* -> no join; the SoftAP is already up either way.                 */
        if (apsta_sta_cred_load_from_kv())
        {
#if (APSTA_AP_FIRST == 0)
            LOG(LOG_LVL_INFO, "APSTA: kv sta cfg found, connecting to \"%s\"\r\n",
                connect.ssid);
            wifi_sta_connect_v2(&connect, &scan_cfg, 30);
#endif
        }
        else
        {
            LOG(LOG_LVL_INFO, "APSTA: no kv sta cfg, SoftAP will start via fallback\r\n");
        }
    }
    return 0;
}

static void wifi_connect_status_dump(void)
{
    wifi_sta_connect_failed_reason_t reason = WIFI_STA_CONN_SUCCESSFUL;
    wifi_sta_conn_fail_detail_t detail = {0};
    wifi_get_sta_conn_fail_reason(&reason);
    wifi_get_sta_conn_fail_detail(&detail);

    LOG(LOG_LVL_INFO, "[user] reason: %d \r\n", reason);
    LOG(LOG_LVL_INFO, "[802.11] reason: %d; status: %d; private: 0x%02x%02x\r\n",
        detail.reason_code,
        detail.status_code,
        detail.private_err_code[1],
        detail.private_err_code[0]);
}

/* Debug hold: seconds the STA uplink stays up (pre-SoftAP CE state) after  */
/* it gets an IP, before the SoftAP starts. Set 0 (production) to start   */
/* the SoftAP as soon as the STA is up; raise it to re-run the 2026-09 CE */
/* A/B bench. Only consulted by the APSTA_AP_FIRST bench branch.          */
#define APSTA_AP_START_HOLD_S 0

static void usr_app_task_entry(void *params)
{
    LN_UNUSED(params);

    LOG(LOG_LVL_INFO, "APSTA: usr_app task enter\r\n");
    wifi_manager_init();

    /* Power-on mode dispatch: the single bring-up entry shared with       */
    /* AT+CWMODE, so the bench and the product follow the same code path.  */
    /* KV miss (first boot ever) -> WIFI_MODE_DEFAULT (station, idle).     */
    {
        wifi_mode_t boot_mode = WIFI_MODE_DEFAULT;
        if (0 != sysparam_poweron_wifi_mode_get(&boot_mode)) {
            boot_mode = WIFI_MODE_DEFAULT;
        }
        LOG(LOG_LVL_INFO, "BOOT: poweron wifi mode=%d\r\n", (int)boot_mode);
        usr_app_wifi_mode_bringup(boot_mode);
    }

#if APSTA_AP_FIRST
    /* AP-first bench: the SoftAP comes up ALONE on the configured channel */
    /* (ch1, co-channel with the upstream). Wait out the FW bring-up scan  */
    /* sweep first (enable_operation auto-initiates one) so it does not    */
    /* channel-hop across the AP BSS start.                                */
    {
        uint32_t settle_s = 0;
        wifi_sta_status_t sta_status = WIFI_STA_STATUS_DISCONNECTED;
        do {
            OS_MsDelay(1000);
            settle_s++;
        } while ((settle_s < 30) &&
                 (WIFI_ERR_NONE == wifi_get_sta_status(&sta_status)) &&
                 ((WIFI_STA_STATUS_SCANING    == sta_status) ||
                  (WIFI_STA_STATUS_CONNECTING == sta_status)));
        if ((WIFI_STA_STATUS_SCANING    == sta_status) ||
            (WIFI_STA_STATUS_CONNECTING == sta_status))
        {
            /* A full sweep can outlast the window; starting the SoftAP into */
            /* it means the channel hops rip the fresh BSS out. The engine-  */
            /* alive watchdog below will retry, but say why it went wrong.   */
            LOG(LOG_LVL_WARN, "APSTA: AP-first - radio STILL busy (sta=%d, %d s), "
                "SoftAP start may collide with the scan\r\n", sta_status, settle_s);
        }
        LOG(LOG_LVL_INFO, "APSTA: AP-first - radio idle (sta=%d, %d s), starting SoftAP\r\n",
            sta_status, settle_s);
    }
    apsta_start_softap_now();

    /* AP-only verification window: no STA activity runs here. Check the   */
    /* beacon on air, associate the phone, ping 192.168.4.1.               */
    {
        uint32_t hold_s = APSTA_STA_START_HOLD_S;
        while (hold_s > 0)
        {
            if ((hold_s % 10) == 0)
            {
                wifi_sta_status_t sta_status = WIFI_STA_STATUS_DISCONNECTED;
                wifi_get_sta_status(&sta_status);
                LOG(LOG_LVL_INFO, "APSTA: AP-only window, %d s left (sta=%d, "
                    "ap_engine=%d) - check beacon/assoc/ping 192.168.4.1\r\n",
                    hold_s, sta_status, machw_apsta_ap_engine_alive());
                machw_apsta_dump_shared_regs();
            }
            OS_MsDelay(1000);
            hold_s--;
        }
    }

    LOG(LOG_LVL_INFO, "APSTA: AP-only window over, connecting STA\r\n");
    wifi_sta_connect_v2(&connect, &scan_cfg, 30);

    /* The join WID carries a full MAC reset that tears the running AP BSS */
    /* down (same note as the retry loop below): let the first join settle,*/
    /* then re-arm and restart the SoftAP - now following the STA channel. */
    /* The one restart right after the join is EXPECTED, not a bug; the    */
    /* steady state after it is the coexistence verification target.       */
    {
        uint32_t settle_s = 0;
        wifi_sta_status_t sta_status = WIFI_STA_STATUS_DISCONNECTED;

        /* wifi_sta_connect_v2() returns immediately (the scan WID is        */
        /* queued): on the first second the status is still DISCONNECTED, so */
        /* a plain "wait until not busy" exits at once and the SoftAP restart*/
        /* lands inside the join reset - the exact dead-AP shape of the      */
        /* 2026-09-02 run. Wait for the busy phase FIRST, then for its end.  */
        do {
            OS_MsDelay(1000);
            settle_s++;
        } while ((settle_s < 10) &&
                 (WIFI_ERR_NONE == wifi_get_sta_status(&sta_status)) &&
                 (WIFI_STA_STATUS_SCANING    != sta_status) &&
                 (WIFI_STA_STATUS_CONNECTING != sta_status));

        do {
            OS_MsDelay(1000);
            settle_s++;
        } while ((settle_s < 40) &&
                 (WIFI_ERR_NONE == wifi_get_sta_status(&sta_status)) &&
                 ((WIFI_STA_STATUS_CONNECTING == sta_status) ||
                  (WIFI_STA_STATUS_SCANING    == sta_status)));

        LOG(LOG_LVL_INFO, "APSTA: first join settled (status=%d, %d s), restart SoftAP\r\n",
            sta_status, settle_s);
        g_apsta_ap_started = 0;
        wifi_apsta_softap_rearm();
        apsta_start_softap_now();
    }
#else
    /* STA-first (production order): the supervisor loop below owns the    */
    /* deferred SoftAP start (channel-follow on CONNECTED / 15 s idle /    */
    /* 45 s hard fallback), the STA retry and every reload path - nothing */
    /* runs here any more.                                                 */
#endif /* APSTA_AP_FIRST */

    LOG(LOG_LVL_INFO, "[user] wifi running, supervisor enter\r\n");

    /* Mode supervisor: 5 s poll that (in AP+STA mode) drives the deferred  */
    /* SoftAP start, keeps the STA retrying and heals every known tear-down */
    /* path. NOTE: the join WID packet triggers a full MAC reset            */
    /* (WID_JOIN_REQ/WID_11I_PSK carry reset flags), which tears a running  */
    /* AP BSS down - so after each attempt settles, the SoftAP is rearmed   */
    /* and restarted (following the STA channel when associated).           */
    {
        uint32_t busy_ticks = 0;
        uint32_t sta_wait_s = 0; /* fallback window accumulator, mode 3 only */

        while(1)
        {
            wifi_sta_status_t sta_status = WIFI_STA_STATUS_DISCONNECTED;
            wifi_mode_t cur_mode;

            OS_MsDelay(5000);

            /* Re-read the mode EVERY tick (a pure RAM read of the cfg     */
            /* ctrl, no WID): AT+CWMODE may switch it at runtime, and      */
            /* driving a stale mode (bench reconnects after CWMODE=1, say) */
            /* would fight the AT layer for the FW.                        */
            cur_mode = wifi_current_mode_get();

            if (cur_mode != WIFI_MODE_AP_STATION)
            {
                /* Pure STA / pure AP: the AT layer owns the lifecycle.    */
                /* Keep only the status line alive for log readability.    */
                if (WIFI_MODE_STATION == cur_mode)
                {
                    if (WIFI_ERR_NONE == wifi_get_sta_status(&sta_status)) {
                        LOG(LOG_LVL_INFO, "MODE1: sta_status=%d\r\n", sta_status);
                    }
                }
                continue;
            }

            /* Full APSTA reload: requested by AT+CWSAP (config change     */
            /* with the SoftAP up) or by the channel-conflict check below. */
            /* The stop/join WIDs tear the AP BSS anyway - only a clean    */
            /* stop+bringup leaves both roles consistent with the new KV.  */
            if (g_apsta_need_restart)
            {
                LOG(LOG_LVL_WARN, "APSTA: full reload (need_restart)\r\n");
                wifi_stop();
                netdev_set_state(NETIF_IDX_STA, NETDEV_DOWN);
                netdev_set_state(NETIF_IDX_AP, NETDEV_DOWN);
                usr_app_wifi_mode_bringup(WIFI_MODE_AP_STATION);
                busy_ticks = 0;
                sta_wait_s = 0;
                continue;
            }

            if (WIFI_ERR_NONE != wifi_get_sta_status(&sta_status)) {
                continue;
            }
            LOG(LOG_LVL_INFO, "APSTA: sta_status=%d\r\n", sta_status);
#ifdef APSTA_BENCH_REGS_DUMP
            /* Bench-only shared-register snapshot (FILTER/TSF/CE/counters). */
            /* Define APSTA_BENCH_REGS_DUMP to bring back the 5 s dump.      */
            machw_apsta_dump_shared_regs();
#endif

            if (WIFI_STA_STATUS_CONNECTED == sta_status) {
                busy_ticks = 0;
                sta_wait_s = 0;
                /* The MAC can reconnect on its own (link-loss restart_mac  */
                /* + rejoin timer) without a usr_app connect cycle; in that */
                /* case the retry block below never runs, so the SoftAP     */
                /* torn down by restart_mac() must be re-armed here.        */
                if (g_apsta_ap_started == 0) {
                    LOG(LOG_LVL_WARN, "APSTA: STA back w/o SoftAP, restart it\r\n");
                    wifi_apsta_softap_rearm();
                    apsta_start_softap_now();
                    continue;
                }

                if (!machw_apsta_ap_engine_alive())
                {
                    /* g_apsta_ap_started only says a start was ISSUED. If */
                    /* the BSS was torn down afterwards (join/reset race),  */
                    /* TSF1 (bit3) drops out of TSF_CON and no code path    */
                    /* restarts it - the 2026-09-02 AP-first run sat in     */
                    /* exactly that dead state (TSF_CON=0x1, phone unable   */
                    /* to associate) forever. Watch the hardware witness.   */
                    LOG(LOG_LVL_WARN, "APSTA: SoftAP flagged up but TSF1 off - "
                        "BSS was torn down, restarting SoftAP\r\n");
                    g_apsta_ap_started = 0;
                    wifi_apsta_softap_rearm();
                    apsta_start_softap_now();
                    continue;
                }

                /* Channel-conflict self-heal: a fallback SoftAP started    */
                /* before the STA associated can sit on a different        */
                /* channel than the STA (kv ch6 vs sta ch1, say).          */
                /* fw_get_channel() only reports a meaningful STA channel */
                /* while CONNECTED - apsta_start_softap_now() already      */
                /* follows it at start time; this catches everything      */
                /* that moves after that.                                  */
                {
                    uint8_t ch = 0;
                    if ((WIFI_ERR_NONE == wifi_get_channel(&ch)) &&
                        (ch != 0) && (ch != ap_cfg.ext_cfg.channel))
                    {
                        LOG(LOG_LVL_WARN, "APSTA: channel split - sta ch=%d, ap ch=%d, "
                            "full reload to follow\r\n", ch, ap_cfg.ext_cfg.channel);
                        g_apsta_need_restart = 1;
                    }
                }
                continue;
            }

            /* Not connected. Run the fallback SoftAP window while the AP   */
            /* is still down: 15 s once the STA goes idle, 45 s at the      */
            /* latest while it keeps scanning/joining (the join WIDs       */
            /* trigger an internal MAC reset + rescan, ~30 s total), so the */
            /* fallback SoftAP does not steal the radio mid-join.           */
            if (g_apsta_ap_started == 0)
            {
                uint8_t sta_busy = (WIFI_STA_STATUS_CONNECTING == sta_status) ||
                                   (WIFI_STA_STATUS_SCANING    == sta_status);

                /* Safety net only: the SoftAP now starts in bring-up, so  */
                /* this window can only fire if that start never happened. */
                sta_wait_s += 5;
                if ((sta_wait_s >= 45) || ((sta_wait_s >= 15) && (0 == sta_busy)))
                {
                    LOG(LOG_LVL_WARN, "APSTA: STA %s, fallback SoftAP start\r\n",
                        (sta_wait_s >= 45) ? "still not connected" : "idle");
                    apsta_start_softap_now();
                }
            }

            /* Retry the uplink only with KV credentials - mode 3 without  */
            /* a stored sta cfg must never issue an empty-ssid join.       */
            if (0 == g_apsta_sta_cred_ok) {
                continue;
            }

            if ((WIFI_STA_STATUS_CONNECTING == sta_status) ||
                (WIFI_STA_STATUS_SCANING    == sta_status))
            {
                busy_ticks++;
                if (busy_ticks < 12) { /* ~60 s for scan+reset+rescan+join */
                    continue;
                }
                LOG(LOG_LVL_WARN, "APSTA: STA busy too long (status=%d), force retry\r\n",
                    sta_status);
            }
            busy_ticks = 0;

            LOG(LOG_LVL_INFO, "APSTA: STA not connected (status=%d), connect\r\n",
                sta_status);
            {
                int rc  = 0;
                int drc = 0;

                /* Clear any stale session on BOTH sides before retrying.   */
                /* If the board was power-cycled (or crashed) without        */
                /* sending a deauth, the upstream AP can keep the old auth  */
                /* state and silently ignore new auth requests - observed   */
                /* as an endless auth-timeout -> rescan loop. An explicit   */
                /* disconnect emits the deauth and resets the FW join      */
                /* state, so the next connect starts from a clean slate.   */
                drc = wifi_sta_disconnect();
                rc  = wifi_sta_connect_v2(&connect, &scan_cfg, 30);
                LOG(LOG_LVL_INFO, "APSTA: connect issued rc=%d (disc=%d)\r\n",
                    rc, drc);
            }

            /* Wait for this attempt to settle (the internal reset + rescan */
            /* takes ~30 s), then restore the SoftAP role. Two-phase wait:  */
            /* the connect WID is queued asynchronously, so the status is   */
            /* still idle on the first second - rearming into that window   */
            /* feeds the SoftAP start straight into the join MAC reset.     */
            {
                uint32_t settle_s = 0;
                do {
                    OS_MsDelay(1000);
                    settle_s++;
                } while ((settle_s < 10) &&
                         (WIFI_ERR_NONE == wifi_get_sta_status(&sta_status)) &&
                         (WIFI_STA_STATUS_SCANING    != sta_status) &&
                         (WIFI_STA_STATUS_CONNECTING != sta_status));

                do {
                    OS_MsDelay(1000);
                    settle_s++;
                } while ((settle_s < 40) &&
                         (WIFI_ERR_NONE == wifi_get_sta_status(&sta_status)) &&
                         ((WIFI_STA_STATUS_CONNECTING == sta_status) ||
                          (WIFI_STA_STATUS_SCANING    == sta_status)));

                LOG(LOG_LVL_INFO, "APSTA: attempt settled (status=%d, %d s), restart SoftAP\r\n",
                    sta_status, settle_s);
                g_apsta_ap_started = 0;
                wifi_apsta_softap_rearm();
                apsta_start_softap_now();
            }
        }
    }
}

static void temp_cal_app_task_entry(void *params)
{
    LN_UNUSED(params);
    uint8_t cnt = 0;
    int8_t cap_comp = 0;
    uint16_t adc_val = 0;
    int16_t curr_adc = 0;

    if (NVDS_ERR_OK == ln_nvds_get_xtal_comp_val((uint8_t *)&cap_comp)) {
        if ((uint8_t)cap_comp == 0xFF) {
            cap_comp = 0;
        }
    }

    drv_adc_init();

    wifi_temp_cal_init(drv_adc_read(ADC_CH0), cap_comp);

    while (1)
    {
        OS_MsDelay(1000);

        adc_val = drv_adc_read(ADC_CH0);
        wifi_do_temp_cal_period(adc_val);

        curr_adc = (adc_val & 0xFFF);

        cnt++;
        if ((cnt % 60) == 0) {
            LOG(LOG_LVL_INFO, "adc raw: %4d, temp_IC: %4d\r\n",
                    curr_adc, (int16_t)(25 + (curr_adc - 770) / 2.54f));
            LOG(LOG_LVL_INFO, "Total:%d; Free:%ld;\r\n", 
                    OS_HeapSizeGet(), OS_GetFreeHeapSize());
        }
    }
}

void creat_usr_app_task(void)
{
    {
        ln_pm_sleep_mode_set(PM_DEFAULT_SLEEP_MODE);

        /**
         * CLK_G_EFUSE: For wifi temp calibration
         * CLK_G_BLE  CLK_G_I2S  CLK_G_WS2811  CLK_G_DBGH  CLK_G_SDIO  CLK_G_EFUSE  CLK_G_AES
        */
        ln_pm_always_clk_disable_select(CLK_G_I2S | CLK_G_WS2811 | CLK_G_SDIO | CLK_G_AES);

        /**
         * ADC0: For wifi temp calibration
         * TIM3: For wifi pvtcmd evm test
         * CLK_G_ADC  CLK_G_GPIOA  CLK_G_GPIOB  CLK_G_SPI0  CLK_G_SPI1  CLK_G_I2C0  CLK_G_UART1  CLK_G_UART2
         * CLK_G_WDT  CLK_G_TIM_REG  CLK_G_TIM1  CLK_G_TIM2  CLK_G_TIM3  CLK_G_TIM4  CLK_G_MAC  CLK_G_DMA
         * CLK_G_RF  CLK_G_ADV_TIMER  CLK_G_TRNG
        */
        ln_pm_lightsleep_clk_disable_select(CLK_G_GPIOA | CLK_G_GPIOB | CLK_G_SPI0 | CLK_G_SPI1 | CLK_G_I2C0 |
                                            CLK_G_UART1 | CLK_G_UART2 | CLK_G_WDT | CLK_G_TIM1 | CLK_G_TIM2 | CLK_G_MAC | CLK_G_DMA | CLK_G_RF | CLK_G_ADV_TIMER| CLK_G_TRNG);
    }

    if(OS_OK != OS_ThreadCreate(&g_usr_app_thread, "UsrAPP", usr_app_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, USR_APP_TASK_STACK_SIZE)) {
        LN_ASSERT(1);
    }

#if  WIFI_TEMP_CALIBRATE
    if(OS_OK != OS_ThreadCreate(&g_temp_cal_thread, "TempAPP", temp_cal_app_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, TEMP_APP_TASK_STACK_SIZE)) {
        LN_ASSERT(1);
    }
#endif

    /* print sdk version */
    {
        LOG(LOG_LVL_INFO, "LN882H SDK Ver: %s [build time:%s][0x%08x]\r\n",
                LN882H_SDK_VERSION_STRING, LN882H_SDK_BUILD_DATE_TIME, LN882H_SDK_VERSION);
    }
}

#ifndef __APP_WIFI_H__
#define __APP_WIFI_H__

#include "app_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*app_wifi_state_cb_t)(app_net_state_t state, void *arg);

int app_wifi_init(void);
int app_wifi_start_apsta(void);
int app_wifi_start_softap(void);
/* Deauth associated stations, BSS keeps running (D2 kick on success). */
void app_wifi_softap_kick_stations(void);
/* LIGHT BSS restart for APSTA (rearm + start, NO deauth/netif cycle):
 * the post-join restore path - the heavy reload tears this lib's
 * cross-wired router station entry and kills the uplink. */
int  app_wifi_softap_rearm_bss(void);

int app_wifi_stop_softap(void);
int app_wifi_reg_state_cb(app_wifi_state_cb_t cb, void *arg);

/* True only when the AP netif is UP and the DHCP server task is running,
 * i.e. a phone can actually get 192.168.4.x and reach 192.168.4.1. */
uint8_t app_wifi_softap_is_ready(void);
/* True when the APSTA stack is already running (portal pacing input). */
uint8_t app_wifi_apsta_is_started(void);
/* True once any join WID has been issued since the last FW reset - gates
 * the portal-start quiesce (a disconnect into a never-armed STA has a
 * history of wedging the SoftAP TX path, 13.10). */
uint8_t app_wifi_join_ever_issued(void);
/* True while the portal BSS runs in pure AP mode (no-cred boot). */
uint8_t app_wifi_in_pure_ap(void);
/* True when any AP plane is up (APSTA SoftAP or pure AP). */
uint8_t app_wifi_ap_plane_active(void);
/* Hardware witness (TSF1/TBTT1) for the SoftAP beacon engine, exported by
 * ln882h_wifi.lib. 0 means a STA join / MAC reset tore the AP BSS down. */
uint8_t app_wifi_softap_engine_alive(void);
/* Channel-split witness: 1 when the SoftAP is up on a different channel
 * than the CONNECTED STA (reload should re-home the BSS). */
uint8_t app_wifi_channel_split(void);
/* Clear a failed STA join before serving the portal, so the FW does not
 * keep retrying in the background and resetting the MAC / AP BSS. */
void app_wifi_quiesce_sta(void);
/* fw61: portal-open request from the AT/proto task. on=1 raises the preempt
 * flag and aborts any in-flight app_wifi_connect() (the boot auto-join that
 * otherwise queues the webcfg REQ behind itself for up to 15+ s); on=0
 * clears it so the portal's own POST join runs unmolested. */
void app_wifi_portal_preempt(int on);
/* Pure AP portal bring-up (no STA role): the bench-validated SoftAP path,
 * used while the APSTA data-TX issue is being isolated. */
int  app_wifi_start_ap_only(void);

/* True while a STA join attempt (or its FW scan/connect phase) is driving
 * the radio. SoftAP health-check / reload callers must keep out of the FW
 * for that period: the join's MAC reset tears the BSS down by design and
 * the re-arm belongs to the join's own settle path (reference supervisor). */
uint8_t app_wifi_join_in_progress(void);

/* A5: STA scan via wifi_sta_scan() + wifi_manager AP list */
int app_wifi_scan(app_ap_item_t *out, uint8_t max_items, uint8_t *out_cnt,
                  uint32_t timeout_ms);

/* fw81: last app_wifi_scan() results without touching the radio - the
 * portal serves this while a client is associated (a live sweep would gap
 * the SoftAP beacons right under the client). APP_ERR_STATE if never run. */
int app_wifi_scan_cached(app_ap_item_t *out, uint8_t max_items,
                         uint8_t *out_cnt);

/* synchronous, caller may block (WebSvr task) */
int app_wifi_connect(const char *ssid, const char *pwd,
                     uint32_t timeout_ms, app_wifi_result_t *result);

app_net_state_t app_wifi_get_state(void);
int  app_wifi_get_ip   (char *buf, size_t len);
int  app_wifi_get_rssi (int8_t *rssi);
int  app_wifi_is_online(uint8_t *yes);
int  app_wifi_reconnect_start(void);
/* Ask the background reconnect loop to exit (portal owns the radio). */
void app_wifi_reconnect_stop(void);
int  app_wifi_get_sta_num(uint8_t *num);

/* SDK AT compatibility bridge (AT+CWMODE / AT+CWSAP) */
void app_wifi_reset_runtime_state(void);
int  app_wifi_ap_reload(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_WIFI_H__ */

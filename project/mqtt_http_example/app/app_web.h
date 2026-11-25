#ifndef __APP_WEB_H__
#define __APP_WEB_H__

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* D1=A: the ONLY public surface of the HTTP layer. Everything else is
 * static inside app_web.c, so switching to lwIP httpd (plan B) touches
 * this translation unit only. */
int     app_web_init(uint16_t port);
int     app_web_start(void);
int     app_web_stop(void);
uint8_t app_web_is_running(void);

/* fw96: async provisioning verdict, written by the CORE task when the
 * portal-triggered join finishes (the join no longer runs inside the web
 * task - a 30 s blocking POST starved the phone's captive probes and the
 * portal window closed). The phone polls GET /result; codes: 0 = success,
 * >0 = app_wifi_result_t failure code, -1 = join still running. */
void    app_web_join_verdict_set(int8_t verdict);
int8_t  app_web_wait_seen(void);   /* fw116: first /result poll ack */

#ifdef __cplusplus
}
#endif

#endif /* __APP_WEB_H__ */

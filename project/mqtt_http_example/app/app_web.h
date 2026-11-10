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

#ifdef __cplusplus
}
#endif

#endif /* __APP_WEB_H__ */

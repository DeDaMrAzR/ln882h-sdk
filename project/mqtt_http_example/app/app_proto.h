#ifndef __APP_PROTO_H__
#define __APP_PROTO_H__

#include <stdint.h>
#include "app_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * MCU serial protocol (proj_ref/串口协议.xlsx), 12-byte binary frames on
 * UART1 (CFG_UART_BAUDRATE_CONSOLE):
 *
 *   F5 F1 | ID | CMD | d0 d1 d2 d3 d4 d5 | CK | FB
 *   CK = (sum of the first 10 bytes) & 0xFF
 *
 * MCU -> WIFI (queries):
 *   0x00 query status      -> 0x80
 *   0x01 re-provision      -> portal starts; 0x80/02 pushed on success
 *   0x02 query time        -> 0x81
 *   0x03 query today       -> 0x82 (current) + 0x83 (today hi/lo)
 *   0x04 query tomorrow    -> 0x84 (tomorrow) + 0x85 (day after)
 *
 * WIFI -> MCU (reports, also pushed on events):
 *   0x80 status        d0: 00 not connected / 01 connected / 02 provisioning ok
 *   0x81 date-time     d0..d5: YY MM DD HH MM SS (local time)
 *   0x82 current wx    d0: code(0-15) d1: temp sign(0/1) d2: temp int
 *                      d3: temp decimal d4: humidity  d5: 0
 *   0x83 today wx      d0: code d1: hi sign d2: hi int d3: lo sign d4: lo int d5: 0
 *   0x84 tomorrow wx   same shape as 0x83
 *   0x85 day-after wx  same shape as 0x83
 *
 * Push policy (assumption, flagged in the interface doc): 0x80 on every
 * net-state change and on provisioning success; 0x81 on SNTP sync;
 * 0x82..0x85 after every weather refresh.
 */

int app_proto_init(void);

/* Report builders (send one frame each). */
int app_proto_send_status(uint8_t st);        /* 0 / 1 / 2 */
int app_proto_send_time(void);                /* 0x81, from app_time local */
int app_proto_send_current(const app_weather_t *w);        /* 0x82 */
int app_proto_send_day(uint8_t cmd, const app_wx_day_t *d); /* 0x83..0x85 */

/* Convenience: map app_net_state_t to 0/1 and send. */
int app_proto_send_net_status(app_net_state_t st);

#ifdef __cplusplus
}
#endif

#endif /* __APP_PROTO_H__ */

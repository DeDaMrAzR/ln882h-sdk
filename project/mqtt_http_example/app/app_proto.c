#include <string.h>
#include <stdio.h>
#include <time.h>

#include "app_proto.h"
#include "app_core.h"
#include "app_time.h"
#include "app_weather.h"
#include "app_wifi.h"
#include "proj_config.h"
#include "osal/osal.h"
#include "utils/debug/log.h"
#include "serial/serial.h"

#define PROTO_HDR0            (0xF5)
#define PROTO_HDR1            (0xF1)
#define PROTO_END             (0xFB)
#define PROTO_FRAME_LEN       (12)
#define PROTO_ID              (0x00)   /* product ID, fixed for now */

#define PROTO_RX_TASK_STACK   (2 * 1024)

/* MCU -> WIFI command codes (query bytes) */
#define PROTO_CMD_Q_STATUS    (0x00)
#define PROTO_CMD_Q_REPROV    (0x01)
#define PROTO_CMD_Q_TIME      (0x02)
#define PROTO_CMD_Q_TODAY     (0x03)
#define PROTO_CMD_Q_TOMORROW  (0x04)

/* WIFI -> MCU report codes */
#define PROTO_CMD_R_STATUS    (0x80)
#define PROTO_CMD_R_TIME      (0x81)
#define PROTO_CMD_R_CURRENT   (0x82)
#define PROTO_CMD_R_TODAY     (0x83)
#define PROTO_CMD_R_TOMORROW  (0x84)
#define PROTO_CMD_R_DAYAFTER  (0x85)

typedef struct {
    Serial_t      serial;
    OS_Semaphore_t rx_sem;
    OS_Thread_t   rx_thread;
    uint8_t       started;
} app_proto_ctx_t;

static app_proto_ctx_t g_proto;

/* ------------------------------ TX ------------------------------------- */

static void proto_send(uint8_t cmd, const uint8_t d[6])
{
    uint8_t f[PROTO_FRAME_LEN];
    uint8_t sum = 0;
    int i;

    f[0] = PROTO_HDR0;
    f[1] = PROTO_HDR1;
    f[2] = PROTO_ID;
    f[3] = cmd;
    for (i = 0; i < 6; i++) {
        f[4 + i] = d ? d[i] : 0x00;
    }
    for (i = 0; i < 10; i++) {
        sum = (uint8_t)(sum + f[i]);
    }
    f[10] = sum;
    f[11] = PROTO_END;

    (void)serial_write(&g_proto.serial, f, sizeof(f));
    LOG(LOG_LVL_INFO, "[PROTO] tx %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X\r\n",
        f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8], f[9], f[10], f[11]);
}

/* sign+integer(+decimal) packing: sign byte 00=positive 01=negative, the
 * value bytes carry the magnitude (per the protocol sheet). */
static uint8_t proto_sign(int v)
{
    return (v < 0) ? 1 : 0;
}

static uint8_t proto_abs_u8(int v)
{
    int a = (v < 0) ? -v : v;
    return (uint8_t)((a > 99) ? 99 : a);
}

int app_proto_send_status(uint8_t st)
{
    uint8_t d[6] = {0};
    d[0] = (st > 2) ? 2 : st;
    proto_send(PROTO_CMD_R_STATUS, d);
    return APP_ERR_NONE;
}

int app_proto_send_net_status(app_net_state_t st)
{
    uint8_t v = 0;
    switch (st) {
        case APP_NET_CONNECTED:
        case APP_NET_READY:
            v = 1;   /* connected to the router */
            break;
        default:
            v = 0;   /* not connected (incl. web config / connecting) */
            break;
    }
    return app_proto_send_status(v);
}

int app_proto_send_time(void)
{
    struct tm tm;
    uint8_t d[6];

    if (APP_ERR_NONE != app_time_get_local_tm(&tm)) {
        return APP_ERR_STATE;
    }
    d[0] = (uint8_t)(tm.tm_year % 100);   /* yy */
    d[1] = (uint8_t)(tm.tm_mon + 1);      /* mm 01-12 */
    d[2] = (uint8_t)(tm.tm_mday);         /* dd 01-31 */
    d[3] = (uint8_t)(tm.tm_hour);         /* hh 00-23 */
    d[4] = (uint8_t)(tm.tm_min);          /* mm 00-59 */
    d[5] = (uint8_t)(tm.tm_sec);          /* ss 00-59 */
    proto_send(PROTO_CMD_R_TIME, d);
    return APP_ERR_NONE;
}

int app_proto_send_current(const app_weather_t *w)
{
    uint8_t d[6] = {0};

    if (!w || !w->valid) {
        d[0] = (uint8_t)APP_WX_UNKNOWN;   /* 0: unknown, rest zero */
        proto_send(PROTO_CMD_R_CURRENT, d);
        return APP_ERR_NONE;
    }
    d[0] = (uint8_t)app_weather_wmo_enum((int)w->weather_code);
    d[1] = proto_sign(w->temperature);
    d[2] = proto_abs_u8(w->temperature);
    {
        int dec = (w->temperature < 0 ? -w->temperature : w->temperature) % 10;
        d[3] = (uint8_t)dec;              /* decimal 00-09 */
    }
    d[4] = (w->humidity > 99) ? 99 : w->humidity;
    proto_send(PROTO_CMD_R_CURRENT, d);
    return APP_ERR_NONE;
}

int app_proto_send_day(uint8_t cmd, const app_wx_day_t *day)
{
    uint8_t d[6] = {0};

    if (cmd < PROTO_CMD_R_TODAY || cmd > PROTO_CMD_R_DAYAFTER) {
        return APP_ERR_PARAM;
    }
    if (day && day->valid) {
        int hi = day->t_max / 10;         /* wire format: integer part */
        int lo = day->t_min / 10;
        d[0] = day->code;
        d[1] = proto_sign(hi);
        d[2] = proto_abs_u8(hi);
        d[3] = proto_sign(lo);
        d[4] = proto_abs_u8(lo);
    } else {
        d[0] = (uint8_t)APP_WX_UNKNOWN;
    }
    proto_send(cmd, d);
    return APP_ERR_NONE;
}

/* ------------------------------ RX ------------------------------------- */

static void proto_handle_frame(const uint8_t f[PROTO_FRAME_LEN])
{
    app_weather_t w;
    app_wx_day_t days[3];

    switch (f[3]) {
        case PROTO_CMD_Q_STATUS:
            (void)app_proto_send_net_status(app_core_get_state());
            break;

        case PROTO_CMD_Q_REPROV:
            /* same path as AT+WEBSERVER=1 (fw45: APSTA SoftAP portal) */
            {
                app_msg_t msg;
                /* fw61: preempt an in-flight boot auto-join so the portal
                 * REQ is not queued behind its 15 s verdict. */
                app_wifi_portal_preempt(1);
                memset(&msg, 0, sizeof(msg));
                msg.id   = APP_EVT_AT_WEBCFG_REQ;
                msg.u.u8 = 1;
                (void)app_core_post(&msg);
            }
            break;

        case PROTO_CMD_Q_TIME:
            (void)app_proto_send_time();
            break;

        case PROTO_CMD_Q_TODAY:
            (void)app_weather_get(&w);
            (void)app_proto_send_current(&w);
            (void)app_weather_get_days(days);
            (void)app_proto_send_day(PROTO_CMD_R_TODAY, &days[0]);
            break;

        case PROTO_CMD_Q_TOMORROW:
            (void)app_weather_get_days(days);
            (void)app_proto_send_day(PROTO_CMD_R_TOMORROW, &days[1]);
            (void)app_proto_send_day(PROTO_CMD_R_DAYAFTER, &days[2]);
            break;

        default:
            LOG(LOG_LVL_WARN, "[PROTO] unknown cmd %02X\r\n", f[3]);
            break;
    }
}

/* Frame assembler: hunt F5 F1, collect 12 bytes, verify checksum + end.
 * A bad frame resyncs byte-wise (the F5 F1 pair is not escaped, so a
 * slipped byte only costs re-hunting). */
static void proto_feed(uint8_t ch)
{
    static uint8_t buf[PROTO_FRAME_LEN];
    static uint8_t len = 0;
    uint8_t sum = 0;
    int i;

    if (len == 0) {
        if (ch == PROTO_HDR0) {
            buf[len++] = ch;
        }
        return;
    }
    if (len == 1) {
        if (ch == PROTO_HDR1) {
            buf[len++] = ch;
        } else {
            len = (ch == PROTO_HDR0) ? 1 : 0;
            if (len == 1) {
                buf[0] = PROTO_HDR0;
            }
        }
        return;
    }

    buf[len++] = ch;
    if (len < PROTO_FRAME_LEN) {
        return;
    }
    len = 0;

    for (i = 0; i < 10; i++) {
        sum = (uint8_t)(sum + buf[i]);
    }
    if (buf[10] != sum || buf[11] != PROTO_END) {
        LOG(LOG_LVL_WARN, "[PROTO] bad frame (ck %02X/%02X end %02X)\r\n",
            buf[10], sum, buf[11]);
        return;
    }
    /* fw49: a VALID frame used to be handled silently - the MCU-side hex
     * command looked "dead" in the log. Log every good frame's id+cmd so
     * bench logs show the frame reached the parser. */
    LOG(LOG_LVL_INFO, "[PROTO] rx id=%02X cmd=%02X\r\n", buf[2], buf[3]);
    proto_handle_frame(buf);
}

static void proto_rx_cb(void)
{
    OS_SemaphoreRelease(&g_proto.rx_sem);
}

static void proto_rx_task(void *arg)
{
    Serial_t *port = (Serial_t *)arg;
    uint8_t ch;

    while (1) {
        if (OS_OK != OS_SemaphoreWait(&g_proto.rx_sem, OS_WAIT_FOREVER)) {
            continue;
        }
        while (serial_read(port, &ch, 1) > 0) {
            proto_feed(ch);
        }
    }
}

int app_proto_init(void)
{
    if (g_proto.started) {
        return APP_ERR_NONE;
    }
    memset(&g_proto, 0, sizeof(g_proto));

    OS_SemaphoreCreate(&g_proto.rx_sem, 0, 64);
    serial_init(&g_proto.serial, SER_PORT_UART1, CFG_UART_BAUDRATE_CONSOLE,
                proto_rx_cb);
    if (OS_OK != OS_ThreadCreate(&g_proto.rx_thread, "ProtoRx", proto_rx_task,
                                 &g_proto.serial, OS_PRIORITY_BELOW_NORMAL,
                                 PROTO_RX_TASK_STACK)) {
        LOG(LOG_LVL_ERROR, "[PROTO] rx task create failed\r\n");
        return APP_ERR_NO_MEM;
    }
    g_proto.started = 1;
    LOG(LOG_LVL_INFO, "[PROTO] uart1 %u 8N1, 12-byte frames\r\n",
        (unsigned)CFG_UART_BAUDRATE_CONSOLE);
    return APP_ERR_NONE;
}

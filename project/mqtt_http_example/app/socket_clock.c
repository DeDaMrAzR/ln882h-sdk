/**
 * @file socket_clock.c
 * @brief NTP over UDP 自包含墙钟客户端 + 本地时间换算。
 *
 * 不依赖 lwipopts 的 SNTP 宏钩子，直接用 UDP 查询 NTP 服务器，避免侵入式配置。
 * 后台任务：等 IP→首次同步→每小时重同步。本地时间=UTC+时区。
 */

#include "socket_clock.h"
#include "osal/osal.h"
#include "netif/ethernetif.h"
#include "utils/debug/log.h"

#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "lwip/inet.h"

#include <string.h>

#define NTP_PORT             123u
#define NTP_PKT_LEN          48u
#define NTP_EPOCH_DELTA      2208988800ul   /* 1900-01-01 → 1970-01-01 秒数 */
#define NTP_RECV_TIMEOUT_MS  2000u
#define NTP_RESYNC_PERIOD_MS (60u * 60u * 1000u)   /* 1 小时 */
#define NTP_FAIL_RETRY_MS    (60u * 1000u)         /* 失败 1 分钟后重试 */

#define CLK_TASK_STACK       (4u * 1024u)

static OS_Thread_t s_clk_thread;
static volatile uint32_t s_sync_utc  = 0;   /* 同步时刻的 UTC 秒 */
static volatile uint32_t s_sync_tick = 0;   /* 同步时刻 OS_GetTicks() */

/* NTP 查询单个服务器：成功返回 UTC 秒，失败返回 0。 */
static uint32_t ntp_query_server(const char *host)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    int sock = -1;
    uint8_t pkt[NTP_PKT_LEN];
    struct timeval tv;
    uint32_t epoch = 0;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, "123", &hints, &res) != 0 || res == NULL) {
        return 0;
    }

    sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        freeaddrinfo(res);
        return 0;
    }

    tv.tv_sec  = NTP_RECV_TIMEOUT_MS / 1000u;
    tv.tv_usec = (NTP_RECV_TIMEOUT_MS % 1000u) * 1000u;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    memset(pkt, 0, sizeof(pkt));
    pkt[0] = 0x1B;   /* LI=0, VN=3, Mode=3(client) */

    if (sendto(sock, pkt, NTP_PKT_LEN, 0, res->ai_addr, res->ai_addrlen) > 0) {
        int n = recvfrom(sock, pkt, NTP_PKT_LEN, 0, NULL, NULL);
        if (n >= (int)NTP_PKT_LEN) {
            uint32_t secs = ((uint32_t)pkt[40] << 24) | ((uint32_t)pkt[41] << 16) |
                            ((uint32_t)pkt[42] << 8) | ((uint32_t)pkt[43]);
            if (secs > NTP_EPOCH_DELTA) {
                epoch = secs - NTP_EPOCH_DELTA;
            }
        }
    }

    close(sock);
    freeaddrinfo(res);
    return epoch;
}

static void socket_clock_task(void *arg)
{
    static const char *servers[] = {"ntp.aliyun.com", "cn.pool.ntp.org", "pool.ntp.org"};
    (void)arg;

    while (!netdev_got_ip()) {
        OS_MsDelay(1000);
    }

    while (1) {
        uint32_t utc = 0;
        for (uint32_t i = 0; (i < (sizeof(servers) / sizeof(servers[0]))) && (utc == 0); i++) {
            utc = ntp_query_server(servers[i]);
        }

        if (utc != 0) {
            s_sync_utc  = utc;
            s_sync_tick = OS_GetTicks();
            LOG(LOG_LVL_INFO, "[clock] NTP sync ok: utc=%u local=%u\r\n",
                (unsigned)utc, (unsigned)(utc + (uint32_t)SOCK_TZ_OFFSET_HOURS * 3600u));
            OS_MsDelay(NTP_RESYNC_PERIOD_MS);
        } else {
            LOG(LOG_LVL_WARN, "[clock] NTP query failed, retry later\r\n");
            OS_MsDelay(NTP_FAIL_RETRY_MS);
        }
    }
}

void socket_clock_init(void)
{
    if (OS_OK != OS_ThreadCreate(&s_clk_thread, "SockClock", socket_clock_task, NULL,
                                 OS_PRIORITY_BELOW_NORMAL, CLK_TASK_STACK)) {
        LOG(LOG_LVL_ERROR, "[clock] task create failed\r\n");
    }
}

int socket_clock_synced(void)
{
    return (s_sync_utc != 0) ? 1 : 0;
}

uint32_t socket_clock_now(void)
{
    uint32_t utc;
    uint32_t tick_now;
    uint32_t delta_ticks;
    uint32_t elapsed_s;

    if (s_sync_utc == 0) {
        return 0;
    }
    utc = s_sync_utc;
    tick_now = OS_GetTicks();
    delta_ticks = tick_now - s_sync_tick;
    elapsed_s = (delta_ticks * (uint32_t)portTICK_PERIOD_MS) / 1000u;
    return utc + elapsed_s + (uint32_t)SOCK_TZ_OFFSET_HOURS * 3600u;
}

uint8_t socket_clock_weekday(void)
{
    uint32_t t = socket_clock_now();
    uint32_t days;
    if (t == 0) {
        return 0;
    }
    days = t / 86400u;
    /* 1970-01-01 = 周四；返回 1=周一..7=周日。 */
    return (uint8_t)(((3u + days) % 7u) + 1u);
}

uint16_t socket_clock_minutes_of_day(void)
{
    uint32_t t = socket_clock_now();
    if (t == 0) {
        return 0xFFFFu;
    }
    return (uint16_t)(((t % 86400u) / 60u));
}

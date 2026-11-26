#include <string.h>

#include "app_captive_dns.h"
#include "app_types.h"
#include "osal/osal.h"
#include "utils/debug/log.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "lwip/ip4_addr.h"

#define DNS_THREAD_STACK   (2 * 1024)
#define DNS_RECV_TIMEOUT_MS (500)
#define DNS_BUF_SIZE        (512)
#define DNS_ANSWER_TAIL     (16)
#define DNS_AP_IP           "192.168.4.1"   /* D9: fixed SoftAP address */

static OS_Thread_t g_dns_thread;
static uint8_t g_thread_created = 0;
static volatile uint8_t g_enabled = 0;
static volatile int     g_sock    = -1;   /* task-private session marker */

static void dns_task_entry(void *params)
{
    char buf[DNS_BUF_SIZE];
    struct sockaddr_in from;
    socklen_t from_len;
    ip4_addr_t ap_ip;

    (void)params;
    ap_ip.addr = ipaddr_addr(DNS_AP_IP);

    /* The socket is TASK-OWNED for its whole life: start/stop only flip
     * g_enabled from other threads. A cross-thread closesocket() while
     * this task sits in recvfrom() is what hard-faulted DnsSvr on
     * AT+WEBSERVER=0 (bench 18:12:04) - lwIP does not survive closing an
     * fd that another thread is using. */
    while (1) {
        struct sockaddr_in addr;
        struct timeval rcv_to;
        int sock;

        if (!g_enabled || g_sock >= 0) {
            OS_MsDelay(200);
            continue;
        }

        sock = socket(AF_INET, SOCK_DGRAM, 0);
        if (sock < 0) {
            OS_MsDelay(500);
            continue;
        }
        rcv_to.tv_sec  = 0;
        rcv_to.tv_usec = DNS_RECV_TIMEOUT_MS * 1000;
        (void)setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &rcv_to, sizeof(rcv_to));

        memset(&addr, 0, sizeof(addr));
        addr.sin_family      = AF_INET;
        addr.sin_addr.s_addr = INADDR_ANY;
        addr.sin_port        = htons(53);
        if (0 != bind(sock, (struct sockaddr *)&addr, sizeof(addr))) {
            closesocket(sock);
            OS_MsDelay(500);
            continue;
        }
        g_sock = sock;
        LOG(LOG_LVL_INFO, "[DNS] captive portal DNS started\r\n");

        while (g_enabled) {
            int n;

            memset(buf, 0, sizeof(buf));
            from_len = sizeof(from);
            n = recvfrom(sock, buf, DNS_BUF_SIZE - DNS_ANSWER_TAIL, 0,
                         (struct sockaddr *)&from, &from_len);
            if (n < 12 || !g_enabled) {
                continue;
            }
            if ((buf[2] & 0x80) != 0) { /* not a query */
                continue;
            }

            /* Visible proof the hijack is receiving queries (pairs with the
             * dhcpd "dhcpd rx DHCP" trace): no line here means the phone's
             * DNS still points somewhere else (DHCP option 6) or DHCP never
             * completed - i.e. the popup cannot trigger. */
            LOG(LOG_LVL_INFO, "[DNS] query from %s (%d bytes)\r\n",
                inet_ntoa(from.sin_addr), n);

            /* fw132: per-second rate limit. Bench 2026-11-26 18:28: the
             * phone's captive detection + app retries hammered ~12 queries
             * per second; every forged answer is a PS-buffered unicast to
             * a dozing phone, and the reply storm drained the shared
             * packet pool to free=5 (vhost mem_alloc failures - the
             * phone's own portal polls then starve and the wait page
             * hangs on "connecting"). The OS needs ONE answer per probe
             * cycle to keep the captive verdict; extras are pure pool
             * pressure - drop them silently (the client retries anyway,
             * and the next second's budget serves it). */
            {
                static uint32_t s_sec = 0;
                static uint16_t s_cnt = 0;
                uint32_t now = OS_GetTicks() / 1000;

                if (now != s_sec) {
                    s_sec = now;
                    s_cnt = 0;
                }
                if (++s_cnt > 10) {
                    continue;
                }
            }

            /* forged answer: QR + RA, ANCOUNT = 1, name ptr -> original query */
            buf[2] |= 0x80;
            buf[3] |= 0x80;
            buf[7]  = 1;
            buf[n++] = (char)0xC0;
            buf[n++] = (char)0x0C;
            buf[n++] = 0x00; buf[n++] = 0x01;  /* TYPE   = A  */
            buf[n++] = 0x00; buf[n++] = 0x01;  /* CLASS  = IN */
            buf[n++] = 0x00; buf[n++] = 0x00;
            buf[n++] = 0x00; buf[n++] = 0x0A;  /* TTL    = 10 */
            buf[n++] = 0x00; buf[n++] = 0x04;  /* RDLEN  = 4  */
            buf[n++] = (char)ip4_addr1(&ap_ip);
            buf[n++] = (char)ip4_addr2(&ap_ip);
            buf[n++] = (char)ip4_addr3(&ap_ip);
            buf[n++] = (char)ip4_addr4(&ap_ip);

            (void)sendto(sock, buf, (size_t)n, 0,
                         (const struct sockaddr *)&from, from_len);
        }

        closesocket(sock);
        g_sock = -1;
        LOG(LOG_LVL_INFO, "[DNS] captive portal DNS stopped\r\n");
    }
}

int app_captive_dns_start(void)
{
    if (g_enabled) {
        return APP_ERR_NONE;
    }
    if (!g_thread_created) {
        /* fw125: heap pre-flight (same class as the WebSvr 6152-byte crash,
         * bench 2026-11-26 16:31) - refuse cleanly instead of tripping the
         * FreeRTOS malloc hook assert when a weather-TLS retry holds the
         * heap. */
        if ((uint32_t)OS_GetFreeHeapSize() <
            (uint32_t)(DNS_THREAD_STACK + 1024)) {
            LOG(LOG_LVL_ERROR, "[DNS] heap low - DNS server NOT started "
                               "(fw125)\r\n");
            return APP_ERR_NO_MEM;
        }
        if (OS_OK != OS_ThreadCreate(&g_dns_thread, "DnsSvr", dns_task_entry, NULL,
                                     OS_PRIORITY_BELOW_NORMAL, DNS_THREAD_STACK)) {
            LOG(LOG_LVL_ERROR, "[DNS] thread create failed\r\n");
            return APP_ERR_NO_MEM;
        }
        g_thread_created = 1;
    }
    /* The task creates and binds its own socket immediately after this. */
    g_enabled = 1;
    return APP_ERR_NONE;
}

int app_captive_dns_stop(void)
{
    if (!g_enabled) {
        return APP_ERR_NONE;
    }
    /* Flag only - NEVER closesocket() from here (see dns_task_entry). The
     * task closes its own socket within one 500 ms receive timeout. */
    g_enabled = 0;
    return APP_ERR_NONE;
}

uint8_t app_captive_dns_is_running(void)
{
    return g_enabled;
}

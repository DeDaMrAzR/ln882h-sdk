#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

#include "app_web.h"
#include "app_web_pages.h"
#include "app_types.h"
#include "app_wifi.h"
#include "app_core.h"
#include "osal/osal.h"
#include "utils/debug/log.h"
#include "wifi.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"

#define WEB_TASK_STACK      (6 * 1024)
/* fw125: OS_ThreadCreate allocates the task stack (6144 + TCB) from the
 * heap in one chunk. Bench 2026-11-26 16:31: re-arming the portal from the
 * ONLINE state (AT+WEBSERVER=1 after a successful join) collided with an
 * in-flight weather HTTPS retry (~30 kB TLS) - "Malloc Failed, wanted
 * size = 6152, freeHeap size = 5096" and the FreeRTOS malloc hook
 * asserted the whole device down. Pre-flight the heap before spawning
 * instead of dying: one retry (the TLS attempt settles in ~1 s), then a
 * clean refusal. Guard covers the spawn chunk + early socket work. */
#define WEB_HEAP_GUARD      (WEB_TASK_STACK + 2048)
#define WEB_DEFAULT_PORT    (80)
#define WEB_REQ_HDR_MAX     (1024)
#define WEB_RECV_TIMEOUT_MS (10000)
#define WEB_PORTAL_HOST     "http://192.168.4.1/"

/* Result-page hold (bench 2026-11-18): after the STA-join verdict page is
 * sent, the core stops the web plane and kicks the phone off the SoftAP
 * (D2, core_handle_connect_result). With only a 300 ms drain delay the
 * verdict flashed for an instant before the phone was deauthenticated and
 * its OS yanked the page away. Hold the (already fully sent) page for a
 * readable window before posting the verdict - the phone keeps the page
 * on screen for this whole time. This task has nothing else to do until
 * then (single-connection server). */
#define WEB_RESULT_HOLD_MS  (6000)

/* Bench aid (2026-11-12): echo the submitted credentials - INCLUDING the
 * password - on the log port right after the POST body is parsed, so the
 * provisioning chain can be debugged end to end (what the page sent vs
 * what was stored/joined). CLEartext secret on the log UART: set 0 for
 * production builds. */
#define WEB_LOG_CRED        (1)

typedef struct {
    char method[8];
    char uri[128];
    int  content_len;
} web_req_t;

typedef struct {
    OS_Thread_t      thread;
    volatile uint8_t running;
    /* fw63 (bench 2026-11-19 "err connect_refused" after AT+FACTORY): set to
     * 1 at thread create, cleared by the task as its LAST statement before
     * OS_ThreadDelete - the real exit marker app_web_stop() waits on.
     * running alone cannot serve: a fresh start flips it back to 1 while the
     * previous task is still inside accept(), so "running" says nothing
     * about whether anyone actually owns :80. */
    volatile uint8_t task_alive;
    volatile int     listen_fd;
    uint16_t         port;
} app_web_ctx_t;

static app_web_ctx_t g_web = {0};
/* single-threaded server: keep the 8KB response off the task stack */
static char g_scan_resp[APP_WEB_RESP_MAX];

/* fw96 async provisioning verdict: written by the web task at POST time
 * (pending) and by the CORE task when the join finishes; read by GET
 * /result. Codes: WEB_JOIN_IDLE (no join), WEB_JOIN_PENDING (running),
 * 0 = success, >0 = app_wifi_result_t failure code. */
#define WEB_JOIN_IDLE     ((int8_t)-2)
#define WEB_JOIN_PENDING  ((int8_t)-1)
static volatile int8_t g_web_join_verdict = WEB_JOIN_IDLE;

/* fw119: last-failure latch for the "/" landing banner. A failed join
 * leaves the phone with no visible feedback (its captive browser never
 * ran the wait-page poll loop), but its OS probe redirect DOES land on
 * "/" - so the first landing after a FAIL serves the error page once,
 * the next landing (retry link / refresh) returns the form. Cleared by
 * a new POST. */
static volatile int8_t g_web_last_fail  = 0;
static volatile int8_t g_web_fail_shown = 0;

/* fw116: set on the first /result poll - the core task's CRED handler
 * waits for this before starting the join (CSA window vs first-poll race,
 * bench 17:01 ERR_CONNECTION_ABORTED). */
static volatile int8_t g_web_wait_seen = 0;

int8_t app_web_wait_seen(void)
{
    return g_web_wait_seen;
}

void app_web_join_verdict_set(int8_t verdict)
{
    g_web_join_verdict = verdict;
    if (verdict > 0)
    {
        g_web_last_fail  = 1;   /* fw119: "/" landing banner latch */
        g_web_fail_shown = 0;
    }
}

static const char * const g_probe_uris[] = {
    "/generate_204", "/gen_204", "/hotspot-detect.html", "/ncsi.txt",
    "/connecttest.txt", "/fwlink", "/redirect", "/success.txt",
    "/library/test/success.html", "/kindle-wifi/wifistub.html",
};

static int web_send_all(int fd, const char *buf, size_t len)
{
    size_t sent = 0;

    while (sent < len) {
        int n = send(fd, buf + sent, len - sent, 0);
        if (n <= 0) {
            return APP_ERR_NETWORK;
        }
        sent += (size_t)n;
    }
    return APP_ERR_NONE;
}

static int web_send_page(int fd, const char *ctype, const char *body, size_t len)
{
    char hdr[256];
    int n = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 200 OK\r\n"
                     "Content-Type: %s\r\n"
                     "Content-Length: %u\r\n"
                     "Connection: close\r\n"
                     "Cache-Control: no-store\r\n\r\n",
                     ctype, (unsigned)len);

    if (n <= 0 || (size_t)n >= sizeof(hdr)) {
        return APP_ERR_PARAM;
    }
    if (APP_ERR_NONE != web_send_all(fd, hdr, (size_t)n)) {
        return APP_ERR_NETWORK;
    }
    return web_send_all(fd, body, len);
}

static int web_send_302(int fd)
{
    static const char rsp[] =
        "HTTP/1.1 302 Found\r\n"
        "Location: " WEB_PORTAL_HOST "\r\n"
        "Content-Length: 0\r\n"
        "Connection: close\r\n"
        "Cache-Control: no-store\r\n\r\n";
    return web_send_all(fd, rsp, sizeof(rsp) - 1);
}

static int web_send_400(int fd)
{
    static const char rsp[] =
        "HTTP/1.1 400 Bad Request\r\n"
        "Content-Type: text/plain\r\n"
        "Content-Length: 0\r\n"
        "Connection: close\r\n\r\n";
    return web_send_all(fd, rsp, sizeof(rsp) - 1);
}

static void web_html_escape(const char *in, char *out, size_t out_len)
{
    size_t o = 0;

    if (out_len == 0) {
        return;
    }
    for (; *in && o + 7 < out_len; in++) {
        switch (*in) {
            case '&':  memcpy(out + o, "&amp;",  5); o += 5; break;
            case '<':  memcpy(out + o, "&lt;",   4); o += 4; break;
            case '>':  memcpy(out + o, "&gt;",   4); o += 4; break;
            case '"':  memcpy(out + o, "&quot;", 6); o += 6; break;
            case '\'': memcpy(out + o, "&#39;",  5); o += 5; break;
            default:   out[o++] = *in; break;
        }
    }
    out[o] = '\0';
}

static int web_is_probe_uri(const char *uri)
{
    size_t i;
    for (i = 0; i < sizeof(g_probe_uris) / sizeof(g_probe_uris[0]); i++) {
        if (0 == strcmp(uri, g_probe_uris[i])) {
            return 1;
        }
    }
    return 0;
}

static int web_build_scan_list(char *buf, size_t len)
{
    app_ap_item_t items[APP_SCAN_MAX_ITEMS];
    uint8_t cnt = 0;
    uint8_t i;
    size_t used = 0;
    size_t buf_cap = len - 1;

    buf[0] = '\0';
    {
        uint8_t sta_num = 0;
        int     rc      = -1;

        /* fw81: a live sweep here gaps the SoftAP beacons for ~0.7 s right
         * as the phone is doing its captive checks (bench 2026-11-21 12:45:
         * page load -> sweep -> probe rsp=0 + EC12 storm -> the phone
         * auto-left before the user could submit). With a portal client
         * associated serve the cached results instead; idle-side scans
         * keep the cache fresh. */
        (void)app_wifi_get_sta_num(&sta_num);
        if (sta_num != 0) {
            rc = app_wifi_scan_cached(items, APP_SCAN_MAX_ITEMS, &cnt);
        }
        if (rc != APP_ERR_NONE) {
            rc = app_wifi_scan(items, APP_SCAN_MAX_ITEMS, &cnt, 3000);
        }
        if (rc != APP_ERR_NONE) {
            return APP_ERR_NONE;   /* empty list -> page shows "refresh" hint */
        }
    }

    for (i = 0; i < cnt; i++) {
        char escaped[APP_SSID_MAX_LEN * 6];
        char line[APP_SSID_MAX_LEN * 6 + 32];
        int  n;

        web_html_escape(items[i].ssid, escaped, sizeof(escaped));
        n = snprintf(line, sizeof(line), "<li>%s (RSSI: %d)</li>",
                     escaped, (int)items[i].rssi);
        if (n <= 0 || (size_t)n >= sizeof(line) || used + (size_t)n > buf_cap) {
            break;
        }
        memcpy(buf + used, line, (size_t)n);
        used += (size_t)n;
        buf[used] = '\0';
    }
    return APP_ERR_NONE;
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void web_percent_decode(char *s)
{
    char *src = s;
    char *dst = s;

    while (*src) {
        if (*src == '%' && hex_val(src[1]) >= 0 && hex_val(src[2]) >= 0) {
            *dst++ = (char)((hex_val(src[1]) << 4) | hex_val(src[2]));
            src += 3;
        } else {
            *dst++ = *src++;
        }
    }
    *dst = '\0';
}

static int web_key_eq(const char *p, size_t n, const char *key)
{
    size_t i;
    if (n != strlen(key)) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (tolower((unsigned char)p[i]) != tolower((unsigned char)key[i])) {
            return 0;
        }
    }
    return 1;
}

static int web_parse_plain_body(const char *body, app_wifi_cred_t *cred)
{
    const char *p = body;
    char line[APP_WEB_BODY_MAX];
    int  have_ssid = 0;

    memset(cred, 0, sizeof(*cred));
    while (*p) {
        const char *end = strchr(p, '\n');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        char  *eq;

        if (n == 0) {
            if (!end) break;
            p = end + 1;
            continue;
        }
        if (n >= sizeof(line)) {
            n = sizeof(line) - 1;
        }
        memcpy(line, p, n);
        line[n] = '\0';
        if (line[n - 1] == '\r') {
            line[n - 1] = '\0';
        }

        eq = strchr(line, '=');
        if (eq) {
            *eq = '\0';
            if (web_key_eq(line, (size_t)(eq - line), "ssid")) {
                snprintf(cred->ssid, sizeof(cred->ssid), "%s", eq + 1);
                have_ssid = 1;
            } else if (web_key_eq(line, (size_t)(eq - line), "pwd")) {
                snprintf(cred->pwd, sizeof(cred->pwd), "%s", eq + 1);
            }
        }
        if (!end) {
            break;
        }
        p = end + 1;
    }

    if (!have_ssid || cred->ssid[0] == '\0') {
        return APP_ERR_PARAM;
    }
    if (strchr(cred->ssid, '%')) {
        web_percent_decode(cred->ssid);
    }
    if (strchr(cred->pwd, '%')) {
        web_percent_decode(cred->pwd);
    }
    if (strlen(cred->ssid) >= SSID_MAX_LEN ||
        (strlen(cred->pwd) != 0 &&
         (strlen(cred->pwd) < 8 || strlen(cred->pwd) >= PASSWORD_MAX_LEN))) {
        return APP_ERR_PARAM;
    }
    return APP_ERR_NONE;
}

static int web_read_request(int fd, web_req_t *req, char *body,
                            size_t body_cap, size_t *body_len)
{
    char  hdr[WEB_REQ_HDR_MAX + 1];
    size_t hlen = 0;
    char *split;
    char *cl;

    memset(req, 0, sizeof(*req));
    *body_len = 0;
    body[0] = '\0';

    while (hlen < WEB_REQ_HDR_MAX) {
        int n = recv(fd, hdr + hlen, WEB_REQ_HDR_MAX - hlen, 0);
        if (n <= 0) {
            return APP_ERR_NETWORK;
        }
        hlen += (size_t)n;
        hdr[hlen] = '\0';
        if (strstr(hdr, "\r\n\r\n")) {
            break;
        }
    }
    if (hlen >= WEB_REQ_HDR_MAX) {
        return APP_ERR_PARAM;
    }

    split = strstr(hdr, "\r\n\r\n");
    if (!split) {
        return APP_ERR_PARAM;
    }
    *split = '\0';
    if (2 != sscanf(hdr, "%7s %127s", req->method, req->uri)) {
        return APP_ERR_PARAM;
    }
    {
        char *q = strchr(req->uri, '?');
        if (q) {
            *q = '\0';
        }
    }

    req->content_len = 0;
    cl = strstr(hdr, "Content-Length:");
    if (!cl) {
        cl = strstr(hdr, "content-length:");
    }
    if (cl) {
        req->content_len = atoi(cl + 15);
    }
    if (req->content_len < 0 || req->content_len >= (int)body_cap) {
        return APP_ERR_PARAM;
    }

    {
        size_t tail = hlen - (size_t)(split + 4 - hdr);
        const char *rest = split + 4;
        if (tail > (size_t)req->content_len) {
            tail = (size_t)req->content_len;
        }
        memcpy(body, rest, tail);
        *body_len = tail;
        body[tail] = '\0';
    }
    while (*body_len < (size_t)req->content_len) {
        int n = recv(fd, body + *body_len, (size_t)req->content_len - *body_len, 0);
        if (n <= 0) {
            break;
        }
        *body_len += (size_t)n;
        body[*body_len] = '\0';
    }
    return APP_ERR_NONE;
}

static void web_handle_post(int fd, const web_req_t *req,
                            const char *body, size_t body_len)
{
    app_wifi_cred_t cred;
    app_msg_t msg;

    (void)body_len;
    if (0 != strcmp(req->uri, "/post")) {
        (void)web_send_400(fd);
        return;
    }
    if (APP_ERR_NONE != web_parse_plain_body(body, &cred)) {
        LOG(LOG_LVL_WARN, "[WEB] POST /post invalid params, body: \"%s\"\r\n",
            body);
        (void)web_send_page(fd, "text/html; charset=UTF-8",
                            g_page_err_html, G_PAGE_ERR_HTML_LEN);
        memset(&msg, 0, sizeof(msg));
        msg.id            = APP_EVT_WIFI_CONNECT_RESULT;
        msg.u.wifi_result = APP_WIFI_ERR_PARAM;
        (void)app_core_post(&msg);
        return;
    }

#if WEB_LOG_CRED
    LOG(LOG_LVL_INFO, "[WEB] cred: ssid=\"%s\" pwd=\"%s\" (pwd_len=%d)\r\n",
        cred.ssid, cred.pwd, (int)strlen(cred.pwd));
#endif

    /* fw133: SSID existence pre-check. A typo'd SSID ("tt"/"123p" bench
     * 2026-11-26 18:14/18:28/18:59) used to enter the full 20 s join -
     * 8 scan sweeps of radio churn right as the wait page starts polling,
     * then a 20 s PENDING the phone's captive session does not outlive:
     * the phone hopped networks with the verdict reaching nobody. The
     * scan cache the LIST was built from is still warm (the user just
     * picked from it / typed over it) - if a NON-EMPTY scan does not
     * contain the submitted SSID, fail the attempt INSTANTLY: error page
     * as the POST response, verdict latched so later /r polls agree.
     * (Hidden-AP caveat: a hidden network is also absent from the list -
     * it would be rejected here too; the product portal is list-driven,
     * revisit if hidden networks must be supported.) */
    {
        app_ap_item_t items[APP_SCAN_MAX_ITEMS];
        uint8_t cnt = 0;
        uint8_t i;
        int found = 0;

        if (APP_ERR_NONE == app_wifi_scan_cached(items, APP_SCAN_MAX_ITEMS,
                                                 &cnt) &&
            (cnt > 0)) {
            for (i = 0; i < cnt; i++) {
                if (0 == strcmp((const char *)items[i].ssid,
                                (const char *)cred.ssid)) {
                    found = 1;
                    break;
                }
            }

            if (!found) {
                LOG(LOG_LVL_WARN, "[WEB] ssid \"%s\" not in scan list - "
                                  "instant reject (fw133)\r\n", cred.ssid);
                g_web_join_verdict = (int8_t)APP_WIFI_ERR_AP_NOT_FOUND;
                g_web_last_fail    = 1;
                g_web_fail_shown   = 0;
                (void)web_send_page(fd, "text/html; charset=UTF-8",
                                    g_page_err_html, G_PAGE_ERR_HTML_LEN);
                memset(&msg, 0, sizeof(msg));
                msg.id            = APP_EVT_WIFI_CONNECT_RESULT;
                msg.u.wifi_result = APP_WIFI_ERR_AP_NOT_FOUND;
                (void)app_core_post(&msg);
                return;
            }
        }
    }

    /* fw96: the join runs in the CORE task now (see the CRED handler there)
     * - the old synchronous app_wifi_connect() here blocked this task for
     * up to 30 s, the phone's captive probes starved and the portal window
     * closed ("UI jumps away"), especially on a wrong-password failure.
     * Answer instantly with the wait page; the phone polls /result.
     * fw114: land the wait page BEFORE kicking the join. Bench 16:04: the
     * cred event fired the join (and its CSA) immediately - the CSA moved
     * the SoftAP within ~0.5 s of the POST, the wait-page TCP died
     * mid-flight and the phone never rendered ANY page ("网页无法加载"
     * right after a successful provisioning). Send the page, give the
     * phone 1.5 s to render and start polling, THEN start the join - the
     * CSA-first dance then moves a phone that is already polling (a
     * polling phone follows the CSA, bench 10:19). */
    g_web_join_verdict = WEB_JOIN_PENDING;
    g_web_last_fail    = 0;    /* fw119: fresh attempt clears the banner */
    g_web_fail_shown   = 0;
    LOG(LOG_LVL_INFO, "[WEB] POST /post -> accepted, join async (fw114)\r\n");
    (void)web_send_page(fd, "text/html; charset=UTF-8",
                        g_page_wait_html, G_PAGE_WAIT_HTML_LEN);
    OS_MsDelay(1500);

    memset(&msg, 0, sizeof(msg));
    msg.id     = APP_EVT_WIFI_CRED_RECEIVED;
    msg.u.cred = cred;
    (void)app_core_post(&msg);
}

static void web_handle_get(int fd, const web_req_t *req)
{
    const char *uri = req->uri;
    uint8_t online = 0;

    (void)app_wifi_is_online(&online);

    if (0 == strcmp(uri, "/") || 0 == strcmp(uri, "/index.html")) {
        /* fw119: first landing after a FAILED join serves the error page
         * once (the phone's OS probe redirect lands here with no other
         * failure feedback - its browser never ran the poll loop); the
         * next landing returns the retry form. */
        if (!online && g_web_last_fail) {
            if (g_web_fail_shown == 0) {
                g_web_fail_shown = 1;
                LOG(LOG_LVL_INFO, "[WEB] / -> last-fail banner (fw119)\r\n");
                (void)web_send_page(fd, "text/html; charset=UTF-8",
                                    g_page_err_html, G_PAGE_ERR_HTML_LEN);
                return;
            }
            g_web_last_fail  = 0;
            g_web_fail_shown = 0;
        }
        if (online) {
            /* fw42: connected status page. The provisioning join kicks the
             * phone for its whole duration, so the POST verdict page dies
             * with the phone's TCP - the phone that re-associates and
             * re-opens the portal sees the verdict HERE instead. */
            app_ctx_t ctx;
            char esc[APP_SSID_MAX_LEN * 6];

            memset(&ctx, 0, sizeof(ctx));
            (void)app_core_get_ctx(&ctx);
            web_html_escape(ctx.cred.ssid, esc, sizeof(esc));
            (void)snprintf(g_scan_resp, sizeof(g_scan_resp),
                "<!DOCTYPE html><html><head><meta charset=\"UTF-8\">"
                "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
                "<title>DUKA</title></head><body style=\"font-family:sans-serif;"
                "text-align:center;padding-top:20%%\">"
                "<h2>\xE2\x9C\x85 \xE9\x85\x8D\xE7\xBD\xAE\xE6\x88\x90\xE5\x8A\x9F</h2>"
                "<p>\xE8\xAE\xBE\xE5\xA4\x87\xE5\xB7\xB2\xE8\xBF\x9E\xE6\x8E\xA5\xE8\xB7\xAF\xE7\x94\xB1\xE5\x99\xA8\xEF\xBC\x9A<b>%s</b></p>"
                "<p>\xE6\x89\x8B\xE6\x9C\xBA\xE5\x8F\xAF\xE5\x85\xB3\xE9\x97\xAD\xE6\xAD\xA4\xE9\xA1\xB5\xE9\x9D\xA2\xEF\xBC\x8C\xE8\xAE\xBE\xE5\xA4\x87\xE4\xBC\x9A\xE7\xBB\xA7\xE7\xBB\xAD\xE5\xB7\xA5\xE4\xBD\x9C\xE3\x80\x82</p>"
                "</body></html>",
                esc);
            (void)web_send_page(fd, "text/html; charset=UTF-8",
                                g_scan_resp, strlen(g_scan_resp));
            return;
        }
        (void)web_send_page(fd, "text/html; charset=UTF-8",
                            g_page_index_html, G_PAGE_INDEX_HTML_LEN);
    } else if (0 == strcmp(uri, "/wifi_scan")) {
        (void)web_build_scan_list(g_scan_resp, sizeof(g_scan_resp));
        (void)web_send_page(fd, "text/html; charset=UTF-8",
                            g_scan_resp, strlen(g_scan_resp));
    } else if (0 == strcmp(uri, "/post_ok.htm")) {
        (void)web_send_page(fd, "text/html; charset=UTF-8",
                            g_page_ok_html, G_PAGE_OK_HTML_LEN);
    } else if (0 == strcmp(uri, "/post_err.htm")) {
        (void)web_send_page(fd, "text/html; charset=UTF-8",
                            g_page_err_html, G_PAGE_ERR_HTML_LEN);
    } else if (0 == strcmp(uri, "/rj")) {
        /* fw119: tiny JS-poll endpoint - one letter, verdict-latched.
         * The wait page's fetch loop hits this every 2 s and navigates
         * to the OK/ERR page on the terminal letters. Also feeds the
         * fw116 join gate (any poll proves the page loop is live). */
        int8_t verdict = g_web_join_verdict;
        const char letter = (verdict > 0) ? 'F' : ((verdict == 0) ? 'O' : 'W');

        /* fw133 witness (1 in 5): the phone's poll lifecycle was the
         * blind spot in every "page stuck on connecting" post-mortem -
         * this line shows whether the loop was even alive when the
         * verdict landed. */
        {
            static uint16_t s_poll_n = 0;
            if ((++s_poll_n % 5) == 1) {
                LOG(LOG_LVL_INFO, "[WEB] /r poll #%u -> %c\r\n",
                    (unsigned int)s_poll_n, letter);
            }
        }
        g_web_wait_seen = 1;
        (void)web_send_page(fd, "text/plain; charset=UTF-8", &letter, 1);
    } else if (0 == strcmp(uri, "/result")) {
        /* fw116: poll-ack for the core task's join gate - the first /result
         * GET proves the phone rendered the wait page and its refresh loop
         * is live (see the CRED handler in app_core.c). */
        g_web_wait_seen = 1;

        /* fw96: the phone polls here while the core task runs the join.
         * fw114: LATCH the verdict - do NOT clear it to IDLE after the
         * first read. The wait page auto-refreshes every 2 s, so a poll
         * can land right after the OK page replaced it (scheduled refresh
         * still fires once): with the verdict cleared that poll got the
         * WAIT page again, the refresh loop kept running, and the portal
         * close 6 s later cut it mid-loop - the phone showed the success
         * page and THEN flipped to a load error (bench 16:10). With the
         * verdict latched, every subsequent poll re-serves the terminal
         * page; the OK page has no auto-refresh, so the phone settles on
         * success and stays there (idempotent, set afresh per POST). */
        int8_t verdict = g_web_join_verdict;

        if (verdict > 0) {
            LOG(LOG_LVL_INFO, "[WEB] /result -> FAIL(%d)\r\n", (int)verdict);
            (void)web_send_page(fd, "text/html; charset=UTF-8",
                                g_page_err_html, G_PAGE_ERR_HTML_LEN);
        } else if (verdict == 0) {
            LOG(LOG_LVL_INFO, "[WEB] /result -> OK\r\n");
            (void)web_send_page(fd, "text/html; charset=UTF-8",
                                g_page_ok_html, G_PAGE_OK_HTML_LEN);
        } else {
            (void)web_send_page(fd, "text/html; charset=UTF-8",
                                g_page_wait_html, G_PAGE_WAIT_HTML_LEN);
        }
    } else {
        /* probe URIs and any unknown path fall through to the portal */
        if (web_is_probe_uri(uri)) {
            LOG(LOG_LVL_INFO, "[WEB] portal probe %s (online=%d)\r\n", uri, online);
            /* fw46: ALWAYS redirect the OS captive probe to the portal.
             * The fw42 "204 when online" answer backfired on the power-on
             * join: a provisioned device is already online when the phone
             * connects, the 204 tells Android "internet available", no
             * captive portal is ever shown and there is no way into the
             * config UI (bench: phone connected to DUKA, nothing opened).
             * DUKA is a dedicated provisioning AP - every probe gets the
             * portal page. The portal index renders the online state
             * (Chinese success page with the router SSID) when the STA is
             * up, so a post-join probe still delivers the verdict. */
        }
        (void)web_send_302(fd);
    }
}

static void web_handle_conn(int fd)
{
    web_req_t req;
    char body[APP_WEB_BODY_MAX + 1];
    size_t body_len = 0;
    struct timeval to;

    to.tv_sec  = WEB_RECV_TIMEOUT_MS / 1000;
    to.tv_usec = 0;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof(to));
    /* The phone is de-associated by the join's MAC reset right after the
     * POST is parsed; without a send timeout the final page write blocks
     * inside TCP retransmission for up to ~1 minute (the peer is gone, no
     * RST will ever arrive), delaying CONNECT_RESULT and the portal close. */
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof(to));

    if (APP_ERR_NONE != web_read_request(fd, &req, body, sizeof(body), &body_len)) {
        return;
    }

    if (0 == strcmp(req.method, "GET")) {
        web_handle_get(fd, &req);
    } else if (0 == strcmp(req.method, "POST")) {
        web_handle_post(fd, &req, body, body_len);
    } else {
        (void)web_send_400(fd);
    }
}

static void web_task_entry(void *params)
{
    struct sockaddr_in addr;
    struct timeval to;
    int fd;

    (void)params;
    to.tv_sec  = 0;
    to.tv_usec = 500 * 1000;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        LOG(LOG_LVL_ERROR, "[WEB] listen socket failed\r\n");
        g_web.running = 0;
        g_web.task_alive = 0;
        OS_ThreadDelete(NULL);
        return;
    }
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof(to));
    /* fw117: SO_REUSEADDR - a portal re-open right after a completed
     * session must re-bind :80 while the previous session's connection
     * PCBs are still in TIME_WAIT (bench 17:37: bind failed after the
     * 3 s retry ladder, phone got DNS+DHCP but no page). */
    {
        int reuse = 1;
        (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    }

    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port        = htons(g_web.port);

    /* fw63: retry the bind - after a flag-only stop the PREVIOUS task's
     * listening fd can still hold :80 for up to its accept timeout (500 ms)
     * when stop->start run back to back (factory reset). Failing fast here
     * used to cascade: this task died, its failure path cleared running,
     * and the old task then walked out of accept() too - both dead, nobody
     * listening (bench: "err connect_refused" while ping still answered). */
    {
        int up     = 0;
        int try_n  = 0;

        while ((try_n++ < 6) && g_web.running) {
            if (0 == bind(fd, (struct sockaddr *)&addr, sizeof(addr)) &&
                0 == listen(fd, APP_WEB_MAX_CONN)) {
                up = 1;
                break;
            }
            OS_MsDelay(500);   /* old fd draining away above */
        }
        if (!up) {
            LOG(LOG_LVL_ERROR, "[WEB] bind/listen:%u failed\r\n", g_web.port);
            closesocket(fd);
            g_web.running = 0;
            g_web.task_alive = 0;
            OS_ThreadDelete(NULL);
            return;
        }
    }
    g_web.listen_fd = fd;
    LOG(LOG_LVL_INFO, "[WEB] HTTP server listening on %u\r\n", g_web.port);

    while (g_web.running) {
        struct sockaddr_in cli;
        socklen_t cli_len = sizeof(cli);
        int c = accept(fd, (struct sockaddr *)&cli, &cli_len);

        if (c < 0) {
            if (!g_web.running) {
                break;
            }
            /* fw134 heartbeat (1 per ~30 s of idle): distinguishes a
             * wedged web task from "no connections arriving" in the
             * next stuck-page post-mortem - the fw133 bench showed the
             * phone's fetches silently dying after the verdict sweep
             * with UDP still flowing, and this line is the split. */
            {
                static uint16_t s_idle_n = 0;

                if ((++s_idle_n % 1500) == 1) {
                    LOG(LOG_LVL_INFO, "[WEB] alive (idle)\r\n");
                }
            }
            OS_MsDelay(20);
            continue;
        }
        web_handle_conn(c);
        closesocket(c);
    }

    closesocket(fd);
    g_web.listen_fd = -1;
    LOG(LOG_LVL_INFO, "[WEB] HTTP server stopped\r\n");
    g_web.task_alive = 0;   /* exit marker - LAST statement before delete */
    OS_ThreadDelete(NULL);
}

int app_web_init(uint16_t port)
{
    g_web.port      = port ? port : WEB_DEFAULT_PORT;
    g_web.running   = 0;
    g_web.task_alive = 0;
    g_web.listen_fd = -1;
    return APP_ERR_NONE;
}

int app_web_start(void)
{
    int wait_n = 0;

    if (g_web.running) {
        return APP_ERR_NONE;
    }
    /* fw63: never stack a second thread on a previous one that is still
     * draining out - see the AT+FACTORY race note in web_task_entry(). */
    while (g_web.task_alive && (wait_n++ < 60)) {
        OS_MsDelay(50);
    }

    /* fw125: heap pre-flight (see WEB_HEAP_GUARD note). The thread spawn
     * needs one contiguous 6152-byte chunk; a weather-TLS retry in flight
     * can hold ~30 kB for seconds. Retry once, then refuse cleanly - the
     * malloc hook assert is a device-killing response to a recoverable
     * shortage. */
    {
        int try_n;

        for (try_n = 0; try_n < 2; try_n++) {
            long free_heap = OS_GetFreeHeapSize();

            if ((uint32_t)free_heap >= (uint32_t)WEB_HEAP_GUARD) {
                break;
            }

            if (try_n == 0) {
                LOG(LOG_LVL_ERROR,
                    "[WEB] heap low (%ld < %u) - retry in 1 s (fw125)\r\n",
                    free_heap, (unsigned int)WEB_HEAP_GUARD);
                OS_MsDelay(1000);
            } else {
                LOG(LOG_LVL_ERROR,
                    "[WEB] heap exhausted (%ld free) - portal NOT started "
                    "(fw125)\r\n", free_heap);
                return APP_ERR_NO_MEM;
            }
        }
    }

    g_web.running   = 1;
    g_web.task_alive = 1;
    if (OS_OK != OS_ThreadCreate(&g_web.thread, "WebSvr", web_task_entry, NULL,
                                 OS_PRIORITY_BELOW_NORMAL, WEB_TASK_STACK)) {
        g_web.running   = 0;
        g_web.task_alive = 0;
        LOG(LOG_LVL_ERROR, "[WEB] thread create failed\r\n");
        return APP_ERR_NO_MEM;
    }
    return APP_ERR_NONE;
}

int app_web_stop(void)
{
    int wait_n = 0;

    if (!g_web.running) {
        return APP_ERR_NONE;
    }
    g_web.running = 0;
    /* Flag only - NEVER closesocket(listen_fd) from here: the WebSvr task
     * may be inside accept()/recv() on it, and lwIP does not survive a
     * cross-thread close of an in-use fd (same fault class as the DnsSvr
     * HardFault, bench 18:12:04). accept() has a 500 ms timeout; the task
     * sees running==0 and closes its own fd. */
    /* fw63: ... and now WAIT for it, so an immediate restart (factory reset
     * does stop->start in the same breath) binds :80 cleanly instead of
     * racing the dying fd. Bounded: accept timeout is 500 ms, an in-flight
     * request can hold the task a few seconds longer (WEB_RECV_TIMEOUT_MS),
     * 3 s covers the factory-reset case (portal dead = no live request). */
    while (g_web.task_alive && (wait_n++ < 60)) {
        OS_MsDelay(50);
    }
    if (g_web.task_alive) {
        LOG(LOG_LVL_ERROR, "[WEB] stop: task still draining (fd=%d)\r\n",
            g_web.listen_fd);
    }
    return APP_ERR_NONE;
}

uint8_t app_web_is_running(void)
{
    return g_web.running;
}

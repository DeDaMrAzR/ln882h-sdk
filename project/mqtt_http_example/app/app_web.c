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
#define WEB_DEFAULT_PORT    (80)
#define WEB_REQ_HDR_MAX     (1024)
#define WEB_RECV_TIMEOUT_MS (10000)
#define WEB_PORTAL_HOST     "http://192.168.4.1/"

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
    volatile int     listen_fd;
    uint16_t         port;
} app_web_ctx_t;

static app_web_ctx_t g_web = {0};
/* single-threaded server: keep the 8KB response off the task stack */
static char g_scan_resp[APP_WEB_RESP_MAX];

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
    if (APP_ERR_NONE != app_wifi_scan(items, APP_SCAN_MAX_ITEMS, &cnt, 3000)) {
        return APP_ERR_NONE;   /* empty list -> page shows "refresh" hint */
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
    app_wifi_result_t result = APP_WIFI_ERR_PARAM;
    app_msg_t msg;
    const char *page;
    size_t page_len;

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

    memset(&msg, 0, sizeof(msg));
    msg.id     = APP_EVT_WIFI_CRED_RECEIVED;
    msg.u.cred = cred;
    (void)app_core_post(&msg);

    (void)app_wifi_connect(cred.ssid, cred.pwd, 30000, &result);

    if (result == APP_WIFI_OK) {
        page     = g_page_ok_html;
        page_len = G_PAGE_OK_HTML_LEN;
        LOG(LOG_LVL_INFO, "[WEB] POST /post -> OK\r\n");
    } else {
        page     = g_page_err_html;
        page_len = G_PAGE_ERR_HTML_LEN;
        LOG(LOG_LVL_INFO, "[WEB] POST /post -> FAIL(%d)\r\n", result);
    }
    (void)web_send_page(fd, "text/html; charset=UTF-8", page, page_len);

    /* let the response drain before the core tears the AP down (D2) */
    OS_MsDelay(300);

    memset(&msg, 0, sizeof(msg));
    msg.id              = APP_EVT_WIFI_CONNECT_RESULT;
    msg.u.wifi_result   = result;
    (void)app_core_post(&msg);
}

static void web_handle_get(int fd, const web_req_t *req)
{
    const char *uri = req->uri;

    if (0 == strcmp(uri, "/") || 0 == strcmp(uri, "/index.html")) {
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
    } else {
        /* probe URIs and any unknown path fall through to the portal */
        if (web_is_probe_uri(uri)) {
            LOG(LOG_LVL_INFO, "[WEB] portal probe %s\r\n", uri);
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
        OS_ThreadDelete(NULL);
        return;
    }
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof(to));

    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port        = htons(g_web.port);
    if (0 != bind(fd, (struct sockaddr *)&addr, sizeof(addr)) ||
        0 != listen(fd, APP_WEB_MAX_CONN)) {
        LOG(LOG_LVL_ERROR, "[WEB] bind/listen:%u failed\r\n", g_web.port);
        closesocket(fd);
        g_web.running = 0;
        OS_ThreadDelete(NULL);
        return;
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
            OS_MsDelay(20);
            continue;
        }
        web_handle_conn(c);
        closesocket(c);
    }

    closesocket(fd);
    g_web.listen_fd = -1;
    LOG(LOG_LVL_INFO, "[WEB] HTTP server stopped\r\n");
    OS_ThreadDelete(NULL);
}

int app_web_init(uint16_t port)
{
    g_web.port      = port ? port : WEB_DEFAULT_PORT;
    g_web.running   = 0;
    g_web.listen_fd = -1;
    return APP_ERR_NONE;
}

int app_web_start(void)
{
    if (g_web.running) {
        return APP_ERR_NONE;
    }
    g_web.running = 1;
    if (OS_OK != OS_ThreadCreate(&g_web.thread, "WebSvr", web_task_entry, NULL,
                                 OS_PRIORITY_BELOW_NORMAL, WEB_TASK_STACK)) {
        g_web.running = 0;
        LOG(LOG_LVL_ERROR, "[WEB] thread create failed\r\n");
        return APP_ERR_NO_MEM;
    }
    return APP_ERR_NONE;
}

int app_web_stop(void)
{
    if (!g_web.running) {
        return APP_ERR_NONE;
    }
    g_web.running = 0;
    /* Flag only - NEVER closesocket(listen_fd) from here: the WebSvr task
     * may be inside accept()/recv() on it, and lwIP does not survive a
     * cross-thread close of an in-use fd (same fault class as the DnsSvr
     * HardFault, bench 18:12:04). accept() has a 500 ms timeout; the task
     * sees running==0 and closes its own fd. */
    return APP_ERR_NONE;
}

uint8_t app_web_is_running(void)
{
    return g_web.running;
}

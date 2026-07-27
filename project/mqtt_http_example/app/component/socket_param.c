/**
 * @file socket_param.c
 * @brief 参数持久化管理：同步写 + 延时防抖写(基于 socket_store/ln_kv)。
 *
 * 防抖表项：同一 key 多次 param_set_*_later 只记最新值并刷新倒计时，
 * 到时(param_tick 见 now>=deadline)落盘一次。
 */

#include "socket_param.h"
#include "socket_store.h"

#include "osal/osal.h"
#include "utils/debug/log.h"

#include <string.h>

#define PARAM_PENDING_MAX   8u     /* 同时挂起的延时写条数 */
#define PARAM_KEY_LEN       16u    /* 键名缓冲(够所有 STORE_KEY_*) */
#define PARAM_BLOB_MAX      16u    /* 单条 blob 缓冲(cycle_timer=10/random=6/inching=3) */

typedef struct {
    bool      active;
    bool      is_blob;
    char      key[PARAM_KEY_LEN];
    uint8_t   u8val;
    uint8_t   blob[PARAM_BLOB_MAX];
    size_t    blob_len;
    uint32_t  deadline_ms;
} param_pending_t;

static param_pending_t s_pending[PARAM_PENDING_MAX];

void param_init(void)
{
    memset(s_pending, 0, sizeof(s_pending));
    store_init();
}

/* ---- 同步 ---- */
int param_set_u8(const char *key, uint8_t v)
{
    return store_set_u8(key, v);
}

int param_get_u8(const char *key, uint8_t *v, uint8_t def)
{
    return store_get_u8(key, v, def);
}

int param_set_blob(const char *key, const void *data, size_t len)
{
    return store_set_blob(key, data, len);
}

int param_get_blob(const char *key, void *buf, size_t buf_size)
{
    return store_get_blob(key, buf, buf_size);
}

/* ---- 延时防抖 ---- */
static uint32_t param_now_ms(void)
{
    return (uint32_t)OS_GetTicks() * (uint32_t)portTICK_PERIOD_MS;
}

static int find_by_key(const char *key)
{
    uint32_t i;
    for (i = 0; i < PARAM_PENDING_MAX; i++) {
        if (s_pending[i].active && (strncmp(s_pending[i].key, key, PARAM_KEY_LEN) == 0)) {
            return (int)i;
        }
    }
    return -1;
}

static int find_free(void)
{
    uint32_t i;
    for (i = 0; i < PARAM_PENDING_MAX; i++) {
        if (!s_pending[i].active) {
            return (int)i;
        }
    }
    return -1;
}

static void arm_entry(param_pending_t *e, const char *key, uint32_t delay_ms)
{
    strncpy(e->key, key, PARAM_KEY_LEN - 1u);
    e->key[PARAM_KEY_LEN - 1u] = '\0';
    e->active       = true;
    e->deadline_ms  = param_now_ms() + delay_ms;
}

void param_set_u8_later(const char *key, uint8_t v, uint32_t delay_ms)
{
    int idx;

    if (key == NULL) {
        return;
    }
    idx = find_by_key(key);
    if (idx < 0) {
        idx = find_free();
    }
    if (idx < 0) {
        /* 表满：直接同步落盘，不丢数据。 */
        param_set_u8(key, v);
        return;
    }
    s_pending[idx].is_blob = false;
    s_pending[idx].u8val   = v;
    arm_entry(&s_pending[idx], key, delay_ms);
}

void param_set_blob_later(const char *key, const void *data, size_t len, uint32_t delay_ms)
{
    int idx;

    if ((key == NULL) || (data == NULL) || (len == 0u)) {
        return;
    }
    if (len > PARAM_BLOB_MAX) {
        /* 超过缓冲：直接同步落盘。 */
        param_set_blob(key, data, len);
        return;
    }
    idx = find_by_key(key);
    if (idx < 0) {
        idx = find_free();
    }
    if (idx < 0) {
        param_set_blob(key, data, len);
        return;
    }
    s_pending[idx].is_blob = true;
    memcpy(s_pending[idx].blob, data, len);
    s_pending[idx].blob_len = len;
    arm_entry(&s_pending[idx], key, delay_ms);
}

void param_tick(uint32_t now_ms)
{
    uint32_t i;
    for (i = 0; i < PARAM_PENDING_MAX; i++) {
        param_pending_t *e = &s_pending[i];
        if (!e->active) {
            continue;
        }
        /* 用有符号差值比较，兼容 uint32 回绕。 */
        if ((int32_t)(now_ms - e->deadline_ms) >= 0) {
            if (e->is_blob) {
                store_set_blob(e->key, e->blob, e->blob_len);
            } else {
                store_set_u8(e->key, e->u8val);
            }
            e->active = false;
        }
    }
}

uint32_t param_pending_count(void)
{
    uint32_t i;
    uint32_t n = 0u;
    for (i = 0; i < PARAM_PENDING_MAX; i++) {
        if (s_pending[i].active) {
            n++;
        }
    }
    return n;
}

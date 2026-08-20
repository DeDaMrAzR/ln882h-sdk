/**
 * @file socket_store.c
 * @brief ln_kv 持久化薄封装。
 */

#include "socket_store.h"
#include "ln_kv_api.h"
#include "utils/debug/log.h"

void store_init(void)
{
    /* ln_kv_port_init 已在 main.c 完成。此处可加一致性自检，暂略。 */
}

/* 通道持久化键(ch 为 1 基)：sw_ch1..sw_ch8。供 socket_dev 按通道数统一寻址。 */
const char *store_key_ch(uint8_t ch)
{
    static const char *const k_tab[8] = {
        "sw_ch1", "sw_ch2", "sw_ch3", "sw_ch4",
        "sw_ch5", "sw_ch6", "sw_ch7", "sw_ch8",
    };
    if ((ch < 1u) || (ch > 8u)) {
        return NULL;
    }
    return k_tab[ch - 1u];
}

int store_set_u8(const char *key, uint8_t v)
{
    if (key == NULL) {
        return -1;
    }
    return (ln_kv_set(key, &v, sizeof(v)) == KV_ERR_NONE) ? 0 : -1;
}

int store_get_u8(const char *key, uint8_t *v, uint8_t def)
{
    size_t len = 0;

    if ((key == NULL) || (v == NULL)) {
        return -1;
    }
    if (ln_kv_has_key(key) && (ln_kv_get(key, v, sizeof(uint8_t), &len) == KV_ERR_NONE) &&
        (len == sizeof(uint8_t))) {
        return 0;
    }
    *v = def;
    return -1;
}

int store_set_blob(const char *key, const void *data, size_t len)
{
    if ((key == NULL) || ((data == NULL) && (len != 0))) {
        return -1;
    }
    return (ln_kv_set(key, data, len) == KV_ERR_NONE) ? 0 : -1;
}

int store_get_blob(const char *key, void *buf, size_t buf_size)
{
    size_t len = 0;

    if ((key == NULL) || (buf == NULL) || (buf_size == 0)) {
        return 0;
    }
    if (!ln_kv_has_key(key)) {
        return 0;
    }
    if (ln_kv_get(key, buf, buf_size, &len) != KV_ERR_NONE) {
        return 0;
    }
    return (int)len;
}

int store_del(const char *key)
{
    if (key == NULL) {
        return -1;
    }
    return (ln_kv_del(key) == KV_ERR_NONE) ? 0 : -1;
}

/**
 * @file onenet_token.c
 * @brief OneNET 登录令牌生成实现(基于 mbedTLS)。
 *
 * 逻辑对照 OneNET SDK dev_token.c，仅把 wolfSSL 的 HMAC/Base64 换成 mbedTLS。
 */

#include "onenet_token.h"

#include <stdio.h>
#include <string.h>

#include "mbedtls/base64.h"
#include "mbedtls/md.h"

#include "utils/debug/log.h"

#define ONENET_TOKEN_VERSION  "2018-10-31"

/* AccessKey 经 base64 解码后的最大长度(实测 AccessKey base64 串约 44~88 字符)。 */
#define KEY_BUF_LEN     128
/* 待签名字符串最大长度。 */
#define SIG_BUF_LEN     160
/* HMAC 摘要最大长度(SHA256 = 32)。 */
#define HMAC_OUT_LEN    32
/* 摘要经 base64 编码后的最大长度(32 -> 44 + '\0')。 */
#define B64_BUF_LEN     64

static const char *sig_method_str(onenet_sig_method_t method)
{
    return (method == ONENET_SIG_SHA1) ? "sha1" : "sha256";
}

static mbedtls_md_type_t sig_method_md(onenet_sig_method_t method)
{
    return (method == ONENET_SIG_SHA1) ? MBEDTLS_MD_SHA1 : MBEDTLS_MD_SHA256;
}

static unsigned int sig_method_digest_len(onenet_sig_method_t method)
{
    return (method == ONENET_SIG_SHA1) ? 20u : 32u;
}

/**
 * 对 base64 摘要做 URL 编码(仅编码 base64 中可能出现、且在 token 里需转义的特殊字符),
 * 追加到已含内容的 token 末尾。对照 dev_token.c 中 sign 段的转义表。
 */
static int urlenc_b64_append(char *dst, size_t cap,
                             const unsigned char *b64, size_t b64_len)
{
    size_t i;
    size_t used = strlen(dst);

    for (i = 0; i < b64_len; i++) {
        const char *esc = NULL;

        switch (b64[i]) {
            case '+': esc = "%2B"; break;
            case ' ': esc = "%20"; break;
            case '/': esc = "%2F"; break;
            case '?': esc = "%3F"; break;
            case '%': esc = "%25"; break;
            case '#': esc = "%23"; break;
            case '&': esc = "%26"; break;
            case '=': esc = "%3D"; break;
            default: break;
        }

        if (esc) {
            if (used + 3 >= cap) {
                return -1;
            }
            dst[used++] = esc[0];
            dst[used++] = esc[1];
            dst[used++] = esc[2];
        } else {
            if (used + 1 >= cap) {
                return -1;
            }
            dst[used++] = (char)b64[i];
        }
    }

    dst[used] = '\0';
    return 0;
}

int onenet_token_generate(char *token, size_t cap, onenet_sig_method_t method,
                          uint32_t expire, const char *pid, const char *dev,
                          const char *access_key)
{
    unsigned char key[KEY_BUF_LEN]   = {0};
    unsigned char hmac_out[HMAC_OUT_LEN] = {0};
    unsigned char b64[B64_BUF_LEN]   = {0};
    char sig[SIG_BUF_LEN]            = {0};
    size_t key_len  = 0;
    size_t b64_len  = 0;
    int ret = 0;
    const char *mstr = sig_method_str(method);
    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(sig_method_md(method));

    if ((token == NULL) || (pid == NULL) || (dev == NULL) || (access_key == NULL) ||
        (info == NULL) || (cap < 128u)) {
        return -1;
    }

    /* 1. base64 解码 AccessKey,得到 HMAC 密钥。 */
    ret = mbedtls_base64_decode(key, sizeof(key), &key_len,
                                (const unsigned char *)access_key, strlen(access_key));
    if (ret != 0) {
        LOG(LOG_LVL_ERROR, "[onenet] base64 decode access_key fail: -0x%x\r\n", -ret);
        return -1;
    }

    /* 2. 拼装 token 前缀(res 中的 '/' 已用 %2F 转义)。 */
    snprintf(token, cap,
             "version=%s&res=products%%2F%s%%2Fdevices%%2F%s&et=%u&method=%s&sign=",
             ONENET_TOKEN_VERSION, pid, dev, expire, mstr);

    /* 3. 构造待签名字符串。 */
    snprintf(sig, sizeof(sig), "%u\n%s\nproducts/%s/devices/%s\n%s",
             expire, mstr, pid, dev, ONENET_TOKEN_VERSION);

    /* 4. HMAC。 */
    ret = mbedtls_md_hmac(info, key, key_len,
                          (const unsigned char *)sig, strlen(sig), hmac_out);
    if (ret != 0) {
        LOG(LOG_LVL_ERROR, "[onenet] hmac fail: -0x%x\r\n", -ret);
        return -1;
    }

    /* 5. 摘要 base64 编码。 */
    ret = mbedtls_base64_encode(b64, sizeof(b64), &b64_len,
                                hmac_out, sig_method_digest_len(method));
    if (ret != 0) {
        LOG(LOG_LVL_ERROR, "[onenet] base64 encode fail: -0x%x\r\n", -ret);
        return -1;
    }

    /* 6. 对 base64 串做 URL 编码并追加到 sign= 之后。 */
    if (urlenc_b64_append(token, cap, b64, b64_len) != 0) {
        return -1;
    }

    return 0;
}

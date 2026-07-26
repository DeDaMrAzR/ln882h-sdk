/**
 * @file onenet_token.h
 * @brief OneNET 设备登录令牌(Token)生成 —— 基于 mbedTLS 的 HMAC + Base64。
 *
 * 替代已弃用的 OneNET SDK dev_token.c(基于 wolfSSL)。
 * 生成结果作为 MQTT 登录的 password 字段使用。
 *
 * Token 格式(对照 OneNET Token v2018-10-31 算法):
 *   version=2018-10-31&res=products%2F{pid}%2Fdevices%2F{dev}&et={expire}&method={sha1|sha256}&sign={urlenc(base64(hmac(key,sig)))}
 *   其中 key = base64_decode(access_key)
 *        sig = "{expire}\n{method}\nproducts/{pid}/devices/{dev}\n2018-10-31"
 */
#ifndef __ONENET_TOKEN_H__
#define __ONENET_TOKEN_H__

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** OneNET Token 支持的签名算法。 */
typedef enum {
    ONENET_SIG_SHA1   = 0,
    ONENET_SIG_SHA256 = 1,
} onenet_sig_method_t;

/**
 * @brief 生成 OneNET 登录令牌。
 *
 * @param token      输出缓冲区(建议 >= 256 字节)
 * @param cap        缓冲区容量(字节数)
 * @param method     签名算法(SHA1/SHA256)
 * @param expire     令牌过期时间(Unix 时间戳,秒)
 * @param pid        产品 ID
 * @param dev        设备名称
 * @param access_key 产品/设备 AccessKey(Base64 编码字符串)
 * @retval 0  成功
 * @retval -1 失败(参数非法或加解密错误)
 */
int onenet_token_generate(char *token, size_t cap, onenet_sig_method_t method,
                          uint32_t expire, const char *pid, const char *dev,
                          const char *access_key);

#ifdef __cplusplus
}
#endif

#endif /* __ONENET_TOKEN_H__ */

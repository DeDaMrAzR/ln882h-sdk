#include "ln_encrypt.h"
#include "utils/debug/log.h"

int8_t lanPkcs7Padding(const unsigned char * input, size_t input_len, uint8_t * output, size_t * output_len)
{
    if (NULL == input)
    {
        return -1;
    }

    uint8_t left_length = 16 - (input_len % 16);
    uint8_t i = 0;
    size_t dst_len = input_len + (input_len % 16 == 0 ? 16 : (16 - (input_len % 16)));

    if ((dst_len < 16) || (dst_len % 16 != 0) || (dst_len < input_len))
    {
        return -2;
    }
    memcpy(output, input, input_len);

    for (i = 0; i < left_length; i++)
    {
        output[input_len + i] = left_length;
    }
    *output_len = dst_len;
    return 0;
}

int8_t lnBase64Encode(uint8_t *dst, size_t * dlen, const uint8_t *src, size_t slen)
{
    int ret;
    size_t use_len = 0;

    if((ret = mbedtls_base64_encode(dst, *dlen, &use_len, src, slen)) != 0)
    {
        LOG(LOG_LVL_INFO, "encode failed\r\n");
        return ret;
    }
    *dlen = use_len;
    return 0;
}

int8_t lnBase64Decode(uint8_t *dst, size_t * dlen, const uint8_t *src, size_t slen)
{
    int ret;
    size_t use_len = 0;

    if((ret = mbedtls_base64_decode(dst, *dlen, &use_len, src, slen)) != 0)
    {
        LOG(LOG_LVL_INFO, "decode failed\r\n");
        return ret;
    }
    *dlen = use_len;
    return 0;
}

int8_t lnAes128CBCEncrypt(const unsigned char * input, size_t input_len, const uint8_t aeskey[36], 
                        unsigned char iv[16], uint8_t * output, size_t * output_len)
{
    uint8_t key[16];
    size_t src_len = 0;
    int ret = 0;
    //unsigned char src[1024] = {0};
    uint8_t *src = OS_Malloc(512);

    if (input == NULL || aeskey == NULL || output == NULL || iv == NULL)
    {
        ret = -1;
        goto __exit;
    }

    if (lanPkcs7Padding(input, input_len, src, &src_len))
    {
        LOG(LOG_LVL_INFO, "padd failed\r\n");
        //output = NULL;
        ret = -1;
        goto __exit;
    }
    mbedtls_md5_ret(aeskey, 36, key);
    mbedtls_aes_context aes;
    mbedtls_aes_init( &aes );
    mbedtls_aes_setkey_enc( &aes, key, 128);
    mbedtls_aes_crypt_cbc( &aes, MBEDTLS_AES_ENCRYPT, src_len, iv, src, output);
    mbedtls_aes_free( &aes );

    *output_len = src_len;

__exit:
    OS_Free(src);
    return ret;
}

int8_t lnAes128CBCDecrypt(const unsigned char * input, size_t input_len, const uint8_t aeskey[36], 
                        unsigned char iv[16], uint8_t * output, size_t * output_len)
{
    if (input == NULL || aeskey == NULL || output == NULL || iv == NULL)
    {
        return -1;
    }

    uint8_t key[16];
    int ret = 0;

    mbedtls_md5_ret(aeskey, 36, key);
    mbedtls_aes_context aes;
    mbedtls_aes_init( &aes );
    if((ret = mbedtls_aes_setkey_dec(&aes, key, 128)) != 0 )
    {
        ret = -1;
        goto exit;
    }

    ret = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_DECRYPT, input_len,
                     iv, input, output);
    *output_len = input_len - output[input_len-1];
exit:
    mbedtls_aes_free( &aes );
    return ret;
}

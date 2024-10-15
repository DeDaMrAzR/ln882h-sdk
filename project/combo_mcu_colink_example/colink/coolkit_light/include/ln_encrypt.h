#ifndef __LN_ENCRYPT_H__
#define __LN_ENCRYPT_H__
#include <stdint.h>
#include "mbedtls/base64.h"
#include "mbedtls/aes.h"
#include "mbedtls/md5.h"
#include "osal/osal.h"      // For mem

/**
 * @brief Encode a buffer into base64 format
 * 
 * @param dst : destination buffer
 * @param dlen : size of the destination buffer
 * @param src  : source buffer
 * @param slen : amount of data to be encoded
 * @return int8_t 
 */
int8_t lnBase64Encode(uint8_t *dst, size_t * dlen, const uint8_t *src, size_t slen);

/**
 * @brief Decode a base64-formatted buffer
 * 
 * @param dst : destination buffer
 * @param dlen : size of the destination buffer
 * @param src  : source buffer
 * @param slen : amount of data to be encoded
 * @return int8_t 
 */
int8_t lnBase64Decode(uint8_t *dst, size_t * dlen, const uint8_t *src, size_t slen);

/**
 * @brief This function performs an AES-CBC encryption or decryption operation on full blocks.
 * 
 * @param input         The buffer holding the input data. 
 *                      It must be readable and of size \p input_len Bytes.
 * 
 * @param input_len     The length of the input data in Bytes.
 * 
 * @param aeskey        The encryption key
 *                      This must be a readable buffer of size 16 Bytes.
 * 
 * @param iv            Initialization vector (updated after use).
 *                      It must be a readable and writeable buffer of \c 16 Bytes.
 * 
 * @param output        The buffer holding the output data.
 *                      It must be writeable and of size \p output_len Bytes.
 * 
 * @param output_len    The buffer holding the output data.
 * @return int8_t 
 */
int8_t lnAes128CBCEncrypt(const unsigned char * input, size_t input_len, const uint8_t aeskey[36], 
                        unsigned char iv[16], uint8_t * output, size_t * output_len);

/**
 * @brief This function performs an AES-CBC encryption or decryption operation on full blocks.
 * 
 * @param input         The buffer holding the input data. 
 *                      It must be readable and of size \p input_len Bytes.
 * 
 * @param input_len     The length of the input data in Bytes.
 * 
 * @param aeskey        The encryption key
 *                      This must be a readable buffer of size 16 Bytes.
 * 
 * @param iv            Initialization vector (updated after use).
 *                      It must be a readable and writeable buffer of \c 16 Bytes.
 * 
 * @param output        The buffer holding the output data.
 *                      It must be writeable and of size \p output_len Bytes.
 * 
 * @param output_len    The buffer holding the output data.
 * @return int8_t 
 */
int8_t lnAes128CBCDecrypt(const unsigned char * input, size_t input_len, const uint8_t aeskey[36], 
                        unsigned char iv[16], uint8_t * output, size_t * output_len);
#endif /**< __LN_ENCRYPT_H__ */

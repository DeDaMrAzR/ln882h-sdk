/**
 * @file   securec.h
 * @brief  Pragmatic secure-C (BCL) compatibility shim for the LiteOS-M bring-up.
 *
 *         LiteOS-M kernel sources call the Huawei bounds_checking_function APIs
 *         (memcpy_s / memset_s / snprintf_s ...). That component isn't vendored
 *         in the kernel_liteos_m clone, so this shim maps them to standard libc
 *         for compilation + bring-up. Bounds-checking is lost; swap in the real
 *         bounds_checking_function for production hardening.
 *
 *         Provided as static inlines so every TU that #includes this header gets
 *         its own copy (no link collisions).
 */
#ifndef _SECUREC_SHIM_H_
#define _SECUREC_SHIM_H_

#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef EOK
#define EOK 0
#endif
typedef int errno_t;
#define SECUREC_MEM_MAX_LEN  0x7FFFFFFFU   /* BCL max-length guard used by LOS queue/mem code */

static inline errno_t memcpy_s(void *dest, size_t destMax, const void *src, size_t count)
{
    (void)destMax;
    if (count) { memcpy(dest, src, count); }
    return EOK;
}

static inline errno_t memset_s(void *dest, size_t destMax, int c, size_t count)
{
    (void)destMax;
    if (count) { memset(dest, c, count); }
    return EOK;
}

static inline errno_t memmove_s(void *dest, size_t destMax, const void *src, size_t count)
{
    (void)destMax;
    if (count) { memmove(dest, src, count); }
    return EOK;
}

static inline errno_t strcpy_s(char *dest, size_t destMax, const char *src)
{
    (void)destMax;
    if (src) { strcpy(dest, src); }
    return EOK;
}

static inline errno_t strncpy_s(char *dest, size_t destMax, const char *src, size_t count)
{
    (void)destMax;
    if (src && count) { strncpy(dest, src, count); }
    return EOK;
}

static inline errno_t strcat_s(char *dest, size_t destMax, const char *src)
{
    (void)destMax;
    if (src) { strcat(dest, src); }
    return EOK;
}

static inline errno_t strncat_s(char *dest, size_t destMax, const char *src, size_t count)
{
    (void)destMax;
    if (src && count) { strncat(dest, src, count); }
    return EOK;
}

static inline int sprintf_s(char *dest, size_t destMax, const char *format, ...)
{
    int ret;
    va_list ap;
    (void)destMax;
    va_start(ap, format);
    ret = vsprintf(dest, format, ap);
    va_end(ap);
    return ret;
}

static inline int snprintf_s(char *dest, size_t destMax, size_t count, const char *format, ...)
{
    int ret;
    va_list ap;
    (void)destMax;
    (void)count;
    va_start(ap, format);
    ret = vsnprintf(dest, destMax, format, ap);
    va_end(ap);
    return ret;
}

static inline int vsnprintf_s(char *dest, size_t destMax, size_t count, const char *format, va_list argptr)
{
    (void)count;
    return vsnprintf(dest, destMax, format, argptr);
}

static inline int sscanf_s(const char *buffer, const char *format, ...)
{
    int ret;
    va_list ap;
    va_start(ap, format);
    ret = vsscanf(buffer, format, ap);
    va_end(ap);
    return ret;
}

static inline errno_t strcmp_s(const char *s1, size_t len, const char *s2, size_t *result)
{
    (void)len;
    if (result) { *result = strcmp(s1, s2); }
    return EOK;
}

static inline size_t strlen_s(const char *s)
{
    return s ? strlen(s) : 0;
}

#ifdef __cplusplus
}
#endif
#endif /* _SECUREC_SHIM_H_ */

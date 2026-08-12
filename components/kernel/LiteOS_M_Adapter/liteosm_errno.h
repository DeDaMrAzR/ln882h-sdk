/**
 * @file   liteosm_errno.h
 * @brief  Errno accessors for the LiteOS-M OSAL adapter.
 *
 *         FreeRTOS_Adapter used thread-local-storage pointers; LiteOS-M has no
 *         equivalent here, so a simple global errno is used (defined in
 *         liteosm_common.c). Sufficient unless upper layers rely on per-thread errno.
 *         Copyright (C) LightningSemi. Adapted for OpenHarmony LiteOS-M port.
 */
#ifndef _KERNEL_OS_LITEOSM_OS_ERRNO_H_
#define _KERNEL_OS_LITEOSM_OS_ERRNO_H_

#include "./LiteOS_M_Adapter/liteosm_common.h"

#ifdef __cplusplus
extern "C" {
#endif

int  OS_GetErrno(void);
void OS_SetErrno(int err);

#ifdef __cplusplus
}
#endif
#endif /* _KERNEL_OS_LITEOSM_OS_ERRNO_H_ */

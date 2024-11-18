#ifndef __LN_UART_H__
#define __LN_UART_H__
#include <stdint.h>

int32_t coolkitLightLogInfo(const char* format, ...);
int32_t coolkitLightLogDebug(const char* format, ...);
int32_t coolkitLightLogWarn(const char* format, ...);
int32_t coolkitLightLogError(const char* format, ...);

#endif /**< __LN_UART_H__ */

#include "ln_uart.h"
#include "utils/debug/log.h"

#define PRINTF_BUFFER_SIZE (1024)
static char printf_buffer[PRINTF_BUFFER_SIZE];

int32_t coolkitLightLogInfo(const char* format, ...)
{
    va_list ap;
    int32_t ret;

    va_start(ap, format);
    //ret = vprintf(format, ap);
    ret = vsnprintf(printf_buffer, PRINTF_BUFFER_SIZE, format, ap);
    va_end(ap);

    LOG(LOG_LVL_INFO, "%s", printf_buffer);

    //Log_i("%s", printf_buffer);

    return ret;
}

int32_t coolkitLightLogDebug(const char* format, ...)
{
    va_list ap;
    int32_t ret;

    va_start(ap, format);
    //ret = vprintf(format, ap);
    ret = vsnprintf(printf_buffer, PRINTF_BUFFER_SIZE, format, ap);
    va_end(ap);
	
	LOG(LOG_LVL_DEBUG, "%s", printf_buffer);
    
	//Log_i("%s", printf_buffer);
    
	return ret;
}


int32_t coolkitLightLogWarn(const char* format, ...)
{
    va_list ap;
    int32_t ret;

    va_start(ap, format);
    //ret = vprintf(format, ap);
    ret = vsnprintf(printf_buffer, PRINTF_BUFFER_SIZE, format, ap);
    va_end(ap);
	
	LOG(LOG_LVL_INFO, "%s", printf_buffer);
    
	//Log_i("%s", printf_buffer);
    
	return ret;
}

int32_t coolkitLightLogError(const char* format, ...)
{
    va_list ap;
    int32_t ret;

    va_start(ap, format);
    //ret = vprintf(format, ap);
    ret = vsnprintf(printf_buffer, PRINTF_BUFFER_SIZE, format, ap);
    va_end(ap);
	
	LOG(LOG_LVL_INFO, "%s", printf_buffer);
    
	//Log_i("%s", printf_buffer);
    
	return ret;
}

#include "FreeRTOS.h"
#include "task.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"

#if( configUSE_MALLOC_FAILED_HOOK == 1 )
extern void vApplicationMallocFailedHook( size_t xWantedSize, size_t freeHeapSize );
void vApplicationMallocFailedHook( size_t xWantedSize, size_t freeHeapSize )
{
	/* vApplicationMallocFailedHook() will only be called if malloc failed */
    /* fw131: NON-FATAL. The old LN_ASSERT killed the whole device on any
     * allocation failure - bench 2026-11-26 18:21 (fw130): re-arming the
     * portal on an ONLINE device while the weather task held its TLS
     * footprint left 176 bytes of heap and a 104-byte queue create in
     * WeatherTa asserted the SoC dead. pvPortMalloc's contract is to
     * return NULL after this hook; FreeRTOS creates (queue/sem/task)
     * check and propagate the failure, and the app-level spawn guards
     * (fw125) handle their paths. A degraded, logged failure with the
     * WDT as the backstop beats a guaranteed crash. Rate-limit the log
     * so a tight NULL-loop cannot flood the UART. */
    static size_t s_oom_n = 0;

    if ((++s_oom_n % 50) == 1) {
        LOG(LOG_LVL_EMERG,"Malloc Failed #%u (size=%u free=%u) - degraded "
                           "(fw131)\r\n",
            (unsigned int)s_oom_n, (unsigned int)xWantedSize,
            (unsigned int)freeHeapSize);
    }
}

extern void vApplicationMallocLargeSizeHook( size_t xWantedSize, size_t freeHeapSize );
void vApplicationMallocLargeSizeHook( size_t xWantedSize, size_t freeHeapSize )
{
    // if (xWantedSize > 1024) {
    //     LOG(LOG_LVL_EMERG,"Malloc large size = %d, freeHeap size = %d\r\n", xWantedSize, freeHeapSize);
    // }
}
#endif

#if (configCHECK_FOR_STACK_OVERFLOW > 0)
extern void vApplicationStackOverflowHook( TaskHandle_t pxTask, char *pcTaskName );
void vApplicationStackOverflowHook( TaskHandle_t pxTask, char *pcTaskName )
{
    ( void ) pcTaskName;
    ( void ) pxTask;

    /* vApplicationStackOverflowHook will only be called if stackoverflow */
    LOG(LOG_LVL_EMERG,"(%s)StackOverFlow\r\n", pcTaskName);
    LN_ASSERT(0);
}
#endif


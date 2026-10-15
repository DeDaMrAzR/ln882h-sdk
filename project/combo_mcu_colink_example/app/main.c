#include "proj_config.h"
#include "osal/osal.h"
#include "wifi.h"
#include "wifi_port.h"
#include "netif/ethernetif.h"
#include "usr_app.h"
#include "utils/system_parameter.h"
#include "utils/debug/CmBacktrace/cm_backtrace.h"
#include "utils/reboot_trace/reboot_trace.h"
#include "utils/runtime/runtime.h"
#include "hal/hal_interrupt.h"
#include "hal/hal_wdt.h"
#include "ln_utils.h"
#include "ln_misc.h"
#include "ln_nvds.h"
#include "ln_kv_api.h"
#include "ln_at.h"
#include "flash_partition_table.h"

#include "ln_ble_app_kv.h"
#include "usr_app.h"
#include "ln_ble_app_default_cfg.h"
#include "ota_port.h"
#include "colink_user_config.h"

static void ln_wdt_init(void)
{
    /* 看门狗初始化 */
    wdt_init_t_def wdt_init;
    memset(&wdt_init,0,sizeof(wdt_init));
    wdt_init.wdt_rmod = WDT_RMOD_1;         //等于0的时候，计数器溢出时直接复位，等于1的时候，先产生中断，如果再次溢出，则产生复位。
    wdt_init.wdt_rpl = WDT_RPL_32_PCLK;     //设置复位延时的时间
    wdt_init.top = WDT_TOP_VALUE_7;         //设置看门狗计数器的值,当TOP=1时，对应计数器的值为0x1FF，而看门狗是用的时钟是一个单独的32k时钟，
                                            //所以此时的喂狗时间必须在 (1/32k) * 0x1FF 内。
    hal_wdt_init(WDT_BASE,&wdt_init);

    /* 配置看门狗中断 */
    NVIC_SetPriority(WDT_IRQn,     4);
    NVIC_EnableIRQ(WDT_IRQn);

    /* 使能看门狗 */
    hal_wdt_en(WDT_BASE,HAL_ENABLE);

    /* 先喂下狗 */
    hal_wdt_cnt_restart(WDT_BASE);
}

void WDT_IRQHandler()
{
    //注：WDT的寄存器时钟使用的32K，而CPU时钟160M，远远大于32K，所以可能出现清完WDT中断标志位后再次进入WDT中断的情形（WDT 32k操作寄存器比较慢）。
    hal_wdt_cnt_restart(WDT_BASE);              //喂狗操作
    //Log_d("feed dog~!");        //LOG打印
}

int main (int argc, char* argv[])
{
    LN_UNUSED(argc);
    LN_UNUSED(argv);

    //0. check reboot cause
    ln_chip_get_reboot_cause();

    //1.sys clock,interrupt
    SetSysClock();
    set_interrupt_priority();
    switch_global_interrupt(HAL_ENABLE);
    ln_runtime_measure_init();

    //2. register os heap mem
    OS_DefineHeapRegions();

    //init wdt
    ln_wdt_init();

    //3.init log&AT
    log_init();

    if (LN_AT_ERR_NONE != ln_at_init()) {
        LOG(LOG_LVL_ERROR, "ln at init fail.\r\n");
        return -1;
    }

    cm_backtrace_init("combo_mcu_colink_example", "hw", "sw");
    LOG(LOG_LVL_INFO, "------  combo_mcu_colink_example  ------\r\n");

    //5. init NVDS&KV
    if (NVDS_ERR_OK != ln_nvds_init(NVDS_SPACE_OFFSET)) {
        LOG(LOG_LVL_ERROR, "NVDS init filed!\r\n");
    }

    if (KV_ERR_NONE != ln_kv_port_init(KV_SPACE_OFFSET, (KV_SPACE_OFFSET + KV_SPACE_SIZE))) {
        LOG(LOG_LVL_ERROR, "KV init filed!\r\n");
    }
    colink_usr_cfg_init();

    //6.init system parameter
    sysparam_integrity_check_all();

    //7.rf preprocess,img cal
    wifi_rf_calibration();

    //8.Init wifi stack.
    wifi_init();
    wlib_pvtcmd_output_cb_set(ln_at_vprintf);

    //9.Init lwip stack.
    lwip_tcpip_init();
	if ( OTA_ERR_NONE != ota_port_init()) {
        LOG(LOG_LVL_ERROR, "ota port failed!\r\n");
    }

    //10.Creat usr app task.
    creat_usr_app_task();

    OS_ThreadStartScheduler();

    return 0;
}

// ----------------------------------------------------------------------------

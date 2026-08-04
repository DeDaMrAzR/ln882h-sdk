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
#include "ln_utils.h"
#include "ln_misc.h"
#include "ln_nvds.h"
#include "ln_kv_api.h"
#include "ln_at.h"
#include "flash_partition_table.h"

#include "ln_ble_app_kv.h"
#include "usr_app.h"
#include "ln_ble_app_default_cfg.h"

#include "utils/power_mgmt/ln_pm.h"
#include "utils/reboot_trace/reboot_trace.h"

#include "hal/hal_rtc.h"
#include "hal/hal_ext.h"
#include "hal/hal_misc.h"


static uint8_t frozen_flag        = 0;
static uint8_t rtc_wakeup_flag    = 0;
static uint8_t ext_io_wakeup_flag = 0;
void RTC_IRQHandler()
{
   hal_rtc_clr_it_flag(RTC_BASE,RTC_IT_FLAG_ACTIVE);
   hal_rtc_clr_it_flag(RTC_BASE,RTC_IT_FLAG_ACTIVE);
   hal_rtc_clr_it_flag(RTC_BASE,RTC_IT_FLAG_ACTIVE);
   hal_rtc_clr_it_flag(RTC_BASE,RTC_IT_FLAG_ACTIVE);
   rtc_wakeup_flag = 1;
}
void EXT_IRQHandler()
{
    for(int i = EXT_INT_SENSE_0_IT_FLAG; i <= EXT_INT_SENSE_7_IT_FLAG; i ++){
        hal_ext_clr_it_flag(i);
    }
    ext_io_wakeup_flag = 1;
}

int main (int argc, char* argv[])
{
    LN_UNUSED(argc);
    LN_UNUSED(argv);
   
    ln_get_wakeup_flag(&frozen_flag,&rtc_wakeup_flag,&ext_io_wakeup_flag);
    hal_misc_reset_all();
    if(frozen_flag == 1){
        //获取唤醒标志位
        //rtc_wakeup_flag
        //ext_io_wakeup_flag
    }else{
        if(ln_pm_is_wakeup_from_fozen()){
            //从frozen唤醒的，保存flag然后复位
            if(hal_rtc_get_it_flag(RTC_BASE,RTC_IT_FLAG_ACTIVE)){
                rtc_wakeup_flag = 1;
            }
            
            for(int i = EXT_INT_SENSE_0_IT_FLAG; i <= EXT_INT_SENSE_7_IT_FLAG; i ++){
                if(hal_ext_get_it_flag(i))
                    ext_io_wakeup_flag = 1;
            }
            ln_set_wakeup_flag(1,rtc_wakeup_flag,ext_io_wakeup_flag);
            hal_misc_reset_all();
        }else{
            //正常上电
        }
    }
    


    //0. check reboot cause
    ln_chip_get_reboot_cause();

    //1.sys clock,interrupt
    SetSysClock();
    set_interrupt_priority();
    switch_global_interrupt(HAL_ENABLE);
    ln_runtime_measure_init();

    //2. register os heap mem
    OS_DefineHeapRegions();

    //3.init log&AT
    log_init();
    if (LN_AT_ERR_NONE != ln_at_init()) {
        LOG(LOG_LVL_ERROR, "ln at init fail.\r\n");
        return -1;
    }

    //4.cm backtrace
    cm_backtrace_init("combo_mcu_basic_example", "hw", "sw");
    LOG(LOG_LVL_INFO, "------  combo_mcu_basic_example  ------\r\n");
    
    if(frozen_flag == 1){
        LOG(LOG_LVL_INFO, "------wakeup from frozen\r\n");
    
    }else{
        LOG(LOG_LVL_INFO, "------normal power up\r\n");
    
    }
    
    if(rtc_wakeup_flag == 1){
        LOG(LOG_LVL_INFO,"------wakeup from rtc\r\n");
    }
    
    if(ext_io_wakeup_flag == 1){
        LOG(LOG_LVL_INFO, "------wakeup from ext io\r\n");
    }

    //5. init NVDS&KV
    if (NVDS_ERR_OK != ln_nvds_init(NVDS_SPACE_OFFSET)) {
        LOG(LOG_LVL_ERROR, "NVDS init filed!\r\n");
    }

    if (KV_ERR_NONE != ln_kv_port_init(KV_SPACE_OFFSET, (KV_SPACE_OFFSET + KV_SPACE_SIZE))) {
        LOG(LOG_LVL_ERROR, "KV init filed!\r\n");
    }

    //6.init system parameter
    sysparam_integrity_check_all();

    //7.rf preprocess,img cal
    wifi_rf_calibration();

    //8.Init wifi stack.
    wifi_init();
    wlib_pvtcmd_output_cb_set(ln_at_vprintf);

    //9.Init lwip stack.
    lwip_tcpip_init();

    //10.Creat usr app task.
    creat_usr_app_task();

    OS_ThreadStartScheduler();

    return 0;
}

// ----------------------------------------------------------------------------

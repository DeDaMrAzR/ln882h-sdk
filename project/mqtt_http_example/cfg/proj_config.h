#ifndef _PROJ_CONFIG_H_
#define _PROJ_CONFIG_H_

#define DISABLE                                 (0)
#define ENABLE                                  (1)

#define __CONFIG_OS_KERNEL

/*
 * Clock settings section
 * Note:
 *      
 */
#define XTAL_CLOCK                              (40000000)
#define RCO_CLOCK                               (32000)
#define PLL_CLOCK                               (160000000)

//TODO: SystemCoreClock
#define SYSTEM_CLOCK                            (160000000)


/*
 * Module enable/disable control
 */
#define FLASH_XIP                             ENABLE
#define LN_ASSERT_EN                          ENABLE
#define HAL_ASSERT_EN                         ENABLE
#define PRINTF_OMIT                           DISABLE // when release software, set 1 to omit all printf logs
#define OS_TICK_COMPENSATE


//Check big and endian mode
#if defined ( __CC_ARM )
  #if defined (__BIG_ENDIAN)
    #error "Please set the compiler to little-endian mode"
  #endif
#elif defined ( __GNUC__ )
  #if (__BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__)
    #error "Please set the compiler to little-endian mode"
  #endif // __BYTE_ORDER__
#else
  #error "Unsupported compiler"
#endif

#ifndef LITTLE_ENDIAN
#define LITTLE_ENDIAN 1234
#endif

/*
 * flash image settings
 */
#define FLASH_IMAGE_VER_MAJOR       0
#define FLASH_IMAGE_VER_MINOR       1
#define SOC_CRP_FLAG                0

/*
 * Hardware config
 */
#define CFG_UART0_TX_BUF_SIZE      256
#define CFG_UART0_RX_BUF_SIZE      256
#define CFG_UART1_TX_BUF_SIZE      512
#define CFG_UART1_RX_BUF_SIZE      512
#define CFG_UART2_TX_BUF_SIZE      128
#define CFG_UART2_RX_BUF_SIZE      256

#define CFG_UART_BAUDRATE_LOG      921600
/* fw123b bench restore: match the log rate so the console and the log
 * share COM29 cleanly (product build keeps 9600). */
#define CFG_UART_BAUDRATE_CONSOLE  921600

/* UART1 (MCU link) mode: 0 = binary serial protocol (see app_proto.c,
 * product default); 1 = classic AT console (bench debug,
 * ln_at + full AT set). fw123 was accidentally built as the product
 * shape (AT=0) after proj_config.h reverted to HEAD - that is why AT
 * went silent, NOT a firmware/hardware fault. Bench build = 1. */
#define CFG_AT_CONSOLE_EN          1

/*
 * Application config: web provisioning / weather / AT.
 * See the project interface spec V1.0 under proj_ref/
 */
#define CFG_WEB_PORT                (80)
#define CFG_WEBCFG_TIMEOUT_S        (180)
#define CFG_WIFI_CONN_TIMEOUT_MS    (30000)
#define CFG_AP_SSID_PREFIX          "DUKA_"


#endif /* _PROJ_CONFIG_H_ */


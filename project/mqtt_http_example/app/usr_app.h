#ifndef __USR_APP_H__
#define __USR_APP_H__

#include <stdint.h>


#ifdef __cplusplus
extern "C" {
#endif


void creat_usr_app_task(void);

/**
 * @brief 取本机 WiFi STA MAC(由 chip UUID 确定性生成，与 wifi_init_sta 一致)。
 *        供 BLE 广播/0x0F 唯一标识/物模型 MAC 属性使用，任意时刻可调。
 */
void usr_app_wifi_mac_get(uint8_t mac[6]);

#ifdef __cplusplus
}
#endif

#endif /* __USR_APP_H__ */



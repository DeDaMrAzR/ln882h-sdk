#ifndef __APP_CONFIG_H__
#define __APP_CONFIG_H__

#include "app_types.h"

#ifdef __cplusplus
extern "C" {
#endif

int app_config_init(void);

int app_config_get_cred   (app_wifi_cred_t *out);
int app_config_set_cred   (const app_wifi_cred_t *in);
int app_config_clear_cred (void);
int app_config_has_cred   (uint8_t *yes);

int app_config_get_location(app_location_t *out);
int app_config_set_location(const app_location_t *in);
int app_config_clear_location(void);

int app_config_get_webcfg_timeout(uint32_t *sec);
int app_config_set_webcfg_timeout(uint32_t sec);

#ifdef __cplusplus
}
#endif

#endif /* __APP_CONFIG_H__ */

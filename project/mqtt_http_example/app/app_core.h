#ifndef __APP_CORE_H__
#define __APP_CORE_H__

#include "app_types.h"

#ifdef __cplusplus
extern "C" {
#endif

int app_core_init(void);
void app_core_task_entry(void *params);

int app_core_post(const app_msg_t *msg);
int app_core_post_simple(app_event_t id);

int app_core_get_ctx(app_ctx_t *out);
app_net_state_t app_core_get_state(void);

int app_core_set_net_state(app_net_state_t state);
int app_core_set_ip(const char *ip);
int app_core_set_cred(const app_wifi_cred_t *cred);

#ifdef __cplusplus
}
#endif

#endif /* __APP_CORE_H__ */

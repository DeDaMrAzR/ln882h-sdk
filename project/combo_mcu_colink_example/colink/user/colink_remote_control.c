#include "colink_plug_control.h"
#include "colink_mcu_driver_port.h"
#include "colink_remote_control.h"

#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "ln_misc.h"
#include "ln_utils.h"
#include "ln_kv_api.h"
#include "hal/hal_flash.h"
#include "usr_ctrl.h"


typedef struct
{
    uint16_t  id;
    uint16_t  len;
    void     *msg;
} colink_remote_msg_t;


COLINK_REMOTE_DRIVER_ADAPTER s_colinkRemoteDrvAdapter = {0};

COLINK_REMOTE_DRIVER_ADAPTER *colink_remote_get_info(void)
{
    return &s_colinkRemoteDrvAdapter;
}

static void colink_remote_ctl_task_entry(void *params)
{
    LN_UNUSED(params);
    colink_remote_msg_t msg = {0};
    COLINK_REMOTE_DRIVER_ADAPTER *p_remote_drv = colink_plug_get_info();
    int r_len = 0;

    while(1)
    {
        if(OS_OK == OS_QueueReceive(&s_colinkRemoteDrvAdapter.queue, (void *)&msg, OS_WAIT_FOREVER))
        {
            Log_i("msg id %d", msg.id);
            switch (msg.id)
            {
                case COLINK_REMOTE_MSG_SCAN_RPT:
                {
                    uint8_t *scan_data = (uint8_t *)msg.msg;
                    hexdump(LOG_LVL_INFO, "adv data: ", (void *)scan_data, msg.len);
                }
                    break;

                default:
                    break;
            }
            if(msg.msg)
                OS_Free(msg.msg);
        }
    }
}

void colink_remote_msg_send(uint16_t msg_id, void *msg, uint16_t length)
{
    colink_remote_msg_t s_msg;
    s_msg.id = msg_id;
    s_msg.len = length;
    if(length) {
        s_msg.msg = OS_Malloc(length);
        memcpy(s_msg.msg, msg, length);
    } else {
        s_msg.msg = NULL;
    }
    Log_i("colink_remote_msg_send");

    OS_QueueSend(&s_colinkRemoteDrvAdapter.queue, &s_msg, OS_WAIT_FOREVER);
}

void colink_remote_control_init(void)
{
    Log_i("colink_remote_control_init");
    memset(&s_colinkRemoteDrvAdapter, 0, sizeof(COLINK_REMOTE_DRIVER_ADAPTER));

    if(OS_OK != OS_QueueCreate(&s_colinkRemoteDrvAdapter.queue, 32, sizeof(colink_remote_msg_t)))
    {
        LN_ASSERT(1);
    }

    if(OS_OK != OS_ThreadCreate(&s_colinkRemoteDrvAdapter.thread, "ColinkRemote", colink_remote_ctl_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, 2 * 1024))
    {
        LN_ASSERT(1);
    }
}


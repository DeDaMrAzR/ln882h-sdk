#include "coolkit_light_smart.h"
#include "colink_light_control.h"
#include "colink_mcu_driver_port.h"
#include "colink_remote_control.h"
#include "colink_network.h"
#include "colink_profile.h"
#include "colink_json_parse.h"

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

static void colink_remote_light_ind(uint8_t en);


COLINK_REMOTE_DRIVER_ADAPTER *colink_remote_get_info(void)
{
    return &s_colinkRemoteDrvAdapter;
}

static uint8_t colink_remote_check_dev(remote_dev_t *rem_dev)
{
    COLINK_REMOTE_DRIVER_ADAPTER *p_remote_drv = colink_remote_get_info();

    for(int i=0;i<COLINK_REMOTE_DEV_MAX;i++) {
        if(p_remote_drv->remote[i].addr == rem_dev->addr
                    && p_remote_drv->remote[i].en == rem_dev->en
                    && p_remote_drv->remote[i].loc_ch == rem_dev->loc_ch
                    && p_remote_drv->remote[i].rem_ch == rem_dev->rem_ch)
            return 0;
    }

    return 1;
}

static uint8_t colink_remote_get_ch(remote_dev_t *rem_dev)
{
    COLINK_REMOTE_DRIVER_ADAPTER *p_remote_drv = colink_remote_get_info();
    uint8_t ch = 0;

    for(int i=0;i<COLINK_REMOTE_DEV_MAX;i++) {
        if(p_remote_drv->remote[i].addr == rem_dev->addr \
                    && p_remote_drv->remote[i].en == rem_dev->en) {
            if(0xff == rem_dev->rem_ch)
                ch = 0xff;
            else if(p_remote_drv->remote[i].rem_ch == rem_dev->rem_ch)
                ch = p_remote_drv->remote[i].loc_ch + 1;
        }
    }

    return ch;
}

static void colink_remote_plug_set(uint8_t op, uint8_t ch)
{
#if 1
    remote_ctl_evt_t evt;
    if(0xff == ch)
        evt.ch = 0;
    else
        evt.ch = ch;
    evt.op = op;

    //colink_plug_msg_send(COLINK_PLUG_BUTTON_PRESS, &evt, sizeof(remote_ctl_evt_t));
#else
    uint8_t on_off_val[MAX_PLUG_OUTLET_NUM+2] = {0};
    COLINK_PLUG_DRIVER_ADAPTER *plug_drv = colink_plug_get_info();

    if(0xff != ch)
        ch -= 1;

    for(int i=0;i<MAX_PLUG_OUTLET_NUM;i++) {
        on_off_val[i+2] = plug_drv->state[i].on_off;
        switch(op)
        {
            case COLINK_REMOTE_CTL_OFF:
                if(0xff == ch || i== ch)
                    on_off_val[i+2] = 0;
                break;
            case COLINK_REMOTE_CTL_ON:
                if(0xff == ch || i== ch)
                    on_off_val[i+2] = 1;
                break;
            case COLINK_REMOTE_CTL_TOGGLE:
                if(0xff == ch || i== ch)
                    on_off_val[i+2] = !on_off_val[i+2];
                break;
            default:
                break;
        }
    }
    //hexdump(LOG_LVL_INFO, (const char *)"on_off", on_off_val, 6);
    colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, on_off_val, sizeof(on_off_val));
#endif
}

static void colink_remote_cmd_parse_cbk(FrameContent *cmd)
{
    COLINK_REMOTE_DRIVER_ADAPTER *p_remote_drv = colink_remote_get_info();
    //COLINK_PLUG_DRIVER_ADAPTER *plug_drv = colink_plug_get_info();
    remote_dev_t dev;

    Log_i("type %d, version %d, count %d", cmd->type, cmd->version, cmd->count);
    Log_i("addr %0x, group %d, cmd %d", cmd->addr, cmd->group, cmd->cmd);
    Log_i("study_ch %d", p_remote_drv->study_ch);

    dev.en      = 1;
    dev.addr    = cmd->addr;
    dev.rem_ch  = cmd->param[1];
    dev.loc_ch  = p_remote_drv->study_ch ? p_remote_drv->study_ch-1 : 0;

    //学习模式
    if(p_remote_drv->study_ch) {
        if(0xff == dev.rem_ch)
            return ;
        //检查当前码值是否有效
        if(colink_remote_check_dev(&dev)) {
            uint8_t cur_dev_num = p_remote_drv->remote_dev_num;

            if(cur_dev_num < COLINK_REMOTE_DEV_MAX) {
                memcpy(&p_remote_drv->remote[cur_dev_num], &dev, sizeof(remote_dev_t));
                p_remote_drv->remote_dev_num = cur_dev_num+1;
            } else {
                memcpy(&p_remote_drv->remote[0], &p_remote_drv->remote[1], sizeof(remote_dev_t)*(COLINK_REMOTE_DEV_MAX-1));
                memcpy(&p_remote_drv->remote[COLINK_REMOTE_DEV_MAX-1], &dev, sizeof(remote_dev_t));
            }
            Log_i("add dev addr %0x, rem_ch %d, loc_ch %d", p_remote_drv->remote[cur_dev_num].addr, \
                                                            p_remote_drv->remote[cur_dev_num].rem_ch, \
                                                            p_remote_drv->remote[cur_dev_num].loc_ch);
            //ln_kv_set((const char *)DEVICE_COLINK_REMOTE_CTL, (void *)p_remote_drv->remote, sizeof(remote_dev_t)*COLINK_REMOTE_DEV_MAX);
        }
        p_remote_drv->study_ch = 0;
        colink_remote_light_ind(0);
        colink_remote_msg_send(COLINK_REMOTE_MSG_IND_APP, NULL, 0);
    } else {
        uint8_t ch = colink_remote_get_ch(&dev);
        uint32_t delay = (cmd->param[2]*5*60 + cmd->param[3])*1000;
        Log_i("op %d, ch %d, delay %d", cmd->param[0], ch, delay);

        if(ch) {
            if(delay) {
                p_remote_drv->delay_cfg.op = cmd->param[0];
                p_remote_drv->delay_cfg.ch = ch;
                OS_TimerChangePeriod(&p_remote_drv->delay_timer, delay);
            } else {
                colink_remote_plug_set(cmd->param[0], ch);
            }
        }
    }
    hexdump(LOG_LVL_INFO, (const char *)"param", cmd->param, 6);

}

static void colink_remote_light_ind(uint8_t en)
{
#if 0
    if(en){
        colink_light_set_mode(COLINK_LIGHT_MODE_AP_PAIR);
    } else {
        colink_light_set_conn_state();
    }
#endif
}

static void colink_remote_pair_timer_cbk(void *arg)
{
    Log_i("timeout");
    s_colinkRemoteDrvAdapter.study_ch = 0;
    colink_remote_light_ind(0);
}

static void colink_remote_delay_timer_cbk(void *arg)
{
    COLINK_REMOTE_DRIVER_ADAPTER *p = colink_remote_get_info();
    Log_i("timeout");
    colink_remote_plug_set(p->delay_cfg.op, p->delay_cfg.ch);
}


static void colink_remote_ctl_task_entry(void *params)
{
    LN_UNUSED(params);
    colink_remote_msg_t msg = {0};
    COLINK_REMOTE_DRIVER_ADAPTER *p_remote_drv = colink_remote_get_info();
    int r_len = 0;

    while(1)
    {
        if(OS_OK == OS_QueueReceive(&p_remote_drv->queue, (void *)&msg, OS_WAIT_FOREVER))
        {
            //Log_i("msg id %d", msg.id);
            switch (msg.id)
            {
                case COLINK_REMOTE_MSG_STUDY:
                {
                    uint8_t ch = ((uint8_t *)msg.msg)[0];
                    Log_i("COLINK_REMOTE_MSG_STUDY %d", ch);
                    //if(ch < colink_plug_get_info()->max_outlet) {
                    {
                        p_remote_drv->study_ch = (ch+1);
                        colink_remote_light_ind(1);
                        OS_TimerStart(&p_remote_drv->timer);
                    }
                }
                    break;

                case COLINK_REMOTE_MSG_SCAN_RPT:
                {
                    uint8_t *scan_data = (uint8_t *)msg.msg;
                    coolkitLightSmartCmdParse(scan_data, msg.len);
                    //Log_i("COLINK_REMOTE_MSG_SCAN_RPT %d", p_remote_drv->scam_data_count);
                    if(p_remote_drv->scam_data_count > 0)
                        p_remote_drv->scam_data_count--;
                    //hexdump(LOG_LVL_INFO, "adv data: ", (void *)scan_data, msg.len);
                }
                    break;

                case COLINK_REMOTE_MSG_IND_APP:
                {
                    if(DEVICE_ONLINE == colinkGetNetStatus())
                    {
                        char *remote = NULL;

                        colink_cmd_json_packet("remoteCtrlList", &remote);
                        if(remote) {
                            colinkSendUpdate(remote);
                            OS_Free(remote);
                        }
                    }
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

    if(!s_colinkRemoteDrvAdapter.queue.handle)
        return;
    s_msg.id = msg_id;
    s_msg.len = length;
    if(length) {
        s_msg.msg = OS_Malloc(length);
        memcpy(s_msg.msg, msg, length);
    } else {
        s_msg.msg = NULL;
    }
    //Log_i("colink_remote_msg_send");

    OS_QueueSend(&s_colinkRemoteDrvAdapter.queue, &s_msg, OS_WAIT_FOREVER);
}

void colink_remote_control_init(void)
{
    Log_i("colink_remote_control_init");
    size_t r_len = 0;
    memset(&s_colinkRemoteDrvAdapter, 0, sizeof(COLINK_REMOTE_DRIVER_ADAPTER));
#if 0
    if (ln_kv_has_key(DEVICE_COLINK_REMOTE_CTL)) {
        ln_kv_get((const char *)DEVICE_COLINK_REMOTE_CTL, (void *)(s_colinkRemoteDrvAdapter.remote), sizeof(remote_dev_t)*COLINK_REMOTE_DEV_MAX, &r_len);
        for(int i=0;i<COLINK_REMOTE_DEV_MAX;i++) {
            if(s_colinkRemoteDrvAdapter.remote[i].en)
                s_colinkRemoteDrvAdapter.remote_dev_num++;
        }
        Log_i("remote dev %d", s_colinkRemoteDrvAdapter.remote_dev_num);
    }

    coolkitLightSmartInit(colink_remote_cmd_parse_cbk);
#endif
    if(OS_OK != OS_QueueCreate(&s_colinkRemoteDrvAdapter.queue, COLINK_REMOTE_SCAN_DATA_QUE, sizeof(colink_remote_msg_t)))
    {
        LN_ASSERT(1);
    }

    if(OS_OK != OS_ThreadCreate(&s_colinkRemoteDrvAdapter.thread, "ColinkRemote", colink_remote_ctl_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, 2 * 1024))
    {
        LN_ASSERT(1);
    }

    if(OS_OK != OS_TimerCreate(&s_colinkRemoteDrvAdapter.timer, OS_TIMER_ONCE, colink_remote_pair_timer_cbk, NULL, 30*1000))
    {
        LN_ASSERT(1);
    }

    //遥控器延时控制
    if(OS_OK != OS_TimerCreate(&s_colinkRemoteDrvAdapter.delay_timer, OS_TIMER_ONCE, colink_remote_delay_timer_cbk, NULL, 5000))
    {
        LN_ASSERT(1);
    }
}


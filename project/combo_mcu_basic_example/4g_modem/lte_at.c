/******************************************************************************

*(C) Copyright 2024 EIGENCOMM International Ltd.

* All Rights Reserved

******************************************************************************
*  Filename:
*
*  Description:
*
*  History: Rev1.0   2024-01-02
*
*  Notes:
*
******************************************************************************/

#include "lte_at.h"
#include "lte_eth_api.h"
#include "sfdt.h"

static atUrcCb_Func atUrcCbFn[AT_CALLBACK_CNT] = {NULL};
static u8 atCbCnt = 0;

static OS_Queue_t atRxQueue;
static OS_Queue_t atMsgQueue;
static OS_Timer_t atTimer;


void registerAtCallback(atUrcCb_Func urcFn)
{
    if (atCbCnt >= (AT_CALLBACK_CNT)) {
        LOG(LOG_LVL_DEBUG,"at callback full\n");
        return;
    }
    atUrcCbFn[atCbCnt] = urcFn;
    atCbCnt++;
}

static void atCmdRepeatCb(void *p)
{    
    atMsg_t msg;
    atCmd_t *atCmdBuf = (atCmd_t *)p;
    if (atCmdBuf->hAtTmr&&atCmdBuf->repeat>0) {
        atCmdBuf->repeat--;
        //os_taskq_post_msg("at_task", 3, MODULE_AT_TX,atCmdBuf,0);
        msg.msgType = MODULE_AT_TX;
        msg.atCmd = (atCmd_t *)p;
        msg.len = 0;
        OS_QueueSend(&atMsgQueue, &msg, 0);
        
    }
    //sys_timeout_del(atCmdBuf->hAtTmr);
    OS_TimerDelete(atCmdBuf->hAtTmr);
    atCmdBuf->hAtTmr = NULL;
}


static int atCmdAndWaitResponse(atCmd_t * at)
{
    atMsg_t msg;
    int ret = 0;
    char *cmd       = at->cmd;
    char *expect  = at->expect;
    //os_q_flush(&atRxQueue);
    memset(&msg, 0, sizeof(atMsg_t));
    while(OS_QueueReceive(&atRxQueue, &msg, 0) == OS_OK);

    SFDT_masterSendAt(cmd,strlen(cmd));
    LOG(LOG_LVL_DEBUG,"Send AT:%s\n",cmd);
    //if(os_q_pend(&atRxQueue,at->timeout,&msg)!= OS_NO_ERR) {
    memset(&msg, 0, sizeof(atMsg_t));
    if(OS_QueueReceive(&atRxQueue,&msg,at->timeout)!= OS_OK) {
        LOG(LOG_LVL_DEBUG,"AT %s response timeout\n",cmd);
        ret = -1;
    }
    else{
        at->response = (char *)msg.atCmd;
        if(strstr(at->response,expect) == NULL) {
            ret = -1;
        }
    }
    if( ret == 0 ) {
        at->repeat = 0;
        if(at->hAtTmr){
            // sys_timeout_del(at->hAtTmr);
            // at->hAtTmr = NULL;
            OS_TimerDelete(at->hAtTmr);
            at->hAtTmr = NULL;
        }
        // LOG(LOG_LVL_DEBUG,"%s response OK\n",cmd);
    }
    else {
        if(at->repeat>0 && at->interval>=100) {
            if(at->hAtTmr == NULL){
                OS_TimerCreate(&atTimer, OS_TIMER_PERIODIC,
                         atCmdRepeatCb, at, at->interval);
                at->hAtTmr = &atTimer;
                OS_TimerStart(&atTimer);
            }
            //at->hAtTmr = sys_timeout_add(at, atCmdRepeatCb, at->interval);
        }
        LOG(LOG_LVL_DEBUG,"%s response mismatch\n",cmd);
    }
    return ret;
}



/**
 * @brief 非阻塞向AT任务发送命令
 *
 * @param cmd AT命令
 * @param expect 期望AT的回复
 * @param repeat AT重复发送次数,当响应信息与期望一致时停止
 * @param interval AT重复发送间隔，repeat大于1才有效，并且要间隔值大于等于100，单位1ms
 *
 * @return 错误码
 */
int atCmdInput(char *cmd, char * expect,int repeat,int interval,atRespCb_Func cb)
{
    atMsg_t msg;
    int cmdLen = strlen(cmd)+2;
    int respLen = strlen(expect)+2;
    atCmd_t *atCmdBuf  = OS_Malloc(sizeof(atCmd_t)+cmdLen+respLen);
	memset(atCmdBuf,0,(sizeof(atCmd_t)+cmdLen+respLen));
    atCmdBuf->cmd      = (u8 *)atCmdBuf+sizeof(atCmd_t);
    atCmdBuf->expect   = atCmdBuf->cmd+cmdLen;
    memcpy(atCmdBuf->cmd,cmd,cmdLen-2);
    if(atCmdBuf->cmd[0] == 'A' && atCmdBuf->cmd[1] == 'T') {
        if(!(atCmdBuf->cmd[cmdLen-3] == '\r' || atCmdBuf->cmd[cmdLen-4] == '\r'))
            atCmdBuf->cmd[cmdLen-2] = '\r';
    }
    memcpy(atCmdBuf->expect,expect,respLen-2);
    atCmdBuf->timeout  = 1000;//单位10ms
    atCmdBuf->repeat   = repeat;
    atCmdBuf->interval = interval;
    atCmdBuf->hAtTmr   = NULL;
    atCmdBuf->respCb   = cb;
    atCmdBuf->response = 0;
    if(repeat<1) {
        atCmdBuf->repeat = 1;
    }
    if(interval < 100) {
        atCmdBuf->interval = 100;
    }
    atCmdBuf->repeat--;
    //int ret = os_taskq_post_msg("at_task", 3, MODULE_AT_TX,atCmdBuf,0);
    msg.msgType = MODULE_AT_TX;
    msg.atCmd = (atCmd_t *)atCmdBuf;
    msg.len = 0;
    int ret = OS_QueueSend(&atMsgQueue, &msg, 0);
    return ret;
}


void atRecvMsgPost(u8 *pData, u32 len)
{
    atMsg_t msg;
    //os_taskq_post_msg("at_task", 3, MODULE_AT_RX,pData,len);
    msg.msgType = MODULE_AT_RX;
    msg.atCmd = (atCmd_t *)pData;
    msg.len = len;
    OS_QueueSend(&atMsgQueue, &msg, 0);
    OS_QueueSend(&atRxQueue , &msg, 0);

    //os_q_post(&atRxQueue, &pData);
}


void at_task(void *p_arg)
{
    atMsg_t msg;
    int ret;
    LOG(LOG_LVL_DEBUG,"at_task start\n");
    OS_QueueCreate(&atMsgQueue,10,sizeof(atMsg_t));
    OS_QueueCreate(&atRxQueue ,10,sizeof(atMsg_t));
    
    while (1) {
        ret = OS_QueueReceive(&atMsgQueue, &msg,OS_WAIT_FOREVER);
        if (ret != OS_OK) {
            continue;
        }
        if(msg.msgType == MODULE_AT_TX) {
            atCmd_t *at = (atCmd_t *)msg.atCmd;
            ret = atCmdAndWaitResponse(at);
             if (at->respCb) {
                at->respCb(at->cmd,at->response,ret);
            }
            if(at->repeat==0){
                LOG(LOG_LVL_DEBUG,"at cmd free\n");
                OS_Free(at);
            }
        }
        else if(msg.msgType == MODULE_AT_RX){
            char *buf = (char *)msg.atCmd;
            LOG(LOG_LVL_DEBUG,"at RX len:%d,%s\n",msg.len,buf);
            for(int i = 0; i < atCbCnt; i++) {
                if (atUrcCbFn[i]) {
                    atUrcCbFn[i](buf);
                }
            }
            SFDT_freeFrameBuffer((char *)msg.atCmd);
        }
    }
}


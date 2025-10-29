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

static uint8_t lteNetworkStatus = LTE_NET_UNREG;
static uint8_t lteNetBindStatus = LTE_NET_UNBIND;

typedef struct
{
    char *cmd;
    char *expect;
    int repeat;
    int interval;
    uint16_t match;
    uint16_t mismatch;
} atChat_t;

enum
{
    AT_ECRST = 1,
    AT_E0,
    AT_ECNETCFG_Q,
    AT_ECNETCFG_S,
    AT_ECPCFG,
    AT_ECURC,
    AT_COLP,
    AT_CEREG_S,
    AT_W,
    AT_CEREG_Q,
    AT_ECNETDEVCTL,
    AT_CIREG_Q,
};

static const atChat_t atInitChatList[] = {
    [AT_ECRST] = {"AT+ECRST", "OK", 1, 0, AT_E0, AT_E0},
    [AT_E0] = {"AT+XJCFG=netPortBaudRate,1000000", "OK", 20, 1000, AT_ECNETCFG_Q},
    //[AT_E0] = {"AT+IPR?", "OK", 20, 1000, AT_ECNETCFG_Q},
    [AT_ECNETCFG_Q] = {"AT+ECNETCFG?", "+ECNETCFG: \"nat\",1", 1, 0, AT_CEREG_Q, AT_ECNETCFG_S},
    [AT_ECNETCFG_S] = {"AT+ECNETCFG=\"nat\",1,\"192.168.10.2\",\"192.168.10.1\",\"255.255.255.0\"", "OK", 3, 500, AT_ECPCFG},
    [AT_ECPCFG] = {"AT+ECPCFG=\"usbCtrl\",1", "OK", 3, 1000, AT_CEREG_S},
    // [AT_ECURC]          ={"AT+ECURC=\"RING\",1;+ECURC=\"NO CARRIER\",1","OK",3,300,AT_COLP},
    // [AT_COLP]           ={"AT+COLP=1"   ,"OK",3,300,AT_CEREG_S},
    [AT_CEREG_S] = {"AT+CEREG=1", "OK", 3, 300, AT_W},
    [AT_W] = {"AT&W", "OK", 3, 300, AT_ECRST},
    [AT_CEREG_Q] = {"AT+CEREG?", "+CEREG: 1,1", 120, 1000, AT_ECNETDEVCTL},
    [AT_ECNETDEVCTL] = {"AT+ECNETDEVCTL=2,1,1", "OK", 1, 0, AT_CIREG_Q},
    [AT_CIREG_Q] = {"AT+CIREG?", "+CIREG: 2,1,5", 15, 1000},
};

uint8_t getLteNetworkStatus(void)
{
    if (lteNetworkStatus == LTE_NET_REG && lteNetBindStatus == LTE_NET_BIND)
        return 1;
    else
        return 0;
}

static void phoneAtUrcCallback(char *urc)
{
    uint32_t status = 0, status1 = 0;
    if (strstr(urc, "+CEREG:") != NULL)
    {
        if (strlen(urc) < 15)
        {
            if (sscanf(urc, "\r\n+CEREG: %d*s", &status) == 1)
            {
                if (status == 1 || status == 5)
                {
                    lteNetworkStatus = LTE_NET_REG;
                }
                else
                {
                    lteNetworkStatus = LTE_NET_UNREG;
                }
            }
        }
        LOG(LOG_LVL_DEBUG, "GET CEREG\n");
    }
}

static void modemInitCfgCb(char *cmd, char *resp, uint8_t status)
{
    uint16_t id, nextId;
    uint32_t cnt = sizeof(atInitChatList) / sizeof(atInitChatList[0]);
    for (id = AT_ECRST; id < cnt; id++)
    {
        if (strstr(cmd, atInitChatList[id].cmd) != NULL)
        {
            if (status == 0)
            {
                nextId = atInitChatList[id].match;
                switch (id)
                {
					case AT_CIREG_Q:
						lteNetBindStatus = LTE_NET_BIND;
						break;
                    case AT_E0:
						//hal_uart_baudrate_set(UART2_BASE,1000000);
						break;
                }
            }
            else
            {
				if(AT_CIREG_Q == id)
					lteNetBindStatus = LTE_NET_BIND;
                nextId = atInitChatList[id].mismatch;
				
            }
            if (nextId)
                atCmdInput(atInitChatList[nextId].cmd, atInitChatList[nextId].expect, atInitChatList[nextId].repeat, atInitChatList[nextId].interval, modemInitCfgCb);
            break;
        }
    }
}

static void modemInitResetCb(char *cmd, char *resp, uint8_t status)
{
    if (status == 0)
    {
        atCmdInput("AT+ECRST", "OK", 1, 1000, modemInitCfgCb);
    }
}

void lte_eth_start(void)
{
    registerAtCallback(phoneAtUrcCallback);
    atCmdInput("ATE0", "OK", 20, 1000, modemInitResetCb); // 关回显，同时检测模组AT是否通畅
}

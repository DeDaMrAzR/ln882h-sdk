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
#ifndef _UART_LTE_MODULE_H_
#define _UART_LTE_MODULE_H_
#include "ln882h.h"
#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"

#define u16 uint16_t
#define u8 uint8_t
#define u32 uint32_t

enum
{
    MODULE_AT_RX = 1,
    MODULE_AT_TX = 2,
};

#define AT_CALLBACK_CNT 4

typedef void (*atRespCb_Func)(char *, char *, u8);
typedef void (*atUrcCb_Func)(char *);

typedef struct
{
    char *cmd;
    char *expect;
    char *response;
    int timeout;
    int repeat;
    int interval;
    atRespCb_Func respCb;
    u32 hAtTmr;
} atCmd_t;

typedef struct
{
    char taskName[16];
    char msgType;
    atCmd_t *atCmd;
    uint16_t len;
} atMsg_t;

int atCmdInput(char *cmd, char *expect, int repeat, int interval, atRespCb_Func cb);
void registerAtCallback(atUrcCb_Func urcFn);

#endif /*_UART_LTE_MODULE_H_*/

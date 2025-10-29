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
#ifndef __SFDT_H__
#define __SFDT_H__


/*
  SFDT connection:

  +----------------+                              +----------------+
  |                |                              |                |
  |    +-----------|                              |-----------+    |
  |    |MCU master |                              |  718 slave|    |
  |    |           |                              |           |    |
  |    |       MRDY|----------------------------->|MRDY       |    |
  |    |           |                              |           |    |
  |    |       SRDY|<-----------------------------|SRDY       |    |
  |    |           |                              |           |    |
  |    |           |                              |           |    |
  |    |           |                              |           |    |
  |    |       TX  |----------------------------->|RX         |    |
  |    |           |                              |           |    |
  |    |       RX  |<-----------------------------|TX         |    |
  |    |           |                              |           |    |
  |    +-----------|                              |-----------+    |
  |                |                              |                |
  |             GND|<---------------------------->|GND             |
  |                |                              |                |
  +----------------+                              +----------------+
*/


/*----------------------------------------------------------------------------*
 *                    INCLUDES                                                *
 *----------------------------------------------------------------------------*/

#ifdef __cplusplus
extern "C" {
#endif
#define u16 uint16_t
#define u8 uint8_t
#define u32 uint32_t

/*----------------------------------------------------------------------------*
 *                    MACROS                                                  *
 *----------------------------------------------------------------------------*/
#define LTE_MODULE_UART_TX_PORT         IO_PORTA_15
#define LTE_MODULE_UART_RX_PORT         IO_PORTA_14


#define SFDT_MASTER_SRDY_PORT           GPIOB_BASE
#define SFDT_MASTER_MRDY_PORT           GPIOB_BASE
#define SFDT_MASTER_SRDY_PIN            GPIO_PIN_6
#define SFDT_MASTER_MRDY_PIN            GPIO_PIN_7

#define SFDT_FRAME_HEADER_SIZE           sizeof(SFDTFrameHeader_t)
#define SFDT_FRAME_MTU                   1600    // includes 4 bytes SFDT_FRAME_HEADER_SIZE


/*----------------------------------------------------------------------------*
 *                   DATA TYPE DEFINITION                                     *
 *----------------------------------------------------------------------------*/

/** \brief List of SFDT flow control options */
typedef enum
{
    SFDT_FLOW_CONTROL_XON,      /**< permit to send */
    SFDT_FLOW_CONTROL_XOFF      /**< shall not send */
} SFDTFlowControl_e;


typedef enum
{
    SFDT_PKG_TYPE_ETH,
    SFDT_PKG_TYPE_AT      
} SFDTPkgType_e;

typedef union
{
    u8 bytes[4];
    struct
    {
        u32 payLoadLen:       12;
        u32 seqNo:             4; // for debug purpose
        u32 flowControl:       1; // flow control
        u32 bContinue:         1; // is this frame the last one?
        u32 type:              2;
        u32 resv:              4;
        u32 checkSum:          8; // XOR of Frame head byte0-2
    } field;
} SFDTFrameHeader_t;

typedef struct
{
    u32 payLoadLen;
    u8* payLoadPtr;
    u8 flowControl;
} lteUartTxMsg_t;

typedef struct
{
    u8 val;
} lteUartRxMsg_t;

typedef struct
{
    u32 payLoadLen;
    u8* payLoadPtr;
} lteRxMsg_t;

struct lte_module_pkg {
    u8 *data;
    u32 data_len;
};
/*----------------------------------------------------------------------------*
 *                    GLOBAL FUNCTIONS DECLEARATION                           *
 *----------------------------------------------------------------------------*/

int SFDT_masterInit(void);
void *SFDT_mallocFrameBuffer(u32 size);
void SFDT_freeFrameBuffer(u8 *payLoadPtr);

void SFDT_masterSend(u8* payLoadPtr, u32 payLoadLen, u8 flowControl);
int SFDT_masterReceive(u8** reportData, u32* reportLen, u32* flag);
void SFDT_masterSendAt(u8* payLoadPtr, u32 payLoadLen);

void SFDT_ethernetStart(void);
int SFDT_ethernetCheck(u8 *rxBuf);

#ifdef __cplusplus
}
#endif
#endif


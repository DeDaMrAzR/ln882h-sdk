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

/*----------------------------------------------------------------------------*
 *                    INCLUDES                                                *
 *----------------------------------------------------------------------------*/

#include "lte_at.h"
#include "sfdt.h"
#include "hal/hal_gpio.h"
#include "serial.h"
#include "netif/ethernetif.h"
/*----------------------------------------------------------------------------*
 *                    MACROS                                                  *
 *----------------------------------------------------------------------------*/

/*----------------------------------------------------------------------------*
 *                    DATA TYPE DEFINITION                                    *
 *----------------------------------------------------------------------------*/



/*----------------------------------------------------------------------------*
 *                      GLOBAL VARIABLES                                      *
 *----------------------------------------------------------------------------*/
static u8 uart_cbuf[2048] __attribute__((aligned(4)));
//static const uart_bus_t *uart_bus = NULL;
static OS_Semaphore_t sync_sem;
static OS_Semaphore_t tx_cnt_sem;
static OS_Semaphore_t ethActive_sem;
static OS_Queue_t lteUartTxQueue;
static OS_Queue_t lteUartRxQueue;
static OS_Queue_t lteRxQueue;


static u8 gu8EthStatus=0;
static volatile  u8 gu8enterSleep=0;
static volatile  uint32_t gu32rx_cnt=0;
static u8 gu8MrdyState=0;

static Serial_t m_lte_serial;


/*----------------------------------------------------------------------------*
 *                      PRIVATE FUNCTION DECLEARATION                         *
 *----------------------------------------------------------------------------*/
static int SFDT_masterHwInit(void);
static void SFDT_pullMrdyLow(void);
static void SFDT_pullMrdyHigh(void);
static void io_ext_interrupt_switch(u8 index, u8 port, u8 trigger_mode);
/*----------------------------------------------------------------------------*
 *                      PRIVATE FUNCTIONS                                     *
 *----------------------------------------------------------------------------*/
static void SFDT_pullMrdyLow(void)
{
    // LOG(LOG_LVL_DEBUG,"L\n");
    gu8MrdyState = 0;
    //gpio_set_output_value(SFDT_MASTER_MRDY_GPIO, 0);
    hal_gpio_pin_reset(SFDT_MASTER_MRDY_PORT, SFDT_MASTER_MRDY_PIN);
}

static void SFDT_pullMrdyHigh(void)
{
    // LOG(LOG_LVL_DEBUG,"H\n");
    gu8MrdyState = 1;
    //gpio_set_output_value(SFDT_MASTER_MRDY_GPIO, 1);
    hal_gpio_pin_set(SFDT_MASTER_MRDY_PORT, SFDT_MASTER_MRDY_PIN);
}

static u8 SFDT_readMasterSrdy(void)
{
   int value = hal_gpio_pin_read(SFDT_MASTER_SRDY_PORT, SFDT_MASTER_SRDY_PIN);
   return value;
}

static u8 SFDT_readMasterMrdy(void)
{
   return gu8MrdyState;
}

/*----------------------------------------------------------------------------*
 *                      GLOBAL FUNCTIONS                                      *
 *----------------------------------------------------------------------------*/
void *SFDT_mallocFrameBuffer(uint32_t size)
{
    if(size > (SFDT_FRAME_MTU - SFDT_FRAME_HEADER_SIZE))
    {
        return NULL;
    }

    void* ptr = OS_Malloc(size + SFDT_FRAME_HEADER_SIZE);

    if(ptr != NULL)
    {
        return ptr + SFDT_FRAME_HEADER_SIZE;
    }
    else
    {
        return ptr;
    }
}

void SFDT_freeFrameBuffer(u8 *payLoadPtr)
{
   OS_Free(payLoadPtr - SFDT_FRAME_HEADER_SIZE);
}

static void SFDT_MASTER_SRDY_IRQ_ISR(u8 index)
{
    // LOG(LOG_LVL_DEBUG,"SFDT_MASTER_SRDY_IRQ_ISR");
    if(gu8enterSleep)
    {
        //os_taskq_post_msg("lteUartTxTask", 3,0,0,0);//仅唤醒TX task
        lteUartTxMsg_t msg;
        msg.payLoadLen = 0;
        msg.payLoadPtr = NULL;
        msg.flowControl = 0;
        OS_QueueSend(&lteUartTxQueue, &msg, OS_WAIT_FOREVER);
        //os_sem_post(&tx_cnt_sem);
        OS_SemaphoreRelease(&tx_cnt_sem);
    }
    //os_sem_post(&sync_sem);
    OS_SemaphoreRelease(&sync_sem);
}

u8 SFDT_csum(SFDTFrameHeader_t* header)
{
    uint32_t csum = header->bytes[0] + header->bytes[1] + header->bytes[2];
    return (u8)((csum >> 8) ^ csum ^ 0x3);
}


void SFDT_masterSend(u8* payLoadPtr, uint32_t payLoadLen, u8 flowControl)
{
    //os_taskq_post_msg("lteUartTxTask", 3,payLoadLen,payLoadPtr,flowControl);
    lteUartTxMsg_t msg;
    msg.payLoadLen = payLoadLen;
    msg.payLoadPtr = payLoadPtr;
    msg.flowControl = flowControl;
	LOG(LOG_LVL_DEBUG,".send  lteUartTxQueue.\r\n");
    OS_QueueSend(&lteUartTxQueue, &msg, OS_WAIT_FOREVER);
	LOG(LOG_LVL_DEBUG,".send  lteUartTxQueue end.\r\n");
    //os_sem_post(&tx_cnt_sem);
    OS_SemaphoreRelease(&tx_cnt_sem);
}


void SFDT_masterSendAt(u8* payLoadPtr, uint32_t payLoadLen)
{
    u8* txBuffer = NULL;
    txBuffer = SFDT_mallocFrameBuffer(payLoadLen);
    if(txBuffer)
    {
        memcpy(txBuffer,payLoadPtr,payLoadLen);
        SFDT_masterSend(txBuffer,payLoadLen,SFDT_FLOW_CONTROL_XON|0x2);
    }
}


void SFDT_ethernetStart(void)
{
    uint32_t txNum = 12;
    u8 SPIC_Req[12] = {0x53,0x50,0x49,0x43,0x02,0x04,0x0C,0x00,0x00,0x00,0x00,0x00};
    u8* txBuffer = SFDT_mallocFrameBuffer(txNum);
    if(txBuffer)
    {
        memcpy(txBuffer,SPIC_Req,12);
        //os_sem_set(&ethActive_sem,0);
        while(OS_SemaphoreWait(&ethActive_sem,0)==OS_OK);
        SFDT_masterSend(txBuffer, txNum, SFDT_FLOW_CONTROL_XON);
        //OS_SemaphoreWait(&ethActive_sem,0);
        OS_SemaphoreWait(&ethActive_sem,0);
    }
}


int SFDT_ethernetCheck(u8 *rxBuf)
{
    u8 cmp[6] = {0x53,0x50,0x49,0x43,0x01,0x80};
    for (int i = 0; i < 6; i++)
    {
        if(cmp[i] != rxBuf[i])
            return 0;
    }
    return 1;
}


void SFDT_masterMrdySrdyInit(void)
{
    // os_sem_create(&sync_sem,0);
    // os_sem_create(&tx_cnt_sem,0);
    OS_SemaphoreCreate(&sync_sem,0,10);
    OS_SemaphoreCreate(&tx_cnt_sem,0,10);

    //如果支持低功耗，SRDY需要具有下边沿唤醒功能
    hal_gpio_pin_it_cfg(SFDT_MASTER_SRDY_PORT, SFDT_MASTER_SRDY_PIN,GPIO_INT_RISING);
    hal_gpio_pin_it_en(SFDT_MASTER_SRDY_PORT, SFDT_MASTER_SRDY_PIN,HAL_ENABLE);

    // set_io_ext_interrupt_cbfun(SFDT_MASTER_SRDY_IRQ_ISR);
    // io_ext_interrupt_init(0, SFDT_MASTER_SRDY_GPIO, 0);//上边沿中断
    // gpio_set_pull_up(SFDT_MASTER_SRDY_GPIO, 0);
    // gpio_set_pull_down(SFDT_MASTER_SRDY_GPIO, 0);

    //如果支持低功耗，MRDY需要具有休眠保持输出功能
    // uint32_t gpio = SFDT_MASTER_MRDY_GPIO;
    // gpio_set_pull_down(gpio, 0);
    // gpio_set_pull_up(gpio, 0);
    // gpio_set_output_value(gpio, 0);
    // gpio_set_die(gpio, 1);
    // gpio_set_hd(gpio, 0);
    // gpio_set_hd0(gpio, 0);
    // gpio_set_direction(gpio, 0);
    // gpio_set_output_value(gpio, 0);
    hal_gpio_pin_reset(SFDT_MASTER_MRDY_PORT, SFDT_MASTER_MRDY_PIN);
    hal_gpio_pin_direction_set(SFDT_MASTER_MRDY_PORT, SFDT_MASTER_MRDY_PIN,GPIO_OUTPUT);
}


static void io_ext_interrupt_switch(u8 index, u8 port, u8 trigger_mode)
{
    // if (port > IO_PORT_MAX) {
    //     return;
    // }
    // if (trigger_mode) {
    //     JL_MCPWM->FPIN_CON &= ~BIT(16 + index);//下降沿触发
    // } else {
    //     JL_MCPWM->FPIN_CON |=  BIT(16 + index);//上升沿触发
    // }
    hal_gpio_pin_it_cfg(SFDT_MASTER_SRDY_PORT, SFDT_MASTER_SRDY_PIN,trigger_mode==1?GPIO_INT_FALLING:GPIO_INT_RISING);
}
volatile uint8_t uart_parse_flag = 0;
static void uart_isr_hook(void *arg)
{
	if(uart_parse_flag == 1) return;
    //if (status != UT_TX) 
    {
        //os_taskq_post_msg("lteUartRxTask", 1, 0x55);
        lteUartRxMsg_t msg;
        msg.val =0x55;
        OS_QueueSend(&lteUartRxQueue, &msg, 0);
    }
}

static void lteUartRxTask(void *arg)
{
    lteUartRxMsg_t msg;
    uint32_t rxPayLoadLen = 0;
    SFDTFrameHeader_t *header = NULL;
    //os_sem_create(&ethActive_sem,0);
    OS_SemaphoreCreate(&ethActive_sem,0,10);
    SFDT_pullMrdyLow();
    while (1)
    {
        memset(&msg, 0, sizeof(msg));
        int ret = OS_QueueReceive(&lteUartRxQueue, &msg, OS_WAIT_FOREVER);
        if (ret != OS_OK) {
            continue;
        }
        if(msg.val == 0x55)
        {
			uart_parse_flag = 1;
            gu32rx_cnt++;//用于低功耗监控
            u8 * pRxdata=OS_Malloc(SFDT_FRAME_MTU);
            uint32_t length = 0,last_length = 0;
            while(1)
            {
                length = serial_read(&m_lte_serial, pRxdata + last_length, SFDT_FRAME_MTU);
                if(length == 0 && last_length != 0)
                    break;
                last_length += length;
                OS_MsDelay(1);
            }
            //hexdump(LOG_LVL_INFO,"master rx data:",pRxdata,last_length);
            length = last_length;
			//uint32_t length = serial_read(&m_lte_serial, pRxdata, SFDT_FRAME_MTU);
            LOG(LOG_LVL_DEBUG,"master rx len:%d\n",length);
            if(length)
            {
                header = (SFDTFrameHeader_t *)pRxdata;
                if(SFDT_csum(header) == header->field.checkSum){
                    rxPayLoadLen = header->field.payLoadLen;
                    if((rxPayLoadLen + SFDT_FRAME_HEADER_SIZE) <= length){
                        if(header->field.type == SFDT_PKG_TYPE_AT){
                            // LOG(LOG_LVL_DEBUG,"AT\n");
                            if(length < SFDT_FRAME_MTU) pRxdata[length] = 0;
                            extern void atRecvMsgPost(u8 *pData, uint32_t len);
							LOG(LOG_LVL_DEBUG,".post recv msg.\r\n");
                            atRecvMsgPost(pRxdata+SFDT_FRAME_HEADER_SIZE,rxPayLoadLen);
							LOG(LOG_LVL_DEBUG,".post recv msg end.\r\n");
                        }else if(header->field.type == SFDT_PKG_TYPE_ETH){
                            // LOG(LOG_LVL_DEBUG,"ETH\n");
                            if(gu8EthStatus==0){
                               if(SFDT_ethernetCheck(pRxdata+SFDT_FRAME_HEADER_SIZE));{
                                   gu8EthStatus = 1;
									LOG(LOG_LVL_DEBUG,".release ethActive_sem.\r\n");
                                    OS_SemaphoreRelease(&ethActive_sem);
									LOG(LOG_LVL_DEBUG,".release ethActive_sem end.\r\n");
                               }
                               OS_Free(pRxdata);
                            }else{
                                //os_taskq_post_msg("lte_rx_task", 2,rxPayLoadLen,pRxdata+SFDT_FRAME_HEADER_SIZE);
                                lteRxMsg_t _msg;
                                _msg.payLoadLen = rxPayLoadLen;
                                _msg.payLoadPtr = pRxdata+SFDT_FRAME_HEADER_SIZE;
                                LOG(LOG_LVL_DEBUG,".send  lteRxQueue.\r\n");
                                OS_QueueSend(&lteRxQueue, &_msg, OS_WAIT_FOREVER);
                                LOG(LOG_LVL_DEBUG,".send  lteRxQueue end.\r\n");
                            }
                        }
                        else{
                            LOG(LOG_LVL_DEBUG,"Unknow frame type.\n");
                            OS_Free(pRxdata);
                        }    
                    }else{
                        LOG(LOG_LVL_DEBUG,"Frame length error.\n");
                        OS_Free(pRxdata);
                    }   
                }else{
                    OS_Free(pRxdata);
                    LOG(LOG_LVL_DEBUG,"master rx frame error\n");
                }
            }else{
                OS_Free(pRxdata);
            }
			
			while(OS_QueueReceive(&lteUartRxQueue,&msg, 0)==OS_OK){};
			uart_parse_flag = 0;
            if(SFDT_readMasterMrdy())
            {
                SFDT_pullMrdyLow();
                OS_MsDelay(1);//50us
            }
            SFDT_pullMrdyHigh();
            OS_MsDelay(1);//50us
            SFDT_pullMrdyLow();
        }
    }
}

static void lteUartTxTask(void *arg)
{
    uint32_t txNum = 0, txSeqNo = 0;
    SFDTFrameHeader_t *header = NULL;
    //int msg[4];
    lteUartTxMsg_t msg;
    int ret;
	uint32_t loopcnt = 150;
    while (1)
    {
lteUartTxTask01:
        loopcnt=150;//15秒超时
        do
        {
            ret=OS_SemaphoreWait(&tx_cnt_sem, 10);//100ms timeout
            if (ret == OS_OK)
                break;
            if(gu32rx_cnt)
            {
                gu32rx_cnt=0;
                goto lteUartTxTask01;
            }
            loopcnt--;
        }while(loopcnt);
        
        if (loopcnt == 0)//15秒串口没有收/发进入低功耗
        {
            SFDT_pullMrdyHigh();//拉高允许LTE模块进入低功耗
            while (1)
            {
                ret=OS_SemaphoreWait(&tx_cnt_sem, 10);//100ms timeout
                if (ret == OS_OK)
                    break;
                if(gu32rx_cnt)
                {
                    gu32rx_cnt=0;
                    goto lteUartTxTask01;
                }
                if( SFDT_readMasterSrdy())
                {//LTE模块已进入sleep，主控可以进入休眠
                    LOG(LOG_LVL_DEBUG,"enter sleep mode\n");
                    gu8enterSleep = 1;
                    io_ext_interrupt_switch(0, 0 ,1);//下边沿中断
                    OS_SemaphoreWait(&tx_cnt_sem, OS_WAIT_FOREVER);//osWaitForever
                    gu8enterSleep = 0;
                    io_ext_interrupt_switch(0, 0, 0);//上边沿中断
                    break;
                }
            }
        }
        SFDT_pullMrdyLow();
        //int ret = os_taskq_pend(NULL, msg, ARRAY_SIZE(msg));
        memset(&msg, 0, sizeof(lteUartTxMsg_t));
        int ret = OS_QueueReceive(&lteUartTxQueue, &msg, OS_WAIT_FOREVER);
        if (ret != OS_OK) {
            continue;
        }
        uint32_t payLoadLen = msg.payLoadLen;
        u8* payLoadPtr = (u8*)msg.payLoadPtr;
        u8 flowControl = msg.flowControl;
        if(payLoadLen)
        {
            if( SFDT_readMasterSrdy())
            {   
                LOG(LOG_LVL_DEBUG,"Wait for the lte modem to wake up\n");
                for(uint32_t i = 0; i < 3; i++)//不用死等，等30ms LTE模组的串口基本可以接收数据
                {
                    OS_MsDelay(1);//10ms
                    if( SFDT_readMasterSrdy()==0)
                        break;
                }
            }
            header = (SFDTFrameHeader_t *)(payLoadPtr - SFDT_FRAME_HEADER_SIZE);
            memset(header, 0, SFDT_FRAME_HEADER_SIZE);
            header->field.payLoadLen = payLoadLen;
            header->field.flowControl = flowControl&0x1;
            header->field.type = flowControl&0x2?SFDT_PKG_TYPE_AT:SFDT_PKG_TYPE_ETH;
            header->field.seqNo = txSeqNo++;
            header->field.bContinue = 0;
            header->field.checkSum = SFDT_csum(header);
            txNum = header->field.payLoadLen + SFDT_FRAME_HEADER_SIZE;
            //os_sem_set(&sync_sem,0);
            while(OS_SemaphoreWait(&sync_sem,0)==OS_OK);
            //uart_bus->write(header, txNum);//阻塞发送，串口需要使用DMA发送，确保一帧数据是连续的
            serial_write(&m_lte_serial, header, txNum);
            SFDT_freeFrameBuffer(payLoadPtr);
            OS_SemaphoreWait(&sync_sem,2);
        }
    }
}
extern void low_level_input(netif_idx_t nif_idx, uint8_t *data, uint16_t len);
static void lte_rx_task(void *p_arg)
{
    lteRxMsg_t msg;
    while (1) {
        //int ret = os_taskq_pend(NULL, msg, ARRAY_SIZE(msg));
        memset(&msg, 0, sizeof(lteRxMsg_t));
        int ret = OS_QueueReceive(&lteRxQueue, &msg, OS_WAIT_FOREVER);
        if (ret != OS_OK) {
            continue;
        }
        struct lte_module_pkg lte_pkg = {0};
        /* Read a received packet from the Ethernet buffers and send it to the lwIP for handling */
        lte_pkg.data_len = msg.payLoadLen;
        lte_pkg.data = (uint8_t*)msg.payLoadPtr;
        low_level_input(NETIF_IDX_LTE,lte_pkg.data, lte_pkg.data_len);
        OS_Free(lte_pkg.data-SFDT_FRAME_HEADER_SIZE);
   }
}

extern void netTest(void *arg);
extern void at_task(void *p_arg);

static volatile u8 uart_test_status = 0;
static u8 uart_test_idle_query(void)
{
    return uart_test_status;
}

static int SFDT_masterHwInit(void)
{
    serial_init(&m_lte_serial, SER_PORT_UART2, 1000000, uart_isr_hook);
	serial_write(&m_lte_serial, "test", 4);
}
static OS_Thread_t          lteUartRxTask_thread;
static OS_Thread_t          lteUartTxTask_thread;
static OS_Thread_t          atTask_thread;
static OS_Thread_t          letRxTask_thread;
#define TASK_STACK_SIZE     4*256 //Byte
int SFDT_masterInit(void)
{
    OS_QueueCreate(&lteUartTxQueue ,10,sizeof(lteUartTxMsg_t));
    OS_QueueCreate(&lteUartRxQueue ,1000,sizeof(lteUartRxMsg_t));
    OS_QueueCreate(&lteRxQueue     ,10,sizeof(lteRxMsg_t));
    
    if(OS_OK != OS_ThreadCreate(&lteUartRxTask_thread, "lteUartRxTask", lteUartRxTask, NULL, OS_PRIORITY_BELOW_NORMAL, TASK_STACK_SIZE)) {
        LN_ASSERT(1);
    }
    if(OS_OK != OS_ThreadCreate(&lteUartTxTask_thread, "lteUartTxTask", lteUartTxTask, NULL, OS_PRIORITY_BELOW_NORMAL, TASK_STACK_SIZE)) {
        LN_ASSERT(1);
    }
    if(OS_OK != OS_ThreadCreate(&atTask_thread       , "at_task"      , at_task, NULL, OS_PRIORITY_BELOW_NORMAL, TASK_STACK_SIZE * 10)) {
        LN_ASSERT(1);
    }
    if(OS_OK != OS_ThreadCreate(&letRxTask_thread    , "letRxTask_thread", lte_rx_task, NULL, OS_PRIORITY_BELOW_NORMAL, TASK_STACK_SIZE)) {
        LN_ASSERT(1);
    }
    
    SFDT_masterMrdySrdyInit();
    SFDT_masterHwInit();
    return 0;
}

OS_Queue_t* SFDT_getLteRxQueue(void)
{
    return &lteRxQueue;
}
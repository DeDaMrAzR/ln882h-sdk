/**
 ****************************************************************************************
 *
 * @file usr_ble_app.h
 *
 * @brief define  API.
 *
 *Copyright (C) 2021.Shanghai Lightning Semiconductor Ltd
 *
 *
 ****************************************************************************************
 */

#ifndef _LN_DEF_H_
#define _LN_DEF_H_

/**
 ****************************************************************************************
 * @addtogroup APP
 * 
 *
 * @brief define API.
 *
 * @{
 ****************************************************************************************
 */


/*
 * INCLUDE FILES
 ****************************************************************************************
 */

#include <stdint.h>
#include <stdbool.h>

#define CHAR_VAL_MAX_LEN    1024

enum trans_svc_att_idx
{
    DATA_TRANS_DECL_SVC = 0,
    DATA_TRANS_DECL_CHAR_RX,
    DATA_TRANS_DECL_CHAR_RX_VAL,
    DATA_TRANS_DECL_CHAR_TX,
    DATA_TRANS_DECL_CHAR_TX_VAL,
    DATA_TRANS_DECL_CHAR_TX_CCC,

    DATA_TRANS_IDX_MAX,
};

/*
 * DEFINES
 ****************************************************************************************
 */

#define LN_MALLOC_CHECK(cond)                                                        \
     do {                                                                            \
         if (!(cond)) {                                                              \
                LOG(LOG_LVL_ERROR, "malloc error  %s  %d \r\n",__FILE__ ,__LINE__);  \
         }                                                                           \
     } while(0) 

void ble_creat_usr_app_task(void);

#define BOLIAN_INTERFACE

#ifdef BOLIAN_INTERFACE
    typedef void (*dna_ble_sniffer_handler_t)(signed char rssi, const void *pdu, const unsigned short pdu_len);
    extern dna_ble_sniffer_handler_t g_dna_ble_sniffer_cb;
    extern uint8_t g_bt_chan_map;
    extern uint8_t g_bt_adv_stop_flag;
    int dna_ble_send_raw_packet(const unsigned char * pdu, unsigned char len);
    int dna_ble_set_channel(unsigned char chan_map);
#endif

#endif // _APP_GAP_H_

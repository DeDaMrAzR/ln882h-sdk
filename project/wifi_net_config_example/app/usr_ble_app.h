#ifndef _USR_BLE_APP_H_
#define _USR_BLE_APP_H_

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


void     ble_app_task_creat(void);
uint16_t ble_get_notify_handle(int index);
void     ble_trans_svr_notify_send(char *data, uint16_t data_len);

#endif // _USR_BLE_APP_H_

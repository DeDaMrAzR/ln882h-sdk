#ifndef COLINK_FACTORY_TEST_H
#define COLINK_FACTORY_TEST_H

typedef struct
{
    int (*init)(void);
    int (*deinit)(void);
    int8_t (*get_rssi)(char *ssid);
    int (*check_factory_enter)(void);

    void *thread;
    void *queue;
    void *scan_sem;

    int get_id_info;
    int enable;

    char *ssid;
    char *pwd;

    int ip_got;
    int8_t rssi;
    int8_t rssi_thd;
    int conn_time_count;
} COLINK_FACTORY_TEST_DRIVER_ADAPTER;

COLINK_FACTORY_TEST_DRIVER_ADAPTER* get_colink_factory_test_handle(void);

#endif


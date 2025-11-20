#ifndef COLINK_FACTORY_TEST_H
#define COLINK_FACTORY_TEST_H

enum {
    COLINK_MDEV_TEST_NULL           = 0,
    COLINK_MDEV_TEST1               = 1UL << (0),
    COLINK_MDEV_TEST1_RSSI_LOW      = 1UL << (1),
    COLINK_MDEV_TEST2               = 1UL << (2),
    COLINK_MDEV_TEST2_RSSI_LOW      = 1UL << (3),
};

struct mdev_config_t {
    uint8_t process1_finished;
    uint8_t age_test_en;
    uint32_t age_test_timer;
};

typedef struct
{
    int (*init)(void);
    int (*deinit)(void);
    int (*waterlamp_init)(void);
    int (*waterlamp_deinit)(void);
    int (*check_factory_enter)(void);
    int (*check_mdev_enter)(void);

    void *thread;
    void *waterlamp_thread;
    void *queue;
    void *scan_sem;

    int get_id_info;
    int enable;
    int normal_mode;
    int waterlamp_enable;
    int bl0937_verify;

    char *ssid;
    char *pwd;

    int ip_got;
    char ip_str[20];
    int8_t rssi;
    int8_t rssi_thd;
    int conn_time_count;
} COLINK_FACTORY_TEST_DRIVER_ADAPTER;

COLINK_FACTORY_TEST_DRIVER_ADAPTER* get_colink_factory_test_handle(void);

#endif


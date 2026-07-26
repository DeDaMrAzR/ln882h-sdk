/**
 * @file onenet.h
 * @brief OneNET MQTTS 接入与物模型(OneJSON)接口 —— 基于 mqtt_client(coreMQTT+mbedTLS)。
 *
 * 替代已弃用的 OneNET SDK 的 aiot_tm_api/tm_mqtt/tm_data/tm_onejson 一整套。
 * 设计目标：保持与平台生成的物模型用户代码(tm_user.c)兼容，故保留 tm_data_* /
 * tm_post_property / tm_prop_list 等符号；MQTT 通道复用工程已验证的 mqtt_client。
 *
 * 数据流：
 *   onenet_start() -> 填充 mqtt_client_cfg_t(OneNet 鉴权) -> creat_mqtt_task()
 *   上行: tm_post_property(data) -> OneJSON -> __mqtt_cli_publish(.../property/post)
 *   下行: mqtt_client 收到消息 -> 内部按 topic 分发(property/set/get/service)
 */
#ifndef __ONENET_H__
#define __ONENET_H__

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include "onenet_token.h"

#ifdef __cplusplus
extern "C" {
#endif

/*===========================================================================*/
/* 兼容性类型(对齐 OneNET SDK data_types.h，便于 tm_user.c 复用)              */
/*===========================================================================*/
typedef bool    boolean;
typedef float   float32_t;
typedef double  float64_t;

#ifndef NULL
#define NULL ((void *)0)
#endif

/*===========================================================================*/
/* 物模型属性/服务表机制                                                      */
/*===========================================================================*/
/** 属性读取回调：把当前属性值写入 res(由 tm_data_set_* 填充)。返回 0 成功。 */
typedef int32_t (*tm_prop_read_cb)(void *res);
/** 属性写入回调：从 res 解析下发值(用 tm_data_get_*)并执行控制。返回 0 成功。 */
typedef int32_t (*tm_prop_write_cb)(void *res);
/** 服务调用回调：in 为入参，out 为出参(需填充)。返回 0 成功。 */
typedef int32_t (*tm_svc_invoke_cb)(void *in, void *out);

struct tm_prop_tbl_t {
    const char     *name;            /**< 属性标识 */
    tm_prop_read_cb  tm_prop_rd_cb;  /**< 读回调(可为 NULL) */
    tm_prop_write_cb tm_prop_wr_cb;  /**< 写回调(可为 NULL) */
};

struct tm_svc_tbl_t {
    const char      *name;           /**< 服务标识 */
    tm_svc_invoke_cb tm_svc_cb;      /**< 调用回调 */
};

/* 属性/服务表注册宏(与 SDK 自动生成代码用法一致)。 */
#define TM_PROPERTY_RW(x) { #x, tm_prop_##x##_rd_cb, tm_prop_##x##_wr_cb }
#define TM_PROPERTY_RO(x) { #x, tm_prop_##x##_rd_cb, NULL }
#define TM_SERVICE(x)     { #x, tm_svc_##x##_cb }

#define ONENET_ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))

/*===========================================================================*/
/* OneNET 数据实例 API(基于 cJSON 的 OneJSON 包装)                            */
/*   - set_*: 把值以 {"name":{"value":v[,"time":ts]}} 形式写入 data          */
/*   - get_*: 从下发数据节点(可为 {"value":v} 或裸值)取出值                  */
/*   - struct_*: 结构体成员(不带 value/time 包装)                            */
/*===========================================================================*/
void   *tm_data_create(void);
void   *tm_data_struct_create(void);
void   *tm_data_array_create(uint32_t size);
void    tm_data_delete(void *data);

int32_t tm_data_set_bool  (void *data, const char *name, boolean val,  uint64_t ts);
int32_t tm_data_set_int32 (void *data, const char *name, int32_t val,  uint64_t ts);
int32_t tm_data_set_float (void *data, const char *name, float32_t val,uint64_t ts);
int32_t tm_data_set_double(void *data, const char *name, float64_t val,uint64_t ts);
int32_t tm_data_set_string(void *data, const char *name, const char *val, uint64_t ts);
int32_t tm_data_set_enum  (void *data, const char *name, int32_t val,  uint64_t ts);
int32_t tm_data_set_struct(void *data, const char *name, void *val,    uint64_t ts);

int32_t tm_data_get_bool   (void *data, boolean  *val);
int32_t tm_data_get_int32  (void *data, int32_t  *val);
int32_t tm_data_get_float  (void *data, float32_t *val);
int32_t tm_data_get_double (void *data, float64_t *val);
int32_t tm_data_get_string (void *data, char    **val);
int32_t tm_data_get_enum   (void *data, int32_t  *val);

int32_t tm_data_struct_set_bool  (void *structure, const char *name, boolean val);
int32_t tm_data_struct_set_int32 (void *structure, const char *name, int32_t val);
int32_t tm_data_struct_set_float (void *structure, const char *name, float32_t val);
int32_t tm_data_struct_set_string(void *structure, const char *name, const char *val);
int32_t tm_data_struct_set_data  (void *structure, const char *name, void *val);

int32_t tm_data_list_each   (void *data, int32_t (*cb)(const char *name, void *node));
int32_t tm_data_array_size  (void *array);
void   *tm_data_array_get_element(void *array, uint32_t index);

/*===========================================================================*/
/* 物模型上报/连接接口                                                        */
/*===========================================================================*/
/**
 * @brief 上报设备属性(OneJSON property/post, QoS0 不阻塞等 reply)。
 * @param prop_data  由 tm_data_create/tm_data_set_* 构造的数据(调用后被释放)。
 * @param timeout_ms 预留(当前实现为非阻塞)，单位毫秒。
 * @return 0 成功，非 0 失败。
 * @note prop_data 在本函数内被释放，调用方无需(也不应)再释放。
 */
int32_t tm_post_property(void *prop_data, uint32_t timeout_ms);

/** 上报设备事件(OneJSON event/post)。语义同 tm_post_property。 */
int32_t tm_post_event(void *event_data, uint32_t timeout_ms);

/*===========================================================================*/
/* OneNET 连接                                                                */
/*===========================================================================*/
/** 设备身份与鉴权信息。 */
typedef struct {
    const char *product_id;     /**< 产品 ID */
    const char *device_name;    /**< 设备名称 */
    const char *access_key;     /**< AccessKey(Base64) */
    uint32_t    expire_time;    /**< Token 过期时间(Unix 秒) */
    onenet_sig_method_t sig_method;  /**< 签名算法:SHA1/SHA256 */
} onenet_devinfo_t;

/**
 * @brief 启动 OneNET 接入：生成 Token、配置 mqtt_client 并创建 MQTT 任务。
 *
 *        内部会把下行(property/set/get)分发到 tm_prop_list/tm_svc_list 对应回调。
 *        调用前请确保 tm_prop_list/tm_svc_list(由用户物模型代码定义)已就绪。
 * @param info 设备身份信息。
 * @retval 0 成功(任务已创建，连接在后台进行)。
 * @retval -1 失败。
 */
int onenet_start(const onenet_devinfo_t *info);

/** OneNET 是否已连上(0/1)。 */
int onenet_is_connected(void);

#ifdef __cplusplus
}
#endif

#endif /* __ONENET_H__ */

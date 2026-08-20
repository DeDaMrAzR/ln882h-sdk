/**
 * @file onenet.c
 * @brief OneNET MQTTS 接入与物模型实现：基于 mqtt_client(coreMQTT+mbedTLS) + cJSON。
 *
 * 替代已弃用的 OneNET SDK(aiot_tm_api/tm_mqtt/tm_data/tm_onejson)。
 *  - 上行：tm_post_property/event -> OneJSON -> __mqtt_cli_publish
 *  - 下行：mqtt_client incoming 回调 -> 按 topic 分发 property/set|get、service/invoke
 *  - 鉴权：onenet_token_generate 生成 token 作为 MQTT password
 */

#include "onenet.h"
#include "onenet_token.h"
#include "mqtt_client.h"
#include "cJSON.h"

#include "socket_ota.h"       /* 云端 OTA：ota/inform → socket_ota_start */

#include "osal/osal.h"
#include "utils/debug/log.h"

#include <stdio.h>
#include <string.h>

/*===========================================================================*/
/* OneNET 平台根证书(取自 OneNET SDK tm_mqtt.c，用于 TLS 校验)。              */
/*===========================================================================*/
static const char *s_onenet_ca =
    "-----BEGIN CERTIFICATE-----\r\n"
    "MIIDOzCCAiOgAwIBAgIJAPCCNfxANtVEMA0GCSqGSIb3DQEBCwUAMDQxC"
    "zAJBgNV\r\n"
    "BAYTAkNOMQ4wDAYDVQQKDAVDTUlPVDEVMBMGA1UEAwwMT25lTkVUIE1RV"
    "FRTMB4X\r\n"
    "DTE5MDUyOTAxMDkyOFoXDTQ5MDUyMTAxMDkyOFowNDELMAkGA1UEBhMCQ"
    "04xDjAM\r\n"
    "BgNVBAoMBUNNSU9UMRUwEwYDVQQDDAxPbmVORVQgTVFUVFMwggEiMA0GC"
    "SqGSIb3\r\n"
    "DQEBAQUAA4IBDwAwggEKAoIBAQC/"
    "VvJ6lGWfy9PKdXKBdzY83OERB35AJhu+9jkx\r\n"
    "5d4SOtZScTe93Xw9TSVRKrFwu5muGgPusyAlbQnFlZoTJBZY/"
    "745MG6aeli6plpR\r\n"
    "r93G6qVN5VLoXAkvqKslLZlj6wXy70/"
    "e0GC0oMFzqSP0AY74icANk8dUFB2Q8usS\r\n"
    "UseRafNBcYfqACzF/Wa+Fu/"
    "upBGwtl7wDLYZdCm3KNjZZZstvVB5DWGnqNX9HkTl\r\n"
    "U9NBMS/7yph3XYU3mJqUZxryb8pHLVHazarNRppx1aoNroi+5/t3Fx/"
    "gEa6a5PoP\r\n"
    "ouH35DbykmzvVE67GUGpAfZZtEFE1e0E/"
    "6IB84PE00llvy3pAgMBAAGjUDBOMB0G\r\n"
    "A1UdDgQWBBTTi/"
    "q1F2iabqlS7yEoX1rbOsz5GDAfBgNVHSMEGDAWgBTTi/q1F2ia\r\n"
    "bqlS7yEoX1rbOsz5GDAMBgNVHRMEBTADAQH/"
    "MA0GCSqGSIb3DQEBCwUAA4IBAQAL\r\n"
    "aqJ2FgcKLBBHJ8VeNSuGV2cxVYH1JIaHnzL6SlE5q7MYVg+"
    "Ofbs2PRlTiWGMazC7\r\n"
    "q5RKVj9zj0z/8i3ScWrWXFmyp85ZHfuo/"
    "DeK6HcbEXJEOfPDvyMPuhVBTzuBIRJb\r\n"
    "41M27NdIVCdxP6562n6Vp0gbE8kN10q+ksw8YBoLFP0D1da7D5WnSV+"
    "nwEIP+F4a\r\n"
    "3ZX80bNt6tRj9XY0gM68mI60WXrF/"
    "qYL+NUz+D3Lw9bgDSXxpSN8JGYBR85BxBvR\r\n"
    "NNAhsJJ3yoAvbPUQ4m8J/"
    "CoVKKgcWymS1pvEHmF47pgzbbjm5bdthlIx+swdiGFa\r\n"
    "WzdhzTYwVkxBaU+xf/2w\r\n"
    "-----END CERTIFICATE-----";

/*===========================================================================*/
/* 用户物模型表(由 usr_onenet_tm_user.c 定义)。                              */
/*===========================================================================*/
extern struct tm_prop_tbl_t tm_prop_list[];
extern uint16_t             tm_prop_list_size;
extern struct tm_svc_tbl_t  tm_svc_list[];
extern uint16_t             tm_svc_list_size;

/*===========================================================================*/
/* 运行期状态                                                                 */
/*===========================================================================*/
#define ONENET_TOPIC_PREFIX_MAX  96
#define ONENET_TOPIC_MAX         160

static mqtt_client_cfg_t s_cfg;
static char              s_token[256];
static char              s_topic_prefix[ONENET_TOPIC_PREFIX_MAX]; /* "$sys/{pid}/{dev}/thing" */
static char              s_ota_prefix[ONENET_TOPIC_PREFIX_MAX];   /* "$sys/{pid}/{dev}/ota" */
static char              s_sub_topic[ONENET_TOPIC_PREFIX_MAX];    /* "{prefix}/#" */
static int32_t           s_post_id = 0x0000FFF0;

/*===========================================================================*/
/* cJSON 内存 -> OSAL 堙(与 mqtt_client 一致，规避 newlib malloc)             */
/*===========================================================================*/
static void *onenet_cjson_alloc(size_t sz)
{
    return sz ? OS_Malloc(sz) : NULL;
}
static void onenet_cjson_free(void *p)
{
    if (p) {
        OS_Free(p);
    }
}

/*===========================================================================*/
/* 物模型数据 API(基于 cJSON 的 OneJSON 包装)                                */
/*===========================================================================*/
void *tm_data_create(void)
{
    return cJSON_CreateObject();
}

void *tm_data_struct_create(void)
{
    return cJSON_CreateObject();
}

void *tm_data_array_create(uint32_t size)
{
    (void)size;
    return cJSON_CreateArray();
}

void tm_data_delete(void *data)
{
    if (data) {
        cJSON_Delete((cJSON *)data);
    }
}

/* {"name":{"value":val[,"time":ts]}} */
static int32_t set_val_ts(void *data, const char *name, cJSON *val, uint64_t ts)
{
    cJSON *obj = (cJSON *)data;
    cJSON *sub;

    if ((obj == NULL) || (name == NULL)) {
        if (val) {
            cJSON_Delete(val);
        }
        return -1;
    }

    sub = cJSON_CreateObject();
    cJSON_AddItemToObject(sub, "value", val);
    if (ts) {
        cJSON_AddNumberToObject(sub, "time", (double)ts);
    }
    cJSON_AddItemToObject(obj, name, sub);
    return 0;
}

int32_t tm_data_set_bool(void *data, const char *name, boolean val, uint64_t ts)
{
    return set_val_ts(data, name, cJSON_CreateBool(val ? 1 : 0), ts);
}
int32_t tm_data_set_int32(void *data, const char *name, int32_t val, uint64_t ts)
{
    return set_val_ts(data, name, cJSON_CreateNumber((double)val), ts);
}
int32_t tm_data_set_float(void *data, const char *name, float32_t val, uint64_t ts)
{
    return set_val_ts(data, name, cJSON_CreateNumber((double)val), ts);
}
int32_t tm_data_set_double(void *data, const char *name, float64_t val, uint64_t ts)
{
    return set_val_ts(data, name, cJSON_CreateNumber((double)val), ts);
}
int32_t tm_data_set_string(void *data, const char *name, const char *val, uint64_t ts)
{
    return set_val_ts(data, name, cJSON_CreateString(val ? val : ""), ts);
}
int32_t tm_data_set_enum(void *data, const char *name, int32_t val, uint64_t ts)
{
    return set_val_ts(data, name, cJSON_CreateNumber((double)val), ts);
}
int32_t tm_data_set_struct(void *data, const char *name, void *val, uint64_t ts)
{
    return set_val_ts(data, name, (cJSON *)val, ts);
}

/* 取出值节点：data 可为 {"value":v} 包装，也可为裸值。 */
static cJSON *value_item(cJSON *node)
{
    if (node && cJSON_IsObject(node)) {
        cJSON *v = cJSON_GetObjectItem(node, "value");
        if (v) {
            return v;
        }
    }
    return node;
}

int32_t tm_data_get_bool(void *data, boolean *val)
{
    cJSON *v = value_item((cJSON *)data);
    if ((v == NULL) || (val == NULL)) {
        return -1;
    }
    *val = cJSON_IsTrue(v) ? 1 : 0;
    return 0;
}
int32_t tm_data_get_int32(void *data, int32_t *val)
{
    cJSON *v = value_item((cJSON *)data);
    if ((v == NULL) || (val == NULL)) {
        return -1;
    }
    *val = (int32_t)v->valueint;
    return 0;
}
int32_t tm_data_get_float(void *data, float32_t *val)
{
    cJSON *v = value_item((cJSON *)data);
    if ((v == NULL) || (val == NULL)) {
        return -1;
    }
    *val = (float32_t)v->valuedouble;
    return 0;
}
int32_t tm_data_get_double(void *data, float64_t *val)
{
    cJSON *v = value_item((cJSON *)data);
    if ((v == NULL) || (val == NULL)) {
        return -1;
    }
    *val = (float64_t)v->valuedouble;
    return 0;
}
int32_t tm_data_get_string(void *data, char **val)
{
    cJSON *v = value_item((cJSON *)data);
    if ((v == NULL) || (val == NULL)) {
        return -1;
    }
    *val = v->valuestring;
    return 0;
}
int32_t tm_data_get_enum(void *data, int32_t *val)
{
    return tm_data_get_int32(data, val);
}

/* 结构体成员(不带 value/time 包装)。 */
int32_t tm_data_struct_set_bool(void *structure, const char *name, boolean val)
{
    cJSON *obj = (cJSON *)structure;
    if ((obj == NULL) || (name == NULL)) {
        return -1;
    }
    cJSON_AddBoolToObject(obj, name, val ? 1 : 0);
    return 0;
}
int32_t tm_data_struct_set_int32(void *structure, const char *name, int32_t val)
{
    cJSON *obj = (cJSON *)structure;
    if ((obj == NULL) || (name == NULL)) {
        return -1;
    }
    cJSON_AddNumberToObject(obj, name, (double)val);
    return 0;
}
int32_t tm_data_struct_set_float(void *structure, const char *name, float32_t val)
{
    cJSON *obj = (cJSON *)structure;
    if ((obj == NULL) || (name == NULL)) {
        return -1;
    }
    cJSON_AddNumberToObject(obj, name, (double)val);
    return 0;
}
int32_t tm_data_struct_set_string(void *structure, const char *name, const char *val)
{
    cJSON *obj = (cJSON *)structure;
    if ((obj == NULL) || (name == NULL)) {
        return -1;
    }
    cJSON_AddStringToObject(obj, name, val ? val : "");
    return 0;
}
int32_t tm_data_struct_set_data(void *structure, const char *name, void *val)
{
    cJSON *obj = (cJSON *)structure;
    if ((obj == NULL) || (name == NULL)) {
        return -1;
    }
    cJSON_AddItemToObject(obj, name, (cJSON *)val);
    return 0;
}

int32_t tm_data_list_each(void *data, int32_t (*cb)(const char *name, void *node))
{
    cJSON *obj = (cJSON *)data;
    cJSON *item;
    int32_t ret = 0;

    if ((obj == NULL) || (cb == NULL)) {
        return -1;
    }

    cJSON_ArrayForEach(item, obj) {
        ret = cb(item->string ? item->string : "", item);
        if (ret != 0) {
            break;
        }
    }
    return ret;
}

int32_t tm_data_array_size(void *array)
{
    return (int32_t)cJSON_GetArraySize((cJSON *)array);
}

void *tm_data_array_get_element(void *array, uint32_t index)
{
    return cJSON_GetArrayItem((cJSON *)array, (int)index);
}

/*===========================================================================*/
/* MQTT 收发                                                                  */
/*===========================================================================*/
static int32_t next_post_id(void)
{
    if (0x7FFFFFFF == ++s_post_id) {
        s_post_id = 0x0000FFF0;
    }
    return s_post_id;
}

/* 构造 OneJSON 请求并发布到 {prefix}{suffix}。params 调用后被释放。 */
static int32_t post_request(const char *suffix, void *params)
{
    char  topic[ONENET_TOPIC_MAX];
    char  idbuf[16];
    cJSON *req = cJSON_CreateObject();
    char  *str = NULL;
    int   rc = -1;

    if (req == NULL) {
        if (params) {
            cJSON_Delete((cJSON *)params);
        }
        return -1;
    }

    snprintf(idbuf, sizeof(idbuf), "%d", (int)next_post_id());
    snprintf(topic, sizeof(topic), "%s%s", s_topic_prefix, suffix);

    cJSON_AddStringToObject(req, "id", idbuf);
    cJSON_AddStringToObject(req, "version", "1.0");
    if (params) {
        cJSON_AddItemToObject(req, "params", (cJSON *)params);
    }

    str = cJSON_PrintUnformatted(req);
    if (str) {
        rc = __mqtt_cli_publish(topic, str, (int)strlen(str), 0, 0);
        OS_Free(str);
    }
    cJSON_Delete(req);
    return (rc == 0) ? 0 : -1;
}

int32_t tm_post_property(void *prop_data, uint32_t timeout_ms)
{
    (void)timeout_ms;
    return post_request("/property/post", prop_data);
}

int32_t tm_post_event(void *event_data, uint32_t timeout_ms)
{
    (void)timeout_ms;
    return post_request("/event/post", event_data);
}

/* 构造并发布回复 {"id","code","msg"[,"data"]} 到指定 topic。data 随回复一并释放。 */
static void send_reply_to(const char *topic, const char *id_str, int code, void *data)
{
    cJSON *reply = cJSON_CreateObject();
    char  *str = NULL;

    if (reply == NULL) {
        if (data) {
            cJSON_Delete((cJSON *)data);
        }
        return;
    }

    cJSON_AddStringToObject(reply, "id", id_str ? id_str : "0");
    cJSON_AddNumberToObject(reply, "code", (double)code);
    cJSON_AddStringToObject(reply, "msg", "succ");
    if (data) {
        cJSON_AddItemToObject(reply, "data", (cJSON *)data);
    }

    str = cJSON_PrintUnformatted(reply);
    if (str) {
        __mqtt_cli_publish(topic, str, (int)strlen(str), 0, 0);
        OS_Free(str);
    }
    cJSON_Delete(reply);
}

/* 构造并发布下行回复(thing 前缀 + suffix)。data 非 NULL 时随回复一并释放。 */
static void send_reply(const char *suffix, const char *id_str, int code, void *data)
{
    char topic[ONENET_TOPIC_MAX];
    snprintf(topic, sizeof(topic), "%s%s", s_topic_prefix, suffix);
    send_reply_to(topic, id_str, code, data);
}

/*===========================================================================*/
/* 下行分发                                                                   */
/*===========================================================================*/
static int32_t onenet_prop_set_one(const char *name, void *node)
{
    uint16_t i;

    for (i = 0; i < tm_prop_list_size; i++) {
        if (strcmp(name, tm_prop_list[i].name) == 0) {
            if (tm_prop_list[i].tm_prop_wr_cb) {
                return tm_prop_list[i].tm_prop_wr_cb(node);
            }
            return 0;
        }
    }
    LOG(LOG_LVL_INFO, "[onenet] set: property '%s' not registered\r\n", name);
    return 0;
}

static void onenet_handle_property_set(cJSON *params, const char *id_str)
{
    int code = 100;

    if (params && cJSON_IsObject(params)) {
        tm_data_list_each(params, onenet_prop_set_one);
        code = 200;
    }
    /* 对照 OneNET：set 回复 topic 用 property/set_reply(下划线)。 */
    send_reply("/property/set_reply", id_str, code, NULL);
}

static void onenet_handle_property_get(cJSON *params, const char *id_str)
{
    void *reply = tm_data_create();

    if (params && cJSON_IsArray(params)) {
        int n = cJSON_GetArraySize(params);
        int i;
        for (i = 0; i < n; i++) {
            cJSON     *it = cJSON_GetArrayItem(params, i);
            const char *nm = cJSON_IsString(it) ? it->valuestring : (it->string ? it->string : NULL);
            uint16_t   j;
            if (nm == NULL) {
                continue;
            }
            for (j = 0; j < tm_prop_list_size; j++) {
                if (strcmp(nm, tm_prop_list[j].name) == 0) {
                    if (tm_prop_list[j].tm_prop_rd_cb) {
                        tm_prop_list[j].tm_prop_rd_cb(reply);
                    }
                    break;
                }
            }
        }
    }
    send_reply("/property/get_reply", id_str, 200, reply);
    /* reply 已在 send_reply 内随 cJSON_Delete 释放。 */
}

static void onenet_handle_service(const char *topic, cJSON *params, const char *id_str)
{
    const char *p = strstr(topic, "/service/");
    const char *end;
    char  svc_id[32] = {0};
    char  suffix[64];
    uint16_t i;
    size_t L;

    if (p) {
        p   += strlen("/service/");
        end  = strstr(p, "/invoke");
        if (end) {
            L = (size_t)(end - p);
            if (L >= sizeof(svc_id)) {
                L = sizeof(svc_id) - 1;
            }
            memcpy(svc_id, p, L);
            svc_id[L] = '\0';
        }
    }

    for (i = 0; i < tm_svc_list_size; i++) {
        if (strcmp(svc_id, tm_svc_list[i].name) == 0) {
            void *out = tm_data_struct_create();
            if (tm_svc_list[i].tm_svc_cb) {
                tm_svc_list[i].tm_svc_cb(params, out);
            }
            snprintf(suffix, sizeof(suffix), "/service/%s/invoke_reply", svc_id);
            send_reply(suffix, id_str, 200, out);
            return;
        }
    }
    snprintf(suffix, sizeof(suffix), "/service/%s/invoke_reply", svc_id);
    send_reply(suffix, id_str, 404, NULL);
}

/* topic 是否以 suffix 结尾(精确匹配，防 "/ota/inform_reply" 误命中 "/ota/inform")。 */
static bool topic_ends_with(const char *topic, const char *suffix)
{
    size_t len  = strlen(topic);
    size_t slen = strlen(suffix);
    return (len >= slen) && (strcmp(topic + len - slen, suffix) == 0);
}

/* OTA 升级通知：{"id","version","params":["固件包URL"]} → 回 inform_reply → 下载。 */
static void onenet_handle_ota_inform(cJSON *params, const char *id_str)
{
    char  topic[ONENET_TOPIC_MAX];
    cJSON *item;

    item = (params && cJSON_IsArray(params)) ? cJSON_GetArrayItem(params, 0) : NULL;
    if ((item == NULL) || !cJSON_IsString(item) || (item->valuestring == NULL) ||
        (item->valuestring[0] == '\0')) {
        LOG(LOG_LVL_ERROR, "[onenet] ota inform: bad params\r\n");
        return;
    }

    LOG(LOG_LVL_WARN, "[onenet] ota inform: %s\r\n", item->valuestring);

    /* 回复 inform_reply(ota 前缀不带 /thing)。 */
    snprintf(topic, sizeof(topic), "%s/inform_reply", s_ota_prefix);
    send_reply_to(topic, id_str, 200, NULL);

    socket_ota_start(item->valuestring);
}

/* mqtt_client 收到消息回调。 */
static void onenet_incoming_cb(char *topic, uint16_t topic_len,
                               char *msg, uint16_t msg_len)
{
    char   tbuf[ONENET_TOPIC_MAX];
    char  *mbuf = NULL;
    cJSON *root = NULL;
    cJSON *jid  = NULL;
    cJSON *params = NULL;
    const char *id_str = "0";
    uint16_t n;

    n = (topic_len < (uint16_t)(sizeof(tbuf) - 1)) ? topic_len : (uint16_t)(sizeof(tbuf) - 1);
    memcpy(tbuf, topic, n);
    tbuf[n] = '\0';

    LOG(LOG_LVL_INFO, "[onenet] mqtt rcv topic %s\r\n", topic);
    LOG(LOG_LVL_INFO, "[onenet] mqtt rcv data %s\r\n", msg);
    if (msg_len == 0) {
        return;
    }
    mbuf = (char *)OS_Malloc((size_t)msg_len + 1);
    if (mbuf == NULL) {
        return;
    }
    memcpy(mbuf, msg, msg_len);
    mbuf[msg_len] = '\0';

    root = cJSON_Parse(mbuf);
    if (root) {
        jid = cJSON_GetObjectItem(root, "id");
        if (jid && cJSON_IsString(jid)) {
            id_str = jid->valuestring;
        }
        params = cJSON_GetObjectItem(root, "params");
    }

    if (strstr(tbuf, "/property/set")) {
        onenet_handle_property_set(params, id_str);
    } else if (strstr(tbuf, "/property/get")) {
        onenet_handle_property_get(params, id_str);
    } else if (strstr(tbuf, "/service/") && strstr(tbuf, "/invoke")) {
        onenet_handle_service(tbuf, params, id_str);
    } else if (topic_ends_with(tbuf, "/ota/inform")) {
        onenet_handle_ota_inform(params, id_str);
    } else {
        /* property/post/reply 等平台 ACK，按需在此扩展。 */
    }

    if (root) {
        cJSON_Delete(root);
    }
    OS_Free(mbuf);
}

static void onenet_connected_cb(void)
{
    char topic[ONENET_TOPIC_MAX];

    LOG(LOG_LVL_INFO, "[onenet] mqtt connected, subscribe %s\r\n", s_sub_topic);
    __mqtt_cli_subscribe(s_sub_topic, 0);

    /* OTA 升级通知(独立于 thing 前缀，需单独订阅)。 */
    snprintf(topic, sizeof(topic), "%s/inform", s_ota_prefix);
    __mqtt_cli_subscribe(topic, 0);
}

static void onenet_disconnected_cb(void)
{
    LOG(LOG_LVL_INFO, "[onenet] mqtt disconnected\r\n");
}

/*===========================================================================*/
/* 对外入口                                                                   */
/*===========================================================================*/
int onenet_is_connected(void)
{
    return s_cfg.is_connected ? 1 : 0;
}

int onenet_start(const onenet_devinfo_t *info)
{
    cJSON_Hooks hooks;

    if ((info == NULL) || (info->product_id == NULL) || (info->device_name == NULL) ||
        (info->access_key == NULL)) {
        return -1;
    }

    /* cJSON 内存走 OSAL 堙。 */
    hooks.malloc_fn = onenet_cjson_alloc;
    hooks.free_fn   = onenet_cjson_free;
    cJSON_InitHooks(&hooks);

    /* 生成登录 Token(MQTT password)。 */
    if (0 != onenet_token_generate(s_token, sizeof(s_token), info->sig_method,
                                   info->expire_time, info->product_id,
                                   info->device_name, info->access_key)) {
        LOG(LOG_LVL_ERROR, "[onenet] token generate failed\r\n");
        return -1;
    }

    /* 构造 topic 前缀与订阅 topic。 */
    snprintf(s_topic_prefix, sizeof(s_topic_prefix), "$sys/%s/%s/thing",
             info->product_id, info->device_name);
    snprintf(s_sub_topic, sizeof(s_sub_topic), "%s/#", s_topic_prefix);
    snprintf(s_ota_prefix, sizeof(s_ota_prefix), "$sys/%s/%s/ota",
             info->product_id, info->device_name);

    /* 填充并启动 mqtt_client(端口 8883 -> mbedTLS)。 */
    memset(&s_cfg, 0, sizeof(s_cfg));
    s_cfg.hostname             = "18UjOqwFl6.mqttstls.acc.cmcconenet.cn";
    s_cfg.port                 = 8883;
    s_cfg.keepalive            = 120;
    s_cfg.client_id            = info->device_name;
    s_cfg.username             = info->product_id;
    s_cfg.password             = s_token;
    s_cfg.server_root_ca_pem   = NULL;//s_onenet_ca;
    s_cfg.client_cert_pem      = NULL;
    s_cfg.client_key_pem       = NULL;
    s_cfg.last_will_topic_name = NULL;
    s_cfg.last_will_message    = NULL;
    s_cfg.is_connected         = 0;
    s_cfg.connected_cb         = onenet_connected_cb;
    s_cfg.disconnected_cb      = onenet_disconnected_cb;
    s_cfg.incoming_pub_cb      = onenet_incoming_cb;

    LOG(LOG_LVL_INFO, "[onenet] login pid=%s dev=%s -> %s:%d\r\n",
        info->product_id, info->device_name, s_cfg.hostname, s_cfg.port);
    creat_mqtt_task(&s_cfg);
    return 0;
}

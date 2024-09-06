/**
 * @file    colink_profile.h
 * @brief   该文件展示了colink长连接上的所有函数API、结构数据、枚举和宏定义等信息
 * 
 * @author  zhuolingmin (lingmin.zhuo@itead.cc)
 * @date    2022-03-02
 * 
 * @copyright Copyright (c) 2022  深圳松诺技术有限公司
 * 
 * @par 修改日志
 * Date      |Version|Author          |Description
 * ----------|-------|----------------|--------------
 * 2022-03-02|1.0.0  |zhuolingmin     |创建
 */
#ifndef COLINK_PROFILE_H
#define COLINK_PROFILE_H

#include "colink_typedef.h"
#include "colink_gateway_profile.h"
#include "colink_error.h"
#include "colink_cjson.h"

/**
 * @defgroup ColinkDevType
 * @{
 */
#define COLINK_SINGLE     (0)    /**< 普通设备 */
#define COLINK_GATEWAY    (1)    /**< 网关设备 */
/** @} */


/**
 * @defgroup ColinkGatewayType
 * @{
 */
#define COLINK_GATEWAY_GENERAL              (0)    /**< 通用网关设备 */
#define COLINK_GATEWAY_LIGHTSMART           (1)    /**< 轻智能网关设备 */
/** @} */



/**
 * 设备信息的结构体。
 * 
 * @see ColinkDevType
 */
typedef struct
{
    char deviceid[11];           /**< 设备ID */
    char apikey[37];             /**< 设备密钥 */
    char model[33];              /**< 设备型号 */
    char chipid[50];             /**< 设备硬件唯一标识(例如芯片上的chipid，GSM模块上的IMEI) */
    char distor_domain[32];      /**< 分配服务器域名，由APP下发给设备 */
    uint16_t distor_port;        /**< 分配服务器的端口号，由APP下发给设备 */
    char version[12];            /**< 固件版本 */
    bool ssl_enable;             /**< 是否使能SSL */
    int32_t dev_type;            /**< 设备类型，参见ColinkDevType */
    uint32_t server_res_timeout; /**< 服务器响应超时 */
    bool temporary_server_enable;/**< 是否使能临时服务器进程获取distor info。当配网无法获取到distor info时（如WSS配网），需使能此字段。
                                      当此字段为true时，distor_domain和distor_port不需赋值。colink进程向临时服务索要，通过colinkRecvResetDispatchRequestCb回调传出。
                                      当此字段为false时，须填入正确的distor_domain和distor_port，colink进程才能正常运行。
                                      */
    uint8_t gateway_type;       /**< 指示网关类型，具体网关类型可查看ColinkGatewayType定义 */
    uint8_t             gateway_sub_addr_len;       /**< 子设备地址长度，若是需要开启网关功能时，该变量一定需要设置，若是无需用到子设备地址，可将该变量设置为0 */
    bool                gateway_uiid_link_mac;     /**< 用于处理子设备uiid链接mac，false:不添加uuid，true：添加uiid，                   
                                                         若是需要开启网关功能时，该变量一定需要设置；若无需将链接uiid，可将该变量设置为false */
    bool    auto_replay_errorcode;   /**< 设置colink接收到服务器下发update数据时，是否自动回复errorcode，将此参数设置为true时，colink将自动回复error 0， 若是设置false，则有应用层自行回复error状态 */
                                
    int32_t __pad[2];
}ColinkDev;

/**
 * @defgroup ColinkDevStatus
 * @{
 */
#define DEVICE_OFFLINE       (0)    /**< 设备离线 */
#define DEVICE_ONLINE        (1)    /**< 设备在线 */
#define DEVICE_UNREGISTERED  (2)    /**< 设备未注册 */
#define DEVICE_BE_DELETED    (3)    /**< 设备被删除 */
#define DEVICE_CHIPID_ERR    (4)    /**< 设备chipid错误 */
#define DEVICE_NET_ABORT     (5)    /**< 设备网络服务主动终止 */

/** @} */

#define DEVICE_EVT_TMP_SERVER_CONNECTED       (0)    /**< 设备连上临时服务器 */
#define DEVICE_EVT_CONNECT_DISPATCH_SERVER    (1)    /**< 设备连接分配服务器 */

/**
 * OTA固件信息的结构体。
 */
typedef struct
{
    char name[40];             /**< 固件名称 */
    char model[33];            /**< 模块型号 */
    char download_url[200];    /**< 下载链接 */
    char digest[65];           /**< 固件的SHA256值 */
}ColinkOtaInfo;

/**
 * @brief       键值对，通常用于发送数据时添加额外键值对
 * 
 * 
 * @author      huangweiyuan (weiyuan.huang@itead.cc)
 * @date        2023-07-06
 */
typedef struct 
{
    uint32_t key_val_num;       /**< 键值对数量 */
    char **key;                 /**< 指向“指向键名存储区域”的指针变量 */
    cjson_value **value;        /**< 指向“指向键值存储区域”的指针变量 */

}ColinkKeyValList;

/**
 * @brief       辅助信息，辅助指令识别的信息
 * 
 * 
 * @author      huangweiyuan (weiyuan.huang@itead.cc)
 * @date        2023-07-06
 */
typedef struct
{
    /**
     * @brief       用户账户信息，即 user apikey，又称 app apikey，无需使用则为 NULL。
     * 
     * @author      huangweiyuan (weiyuan.huang@itead.cc)
     * @date        2023-07-06
     */
    char *selfApikey;
    /**
     * @brief       APP、服务器以及其他终端通过长连接或局域网等方式下发给设备的指令的序列号,
     *              通常取值为时间戳，无需使用则为 NULL。
     * 
     * @author      huangweiyuan (weiyuan.huang@itead.cc)
     * @date        2023-07-06
     */
    char *sequence;
    /**
     * @brief       设备端状态更新到服务器或局域网内其他设备的指令序列号，用于标志指令的先后顺序，
     *              建议为从1开始递增的正整数。无需使用则为 0xFFFFFFFF。
     * 
     * @author      huangweiyuan (weiyuan.huang@itead.cc)
     * @date        2023-07-06
     */
    uint32_t seq;
    /**
     * @brief       设备端专用序列号，指向服务器的请求指令的序列号，通常为随机值 。
     * 
     * @author      huangweiyuan (weiyuan.huang@itead.cc)
     * @date        2023-07-06
     */
    uint32_t d_seq;
}ColinkAuxiliaryInfo;

/**
 * 设备事件回调的结构体。
 */
typedef struct
{
    /**
     * @brief 接收update字段的回调函数。
     *
     * @par 描述:
     * 当APP需要改变设备状态时，通过此回调函数获取数据。
     *
     * @param data     [IN] 收到的字符串数据，以Json格式表示。
     *
     */
    void (*colinkRecvUpdateCb)(char* data);

    /**
     * @brief 接收update字段的回调函数2，较colinkRecvUpdateCb新增参数sequence。
     *
     * @par 描述:
     * 当APP需要改变设备状态时，通过此回调函数获取数据。
     *
     * @param data      [IN] 收到的字符串数据，以Json格式表示。
     * @param sequence  [IN] 控制端的指令序列号，字符串格式。用于指示指令的唯一性和先后顺序。
     *
     * @note 与上述colinkRecvUpdateCb功能一致，二选一使用。
     */
    void (*colinkRecvUpdateWithSeqCb)(char* data, char* sequence);
    
    /**
     * @brief 接收type字段的回调函数
     *
     * @par 描述:
     * 当APP需要改变设备绑定资源位名字或者删除资源位绑定设备时，通过此回调函数获取数据。
     *
     * @param data      [IN] 收到的字符串数据，以Json格式表示。
     * @param sequence  [IN] 控制端的指令序列号，字符串格式。用于指示指令的唯一性和先后顺序。
     *
     * @note 
     * @retval 错误码
     */
    int32_t (*colinkRecvtypeWithSeqCb)(char* data, char* sequence);

    /**
     * @brief 设备状态发生改变时的回调函数。
     *
     * @par 描述:
     * 当设备状态发生改变时会产生回调函数。
     *
     * @param status   [IN] 设备状态。参见ColinkDevStatus。
     *
     * @see ColinkDevStatus
     */
    void (*colinkNotifyDevStatusCb)(int32_t status);

    /**
     * @brief 设备收到请求上报用电量的回调函数。
     *
     * @par 描述:
     * 当设备收到请求上报用电量时会产生该回调。
     *
     * @param data   [IN] json字符串。
     * @param seq    [IN] 随机数字符串，需要在调用
     * 
     */
    void (*colinkRecvPowerDataGetCmdCb)(char *data, char *seq);

    /**
     * @brief 升级通知的回调函数。
     *
     * @par 描述:
     * 当APP发出升级通知后，通过此回调函数获取升级信息。
     * 当升级完成后需要调用colinkUpgradeRes通知服务器升级完成。
     *
     * @param new_ver       [IN] 新固件的版本号。
     * @param file_list     [IN] OTA固件信息列表。
     * @param file_num      [IN] OTA固件的数量。
     * @param sequence      [IN] 唯一标识字符串，需要保存下来，
     * 在通过colinkUpgradeRes通知服务器时传入
     *
     */
    void (*colinkUpgradeRequestCb)(char *new_ver, ColinkOtaInfo file_list[], uint8_t file_num, char *sequence);
 
    /**
     * @brief 发送update字段数据的回调函数。
     *
     * @par 描述:
     * 当发送update字段数据后需要调用colinkSendUpdateCb获取服务器应答,当发送update数据超时后，colink会将超时错误码返回。
     *
     * @param error_code       [IN] 收到服务器响应的错误码。参见ColinkReqResultCode。
     * @param d_seq            [IN] 该值为设备传给服务器的随机值，服务器原数据返回。
     *
     */
    void (*colinkSendUpdateCb)(int32_t error_code, uint32_t d_seq);

    /**
     * @brief 向服务器请求UTC时间的回调函数。
     *
     * @par 描述:
     * 当设备调用colinkSendUTCRequest发送获取UTC时间后，
     * 通过此回调函数获取请求结果。
     *
     * @param error_code    [IN] 收到服务器响应的错误码。参见ColinkReqResultCode。
     * @param utc_str       [IN] UTC时间字符串。
     * 
     * @see ColinkReqResultCode
     */
    void (*colinkSendUTCRequestCb)(int32_t error_code, char utc_str[]);

    /**
     * @brief 向服务器发起查询申请的回调函数。
     * 
     * @par 描述:
     * 当设备调用colinkSendQuery发送查询请求后，
     * 通过此回调函数获取请求结果。
     * 
     * @param error_code    [IN] 收到服务器响应的错误码。参见ColinkReqResultCode。
     * @param params        [IN] 查询返回的结果。
     * 
     * @see ColinkReqResultCode
     */
    void (*colinkSendQueryCb)(int32_t error_code, char *params);

    /**
     * @brief 服务器请求重置分配服务器
     * 
     * @par 描述:
     * 当分配服务器不可用时，长连接服务器会下发该请求，请求重置分配服务器。
     * 
     * @param dispatchUrl  [IN] 新的分配服务器链接
     * @param dispatchPort [IN] 新的分配服务器端口
     * 
     * @retval 无
     */
    void (*colinkRecvResetDispatchRequestCb)(char *dispatchUrl, uint16_t dispatchPort);

    /**
     * @brief 服务器请求重置分配服务器区域
     * 
     * @par 描述:
     * 当分配服务器不可用时，长连接服务器会下发该请求，请求重置分配服务器区域。
     * 
     * @param region  [IN] 新的分配服务器区域
     * 
     * @retval 无
     */
    void (*colinkRecvResetDispatchRegionRequestCb)(char *region);

    /**
     * @brief 设备产生事件时的回调函数。
     *
     * @par 描述:
     *
     * @param event
     *
     */
    void (*colinkNotifyDevEventCb)(int32_t event);
}ColinkEvent;

/**
 * @brief 初始化colink Device。
 *
 * @par 描述:
 * 初始化colink设备信息和注册回调事件。
 *
 * @param dev_data       [IN] 设备信息结构体指针。
 * @param reg_event      [IN] 注册回调事件结构体指针。
 *
 * @retval ColinkInitErrorCode colink初始化错误码。
 * @see ColinkInitErrorCode
 */
int32_t colinkInit(ColinkDev *dev_data, ColinkEvent *reg_event);

/**
 * @brief 反初始化colink Device。
 *
 * @par 描述:
 * 反初始化colink，释放当前colink占用的资源。
 * 用于使用过程中，设备需要重新配网或者出现问题需要重新初始化colink的状况下，须先
 * 把colinkProcess进程结束，然后调用该接口释放colink占用的资源。
 *
 * @param 无。
 *
 * @retval true      反初始化成功。
 * @retval false     反初始化失败。
 */
bool colinkDeInit(void);

/**
 * @brief 获取用户ApiKey。
 *
 * @par 描述:
 * 获取服务器下发的用户ApiKey。
 *
 * @param 无。
 *
 * @retval 服务器下发的用户ApiKey。
 */
char *colinkGetUserApiKey(void);

/**
 * @brief colink事件处理。
 *
 * @par 描述:
 * 启动colink事件处理，必须在colinkInit初始化成功后调用！
 * 建议调用间隔最大25~50毫秒。若该函数长时间未被调用，则可能返回异常信息。
 * 调用该接口的任务分配栈空间建议4096字节！！！
 *
 * @param 无。
 *
 * @retval ColinkProcessErrorCode       colink进程运行错误码。
 * @see ColinkProcessErrorCode
 */
int32_t colinkProcess(void);

/**
 * @brief 发送update字段的数据。
 *
 * @par 描述:
 * 当设备状态发生改变时主动发到云平台，云平台再转发到APP同步设备状态。
 *
 * @param data          [IN] 以Json格式表示的字符串数据。
 * @retval ColinkErrorCode     colink错误码。
 * @see ColinkErrorCode
 */
int32_t colinkSendUpdate(char* data);

/**
 * @brief 发送任意原始的数据请求.自己拼包.
 *
 * @param data          [IN] Json字符串数据。
 * @retval ColinkErrorCode     colink错误码。
 * @see ColinkErrorCode
 */
int32_t colinkSend(char* data);

/**
 * @brief 发送任意原始的数据响应.自己拼包.
 *
 * @param data          [IN] Json字符串数据。
 * @retval ColinkErrorCode     colink错误码。
 * @see ColinkErrorCode
 */
int32_t colinkSendResponse(char* data);

/**
 * @brief   修改接收缓冲区大小.紧跟初始化之后调用.
 * 
 * @param[in]   size 字节大小
 * @return  ColinkErrorCode colink错误码
 * @see ColinkErrorCode
 * 
 * @author  XieWeiMing (weiming.xie@itead.cc)
 * @date    2022-05-11
 */
int32_t colinkSetRxbufSize(uint32_t size);

/**
 * @brief 修改发送队列最大发送长度
 * 
 * @param  max_num   [in]最大长度,等于0时采用默认值10      
 * 
 * 
 * @author caesar (caesar.cen@itead.cc)
 * @date 2022-07-18
 */
void serverDataQueueMaxNumSet(uint16_t max_num);

/**
 * @brief eWeLink App局域网控制引起的设备状态改变时发送Relational字段数据.
 *        该函数主要是用于NSPANEL项目上，其他项目若是不同于NSPANEL项目上的协议，不能用该函数。
 *
 * @par 描述:
 * eWeLink App局域网控制引起的设备状态改变时主动发到云平台，云平台再转发到APP同步设备状态。
 *
 * @param data          [IN] 以Json格式表示的字符串数据。
 * @param selfApikey    [IN] 局域网控制端的账户信息，字符串格式。NULL表示无此字段需求。                      
 * @param sequence      [IN] 局域网控制端的指令序列号，字符串格式。NULL表示无此字段需求。
 * @param seq           [IN] 设备端指令序列号。0xFFFFFFFF表示无此字段需求。
 *                           建议为从1开始递增的正整数。
 * @param id            [IN] 需要控制的关联设备的id
 * @note 
 *      当设备开放eWeLink局域网控制功能时，设备信息的更新须调用colinkSendUpdateByLan
 *  接口上报给云平台（指令必须包含表示设备状态更新先后顺序的 seq  字段）。其中，
 *  当更新由 eWeLink App局域网控制引起时，update指令还必须同时包含sequence和selfApikey字段，
 *  其值分别等于局域网控制请求体中的sequence和selfApikey字段值。
 *      对于相同的seq包，eWeLink App仅处理一次。
 *
 * @retval ColinkErrorCode     colink错误码。
 * @see ColinkErrorCode
 */
int32_t colinkSendRelationalByLan(char* data, char* selfApikey, char* sequence, uint32_t seq, uint32_t d_seq, char* id);

int32_t colinkSendResponseRelationalByLan(char* data, char* selfApikey, char* sequence, uint32_t seq, uint32_t d_seq, char* id);
/**
 * @brief 设备温度传感器值改变时发送update字段数据；
 *        该函数的功能和colinkSendUpdateByLan函数一样，只是该函数主要用于NsPanel项目上；其他项目可使用colinkSendUpdateByLan该函数。
 *
 * @par 描述:
 *
 * @param data          [IN] 以Json格式表示的字符串数据。
 * @param selfApikey    [IN] 局域网控制端的账户信息，字符串格式。NULL表示无此字段需求。                      
 * @param sequence      [IN] 局域网控制端的指令序列号，字符串格式。NULL表示无此字段需求。
 * @param seq           [IN] 设备端指令序列号。0xFFFFFFFF表示无此字段需求。
 *                           建议为从1开始递增的正整数。
 * @note 
 *
 * @retval ColinkErrorCode     colink错误码。
 * @see ColinkErrorCode
 */
int32_t colinkSendTemp(char* data, char* selfApikey, char* sequence, uint32_t seq, uint32_t d_seq);
/**
 * @brief 该函数和colinkSendUpdate函数功能一样，亦是发送update字段的数据；然而却可携带指定参数的发送。
 *
 * @par 描述:
 * eWeLink App局域网控制引起的设备状态改变时主动发到云平台，云平台再转发到APP同步设备状态。
 *
 * @param data          [IN] 以Json格式表示的字符串数据。
 * @param selfApikey    [IN] 局域网控制端的账户信息，字符串格式。NULL表示无此字段需求。                      
 * @param sequence      [IN] 局域网控制端的指令序列号，字符串格式。NULL表示无此字段需求。
 * @param seq           [IN] 设备端指令序列号。0xFFFFFFFF表示无此字段需求。
 *                           建议为从1开始递增的正整数。
 * @note 
 *      当设备开放eWeLink局域网控制功能时，设备信息的更新须调用colinkSendUpdateByLan
 *  接口上报给云平台（指令必须包含表示设备状态更新先后顺序的 seq  字段）。其中，
 *  当更新由 eWeLink App局域网控制引起时，update指令还必须同时包含sequence和selfApikey字段，
 *  其值分别等于局域网控制请求体中的sequence和selfApikey字段值。
 *      对于相同的seq包，eWeLink App仅处理一次。
 *
 * @retval ColinkErrorCode     colink错误码。
 * @see ColinkErrorCode
 */
int32_t colinkSendUpdateByLan(char* data, char* selfApikey, char* sequence, uint32_t seq, uint32_t d_seq);

/**
 * @brief       发送 可携带附加信息的 update 指令接口

 * @param[in]   auxi_info       辅助信息，辅助指令识别的信息。参考 colinkSendUpdateByLan 接口，
 *                              当设备开放 eWeLink 局域网控制功能时，若通过本接口更新设备信息，则指令中必须携带 seq 字段，
 *                              以指示设备状态更新的先后顺序，注意，对于相同的 seq ，eWeLink App 仅会处理一次。另外，
 *                              若设备状态是因局域网控制而引起更新的，则上报的 update 指令中还必须同时包含 sequence 和
 *                              selfApikey 字段，且其值分别等于局域网控制请求体中的 sequence 和 selfApikey。                 
 * @param[in]   param_data      params 字段数据
 * @param[in]   other_data      附加信息，附加于 update 同级，而非附加于 params 字段内
 * @return      colink 错误码 
 * 
 * @author      huangweiyuan (weiyuan.huang@itead.cc)
 * @date        2023-07-06
 */
int32_t colinkSendUpdateWithOtherData(ColinkAuxiliaryInfo *auxi_info, char *param_data, ColinkKeyValList *other_data);

/**
 * @brief 获取设备的状态。
 *
 * @par 描述:
 * 获取设备的离线上线状态，开发者通过返回值作相应处理。
 *
 * @param 无。
 *
 * @retval ColinkDevStatus  设备状态。
 * 
 * @see ColinkDevStatus
 */
int32_t colinkGetDevStatus(void); 

/**
 * @brief 发送用电量的数据。
 *
 * @par 描述:
 * 当设备收到获取用电量请求时，需要调用此函数将用电量上报给服务器。
 *
 * @param data   [IN] 以Json格式表示的字符串数据。
 *
 * @retval ColinkErrorCode    colink错误码。
 * @see ColinkErrorCode
 */
int32_t colinkResponsePowerData(char *data, char *seq);

/**
 * @brief 响应升级的结果。
 *
 * @par 描述:
 * 当收到升级通知后（即colinkUpgradeRequestCb），
 * 升级完成需要调用此接口来响应服务器是否升级成功的结果。
 *
 * @param error_code   [IN] 响应错误码值。参考ColinkOtaResCode。
 *
 * @retval ColinkErrorCode     colink错误码。
 * 
 * @see ColinkOtaResCode
 * @see ColinkErrorCode
 */
int32_t colinkUpgradeRes(int32_t error_code, char *seqeuence);

/**
 * @brief 向服务器发送获取UTC时间请求。
 *
 * @par 描述:
 * 当设备需要同步服务器UTC时间时，调用此接口发送请求，
 * 发送请求成功后通过colinkSendUTCRequestCb获取请求结果。
 *
 * @param error_code   [IN] 响应错误码值。参考ColinkOtaResCode。
 *
 * @retval ColinkErrorCode     colink错误码。
 * 
 * @see ColinkOtaResCode
 * @see ColinkErrorCode
 */
int32_t colinkSendUTCRequest(void);

/**
 * @brief 发送query字段的数据。
 *
 * @par 描述:
 * 当设备需要查询定时器等信息时，向服务器发送查询请求。
 *
 * @param params   [IN] 以Json格式表示的字符串数据。
 *
 * @retval ColinkErrorCode     colink错误码。
 * 
 * @see ColinkErrorCode
 */
int32_t colinkSendQuery(char *params);

/**
 * @brief 获取colink版本号。
 *
 * @par 描述:
 * 获取colink版本号。
 *
 * @param 无。
 *
 * @retval 非NULL     成功获取colink版本。
 * @retval NULL       获取版本失败。
 */
const char *colinkGetVersion(void);
/**
 * @brief 向服务器发送数据、错误码和指令序列号。
 *
 * @par 描述:
 * 当设备接收到update字段的数据后，并且无主动给服务器上报错误码时，可调用该函数向服务器
 * 回复数据、错误码和指令序列号。
 *
 * @param config          向服务器回复的数据。
 * @param code          向服务器回复的错误码。
 * @param sequence          向服务器回复的指令序列号。
 * 
 * @retval ColinkErrorCode     colink错误码。
 * @see ColinkErrorCode
 */
int32_t colinkSendUpdateWithErrorcode(cjson_value *config, int32_t code, char *sequence);

/**
 * @brief       向服务器发送数据、错误码、指令序列号，同时附加自定义字段
 * @details     当设备接收到 update 指令后，设备若无主动给服务器上报错误码时，可调用该接口向服务器
 *              回复错误码及相关信息，同时可附加自定义数字段
 * 
 * @param[in]   key_val     需附加的自定义数据，可为空
 * @param[in]   code        服务器回复的错误码
 * @param[in]   sequence    向服务器回复的指令序列号，可为空
 * @return      colink 错误码，见 ColinkErrorCode。 
 * 
 * @author      huangweiyuan (weiyuan.huang@itead.cc)
 * @date        2023-07-04
 */
int32_t colinkSendUpdateWithErrorCode2(ColinkKeyValList *key_val, int32_t code, char *sequence);

/**
 * @brief 向服务器发送错误码和指令序列号。
 *
 * @par 描述:
 * 当设备接收到update字段的数据后，并且无主动给服务器上报错误码时，可调用该函数向服务器
 * 错误码和指令序列号。
 *
 * @param code          向服务器回复的错误码。
 * @param sequence          向服务器回复的指令序列号。
 * 
 * @retval ColinkErrorCode     colink错误码。
 * @see ColinkErrorCode
 */
int32_t colinkSendErrorCode(int32_t code, char *sequence);






#endif    /* COLINK_PROFILE_H */

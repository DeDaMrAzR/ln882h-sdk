/**
 * @file socket_ota.h
 * @brief 云端触发 OTA：OneNET ota/inform 下发 URL → HTTP 下载 → OTA 分区 → 校验 → 重启。
 *
 * 参考 components/ln_at_cmd/ota/ln_at_cmd_ota.c(AT 触发版)改为云端触发：
 *  - onenet.c 收到 $sys/{pid}/{dev}/ota/inform → 解析 params[0] → socket_ota_start(url)
 *  - 流式下载落 OTA 分区(4KB 对齐)，镜像头做版本/大小预检，整包 CRC32 校验
 *  - 成功置 NVDS 升级状态并重启，由 bootloader 完成搬运
 */
#ifndef __SOCKET_OTA_H__
#define __SOCKET_OTA_H__

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 触发 OTA 下载(非阻塞，内部创建任务)。
 * @param url 固件包 http 链接(OneNET ota/inform params[0])
 * @return 0=已启动下载 <0=参数非法/已在下载中/任务创建失败
 */
int socket_ota_start(const char *url);

/** OTA 下载任务是否进行中。 */
bool socket_ota_busy(void);

#ifdef __cplusplus
}
#endif

#endif /* __SOCKET_OTA_H__ */

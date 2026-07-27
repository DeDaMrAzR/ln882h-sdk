/**
 * @file socket_clock.h
 * @brief 墙钟时间(NTP over UDP 自包含客户端)。
 *
 * 供循环/随机定时引擎判断触发时刻。倒计时是相对时长、不依赖本模块。
 * 时区默认 UTC+8(中国)，用 SOCK_TZ_OFFSET_HOURS 可改。
 */
#ifndef __SOCKET_CLOCK_H__
#define __SOCKET_CLOCK_H__

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef SOCK_TZ_OFFSET_HOURS
#define SOCK_TZ_OFFSET_HOURS  (8)   /* 中国时区 UTC+8 */
#endif

/** 启动后台同步任务(拿到 IP 后首次 NTP，之后周期重同步)。 */
void socket_clock_init(void);

/** 1=已与 NTP 服务器同步过。 */
int  socket_clock_synced(void);

/**
 * @brief 当前本地时间(Unix 秒，已含时区偏移)。
 * @return 未同步返回 0；已同步返回秒。
 */
uint32_t socket_clock_now(void);

/** 当前星期(1=周一..7=周日)，未同步返回 0。 */
uint8_t socket_clock_weekday(void);

/** 当前"日内分钟数"(0~1439)，未同步返回 0xFFFF。 */
uint16_t socket_clock_minutes_of_day(void);

#ifdef __cplusplus
}
#endif

#endif /* __SOCKET_CLOCK_H__ */

/**
 * @file socket_energy.c
 * @brief 电量累计 专用存储模型实现：append-only 磨损均衡日志。
 *
 * 存储区：USER 分区首个 4KB 扇区(USER_SPACE_OFFSET)。
 * 记录：8 字节/条，[energy_wh:4 LE][seq:2 LE][magic:1=0xA5][crc8:1(覆盖前7字节)]。
 *   - 写：从 next_slot 顺序追加，仅 program 不擦除；扇区满或目标槽非空(脏)才擦除一次。
 *   - 读：从扇区末尾向前扫，取首条有效记录(magic+crc 通过)为最新。
 *   - 掉电：至多丢最后一条增量(≤ 周期内累计量)。
 * 单扇区 4096/8 = 512 条 → 每 512 次落盘才 1 次擦除。
 */

#include "socket_energy.h"
#include "flash_partition_table.h"
#include "hal/hal_flash.h"

#include "osal/osal.h"
#include "utils/debug/log.h"

#include <string.h>

#define ENERGY_FLASH_OFFSET    (USER_SPACE_OFFSET)        /* USER 分区起始 */
#define ENERGY_FLASH_SIZE      (4u * 1024u)               /* 1 个 4KB 扇区 */
#define ENERGY_REC_SZ          (8u)
#define ENERGY_REC_MAX         (ENERGY_FLASH_SIZE / ENERGY_REC_SZ)  /* 512 */

#define REC_MAGIC              (0xA5u)
#define WH_PER_KWH             (1000u)
#define WMS_PER_WH             (3600000u)                 /* 1 Wh = 3.6e6 W·ms */

/* 落盘门控：变化量≥DELTA 或 距上次落盘≥PERIOD，取先到者(仅在电量增加时写)。 */
#define ENERGY_FLUSH_DELTA_WH  (10u)
#define ENERGY_FLUSH_PERIOD_MS (5u * 60u * 1000u)

/* 记录字节布局 */
#define OFF_ENERGY  0
#define OFF_SEQ     4
#define OFF_MAGIC   6
#define OFF_CRC     7

static uint32_t s_energy_wh       = 0;   /* 累计电量(Wh) */
static uint32_t s_frac_wms        = 0;   /* Wh 以下的 W·ms 小数部分(< 3.6e6) */
static uint32_t s_last_acc_ms     = 0;
static uint32_t s_next_slot       = 0;   /* 下一条记录写入位置 */
static uint16_t s_seq             = 0;
static uint32_t s_last_flushed_wh = 0;
static uint32_t s_last_flush_ms   = 0;

/*===========================================================================*/
static uint8_t crc8(const uint8_t *p, uint32_t n)
{
    uint8_t crc = 0xFFu;
    uint32_t i;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        int b;
        for (b = 0; b < 8; b++) {
            crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0x31u) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static bool rec_is_valid(const uint8_t *buf)
{
    return (buf[OFF_MAGIC] == REC_MAGIC) && (crc8(buf, ENERGY_REC_SZ - 1u) == buf[OFF_CRC]);
}

static bool slot_is_empty(uint32_t slot)
{
    uint8_t buf[ENERGY_REC_SZ];
    uint32_t i;
    hal_flash_read(ENERGY_FLASH_OFFSET + slot * ENERGY_REC_SZ, ENERGY_REC_SZ, buf);
    for (i = 0; i < ENERGY_REC_SZ; i++) {
        if (buf[i] != 0xFFu) {
            return false;
        }
    }
    return true;
}

static void write_record(uint32_t wh)
{
    uint8_t buf[ENERGY_REC_SZ];
    uint16_t seq = s_seq++;

    buf[OFF_ENERGY]     = (uint8_t)(wh & 0xFFu);
    buf[OFF_ENERGY + 1] = (uint8_t)((wh >> 8) & 0xFFu);
    buf[OFF_ENERGY + 2] = (uint8_t)((wh >> 16) & 0xFFu);
    buf[OFF_ENERGY + 3] = (uint8_t)((wh >> 24) & 0xFFu);
    buf[OFF_SEQ]        = (uint8_t)(seq & 0xFFu);
    buf[OFF_SEQ + 1]    = (uint8_t)((seq >> 8) & 0xFFu);
    buf[OFF_MAGIC]      = REC_MAGIC;
    buf[OFF_CRC]        = crc8(buf, ENERGY_REC_SZ - 1u);

    /* 目标槽非空(脏/满) → 擦除整扇区后从 0 重写。 */
    if ((s_next_slot >= ENERGY_REC_MAX) || !slot_is_empty(s_next_slot)) {
        hal_flash_erase(ENERGY_FLASH_OFFSET, ENERGY_FLASH_SIZE);
        s_next_slot = 0;
    }

    hal_flash_program(ENERGY_FLASH_OFFSET + s_next_slot * ENERGY_REC_SZ, ENERGY_REC_SZ, buf);
    s_next_slot++;
}

/*===========================================================================*/
void energy_init(void)
{
    int32_t i;

    s_energy_wh       = 0;
    s_frac_wms        = 0;
    s_last_acc_ms     = 0;
    s_next_slot       = 0;
    s_seq             = 0;
    s_last_flushed_wh = 0;
    s_last_flush_ms   = 0;

    /* 从扇区末尾向前扫，第一条有效记录即最新(写入顺序为 0→N)。 */
    for (i = (int32_t)ENERGY_REC_MAX - 1; i >= 0; i--) {
        uint8_t buf[ENERGY_REC_SZ];
        hal_flash_read(ENERGY_FLASH_OFFSET + (uint32_t)i * ENERGY_REC_SZ, ENERGY_REC_SZ, buf);
        if (rec_is_valid(buf)) {
            s_energy_wh = le32(buf + OFF_ENERGY);
            s_next_slot = (uint32_t)i + 1u;
            s_seq       = (uint16_t)(le16(buf + OFF_SEQ) + 1u);
            break;
        }
    }
    s_last_flushed_wh = s_energy_wh;

    LOG(LOG_LVL_INFO, "[energy] load: %u Wh (next_slot=%u)\r\n",
        (unsigned)s_energy_wh, (unsigned)s_next_slot);
}

void energy_acc_power(float power_w, uint32_t now_ms)
{
    uint32_t dt;

    if (power_w < 0.0f) {
        power_w = 0.0f;   /* 桩/计量不支持发电(负功率)，按 0 计 */
    }
    if (s_last_acc_ms == 0u) {
        s_last_acc_ms = now_ms;
        return;
    }
    dt = now_ms - s_last_acc_ms;
    s_last_acc_ms = now_ms;
    if (dt > 1000u) {
        dt = 1000u;       /* 任务卡顿时限幅，避免单次尖峰溢出 */
    }

    /* W·ms 累加，满 3.6e6 进位为 1 Wh。 */
    s_frac_wms += (uint32_t)(power_w * (float)dt);
    while (s_frac_wms >= WMS_PER_WH) {
        s_frac_wms -= WMS_PER_WH;
        s_energy_wh++;
    }
}

void energy_add_wh(uint32_t wh)
{
    /* 整数 Wh 直接入账(u32 上限 ~4.29e9 Wh，设备全寿命不可达)。 */
    s_energy_wh += wh;
}

uint32_t energy_get_wh(void)
{
    return s_energy_wh;
}

float energy_get_kwh(void)
{
    return (float)s_energy_wh / (float)WH_PER_KWH;
}

void energy_flush_tick(uint32_t now_ms)
{
    /* 仅当电量增加时才考虑落盘(空闲不写，避免无谓磨损)。 */
    if (s_energy_wh > s_last_flushed_wh) {
        uint32_t dwh = s_energy_wh - s_last_flushed_wh;
        if ((dwh >= ENERGY_FLUSH_DELTA_WH) || ((now_ms - s_last_flush_ms) >= ENERGY_FLUSH_PERIOD_MS)) {
            write_record(s_energy_wh);
            s_last_flushed_wh = s_energy_wh;
            s_last_flush_ms   = now_ms;
        }
    }
}

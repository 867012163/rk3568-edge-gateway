#ifndef __MODBUS_H
#define __MODBUS_H

#include <stdint.h>

typedef enum {
    MB_OK = 0,
    MB_ERR_LEN = -1,
    MB_ERR_ADDR = -2,
    MB_ERR_FUNC = -3,
    MB_ERR_CRC = -4,
    MB_ERR_EXCEPTION = -5,
    MB_ERR_TIMEOUT = -6,
    MB_ERR_IO = -7,
} mb_status;

uint16_t modbus_crc16(const uint8_t *data, uint16_t len);

/*
    01 03 00 00 00 0A C5 CD
    │  │  │     │     └── CRC（低字节在前：C5 CD）
    │  │  │     └────── 寄存器数量 10
    │  │  └──────────── 起始地址 0x0000
    │  └─────────────── 功能码 03（读保持寄存器）
    └────────────────── 从站地址 01
*/
int modbus_build_read(uint8_t *buf, uint8_t addr, uint8_t func, uint16_t start, uint16_t count);

int modbus_parse_read(const uint8_t *buf, int len, uint8_t addr, uint8_t func ,uint16_t *regs, int max_regs);

#endif
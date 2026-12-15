#ifndef __MODBUS_MASTER_H
#define __MODBUS_MASTER_H

#include <stdint.h>

/* 读保持寄存器(0x03)/输入寄存器(0x04)，成功返回寄存器个数，失败在 <=0 */
int modbus_master_read(int fd, uint8_t addr, uint8_t func, uint16_t start, uint16_t count, uint16_t *regs, int max_regs);

#endif
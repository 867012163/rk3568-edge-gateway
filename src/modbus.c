#include "modbus.h"

#include <stdint.h>


uint16_t modbus_crc16(const uint8_t *data, uint16_t len)
{
    uint16_t crc = 0xFFFF;

    for(uint16_t pos = 0; pos < len; pos++){
        crc ^=data[pos];
        for(int i = 0; i < 8; i++){
            if(crc & 0x0001){
                crc >>= 1;
                crc ^= 0xA001;
            } else {
                crc >>= 1;
            }
        }
    }

    return crc;
}

int modbus_build_read(uint8_t *buf, uint8_t addr,
                        uint8_t func, uint16_t start, uint16_t count)
{
    int i = 0;
    buf[i++] = addr;
    buf[i++] = func;
    buf[i++] = (uint8_t)(start >> 8); //大端 高字节在前
    buf[i++] = (uint8_t)(start & 0xFF);
    buf[i++] = (uint8_t)(count >> 8);
    buf[i++] = (uint8_t)(count &0xFF);

    uint16_t crc = modbus_crc16(buf, i);
    buf[i++] = (uint8_t)(crc & 0xFF);//低字节在前
    buf[i++] = (uint8_t)(crc >> 8);

    return i;
}

int modbus_parse_read(const uint8_t *buf, int len,
                        uint8_t addr, uint8_t func,
                        uint16_t *regs, int max_regs)
{
    if(len < 5) return MB_ERR_LEN;
    if(buf[0] != addr) return MB_ERR_ADDR;

    /* 异常响应：功能码最高位为 1 */
    if(buf[1] == (uint8_t)(func | 0x80)) {
        /* buf[2] 是异常码：01 非法功能、02 非法地址、03 非法数据、04 从站故障 */
        return MB_ERR_EXCEPTION;
    }
    if(buf[1] != func) return MB_ERR_FUNC;

    int byte_count = buf[2];
    if(byte_count % 2 != 0) return MB_ERR_LEN;
    if(len != 3 + byte_count + 2) return MB_ERR_LEN;

    uint16_t crc_calc = modbus_crc16(buf, len - 2);
    uint16_t crc_recv = (uint16_t)((buf[len - 1] << 8) | buf[len - 2]);
    if(crc_calc != crc_recv) return MB_ERR_CRC;

    int n = byte_count / 2;
    if(n > max_regs) return MB_ERR_LEN;
    for(int i = 0; i < n; i++){
        regs[i] = (uint16_t)((buf[3 + 2 * i] << 8) | buf[4 + 2 * i]);
    }
    return n; //返回寄存器个数
}
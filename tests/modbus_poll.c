#include <stdio.h>
#include <stdint.h>
#include <unistd.h>

#include "serial.h"
#include "modbus_master.h"

typedef struct {
    uint8_t addr;
    uint16_t start;
    uint16_t count;
} slave_cfg_t;

slave_cfg_t slaves[] = {
    {1,0,10},
    {2,0,10},
};

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s /dev/ttyXXX\n", argv[0]);
        return 1;
    }

    int fd = serial_open(argv[1], B115200);
    if (fd < 0) {
        perror("serial_open");
        return 1;
    }

    uint16_t regs[16];
    int n = modbus_master_read(fd, slaves[0].addr, 0x03, slaves[0].start, slaves[0].count, regs, 16);
    if (n <= 0) {
        fprintf(stderr, "modbus_master_read failed: %d\n", n);
        close(fd);
        return 1;
    }

    for (int i = 0; i < n; i++)
        printf("reg[%d] = %u\n", i, regs[i]);

    n = modbus_master_read(fd, slaves[1].addr, 0x03, slaves[1].start, slaves[1].count, regs, 16);
    if (n <= 0) {
        fprintf(stderr, "modbus_master_read failed: %d\n", n);
        close(fd);
        return 1;
    }

    for (int i = 0; i < n; i++)
        printf("reg[%d] = %u\n", i, regs[i]);

    close(fd);
    return 0;
}
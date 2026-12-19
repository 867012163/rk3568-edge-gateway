#ifndef __CONFIG_H
#define __CONFIG_H

#include <stdint.h>

#define MAX_SLAVES 8

typedef struct {
    uint8_t addr;
    uint16_t start;
    uint16_t count;
} slave_cfg_t;

typedef struct {
    char serial_dev[128];
    int tcp_port;
    int poll_interval_ms;
    slave_cfg_t slaves[MAX_SLAVES];
    int slave_count;
} gateway_cfg_t;

void config_defaults(gateway_cfg_t *cfg);
int config_load(const char *path, gateway_cfg_t *cfg);

#endif
#include "config.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

void config_defaults(gateway_cfg_t *cfg)
{
    memset(cfg,0,sizeof(*cfg));
    snprintf(cfg->serial_dev, sizeof(cfg->serial_dev), "/dev/ttyUSB0");
    cfg->tcp_port = 8888;
    cfg->poll_interval_ms = 1000;

    cfg->slave_count = 2;
    cfg->slaves[0] = (slave_cfg_t){1,0,10};
    cfg->slaves[1] = (slave_cfg_t){2,0,10};
}


//isspace 用来判断一个字符是不是空白字符 返回0不是空白字符 非0是

/* 去掉开头和结尾的空白字符 */
static char *trim(char *s)
{
    while(isspace((unsigned char)*s)) s++;
    char *end = s + strlen(s);
    while(end > s && isspace((unsigned char)end[-1])) *--end = '\0';
    return s;
}

int config_load(const char *path, gateway_cfg_t *cfg)
{
    FILE *fp = fopen(path,"r");
    if(!fp) return -1;
    
    cfg->slave_count = 0;
    char line[256];
    while(fgets(line,sizeof(line),fp)) {
        char *p = trim(line);
        if(*p == '\0' || *p == '#') continue;

        char *eq = strchr(p, '=');
        if(!eq) continue;

        *eq = '\0';
        char *key = trim(p);
        char *val = trim(eq + 1);

        if(strcmp(key, "serial_dev") == 0) {
            snprintf(cfg->serial_dev,sizeof(cfg->serial_dev),"%s",val);
        } else if(strcmp(key,"tcp_port") == 0) {
            cfg->tcp_port = atoi(val);
        } else if(strcmp(key,"poll_interval_ms") == 0) {
            cfg->poll_interval_ms = atoi(val);
        } else if(strcmp(key,"slave") == 0) {
            unsigned int addr, start, count;
            if(cfg->slave_count < MAX_SLAVES &&
                sscanf(val,"%u,%u,%u", &addr, &start, &count) == 3) {
                cfg->slaves[cfg->slave_count].addr = (uint8_t)addr;
                cfg->slaves[cfg->slave_count].start = (uint16_t)start;    
                cfg->slaves[cfg->slave_count].count = (uint16_t)count;    
                cfg->slave_count++;
            }
        }
    }

    fclose(fp);
    return 0;
}
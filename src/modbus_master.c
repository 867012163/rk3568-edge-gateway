#include "modbus_master.h"
#include "modbus.h"

#include <errno.h>
#include <string.h>
#include <sys/select.h>
#include <unistd.h>

#define MB_TIMEOUT_MS 300
#define MB_RETRY      3

static int read_exact(int fd, uint8_t *buf, int len, int timeout_ms)
{
    int got = 0;
    while(got < len){ 
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(fd,&rfds);

        struct timeval tv = {timeout_ms /1000,(timeout_ms % 1000) * 1000};
        int n = select(fd + 1,&rfds,NULL,NULL,&tv);
        if(n < 0){
            if(errno == EINTR) continue;
            return MB_ERR_IO;
        }
        if(n == 0) return MB_ERR_TIMEOUT; //超时

        ssize_t r = read(fd,buf+got,(size_t)(len - got));
        if(r < 0){
            if(errno == EINTR) continue;
            return MB_ERR_IO;
        }
        if(r == 0) return MB_ERR_IO;
        got += (int)r;
    }  
    return 0;
}

static int write_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;

    while(off < len) {
        ssize_t n = write(fd, buf + off, len - off);
        if(n < 0) {
            if(errno == EINTR) //系统调用被信号打断了
                continue;
            return MB_ERR_IO;
        }
        off += (size_t)n;
    }
    return 0;
}

/* 读保持寄存器(0x03)/输入寄存器(0x04)，成功返回寄存器个数，失败在 <=0 */
int modbus_master_read(int fd, uint8_t addr, uint8_t func,
                       uint16_t start, uint16_t count,
                       uint16_t *regs, int max_regs)
{
    if(count == 0 || count > 125) return MB_ERR_LEN;

    uint8_t req[8];
    int req_len = modbus_build_read(req,addr,func,start,count);
    if(req_len <= 0) return MB_ERR_LEN;
    
    for(int attempt = 0; attempt < MB_RETRY; attempt++){
        if(write_all(fd,(const char *)req,(size_t)req_len))
            return MB_ERR_IO;

        uint8_t resp[300];
        int rc = read_exact(fd, resp, 3, MB_TIMEOUT_MS);
        if (rc == MB_ERR_IO) return MB_ERR_IO;
        if (rc != 0) continue;           /* 超时，重试 */

        int rest;
        if(resp[1] & 0x80) {
            rest = 2;               /*异常响应: 错误码 + CRC*/
        } else if(resp[1] == func && resp[2] <= 250) {
            rest = resp[2] + 2;      /*数据+CRC*/
        } else {
            continue;
        }

        rc = read_exact(fd, resp + 3, rest, MB_TIMEOUT_MS);
        if (rc == MB_ERR_IO) return MB_ERR_IO;
        if (rc != 0) continue;

        int n = modbus_parse_read(resp, 3 + rest, addr, func, regs, max_regs);
        if(n < 0) continue;
        return n;
    }
    return MB_ERR_TIMEOUT;
}
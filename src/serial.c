#include "serial.h"

#include <fcntl.h>
#include <unistd.h>
#include <termios.h> 

int serial_open(const char *dev, speed_t speed)
{
    int fd = open(dev, O_RDWR | O_NOCTTY | O_CLOEXEC);
    if(fd < 0)
        return -1;

    //读出串口当前配置存到tio里
    struct termios tio;
    if (tcgetattr(fd, &tio) < 0) {
        close(fd);
        return -1;
    }

    /* raw 模式：不做行缓冲、不回显、不解析特殊字符 */
    cfmakeraw(&tio);
    cfsetispeed(&tio, speed);
    cfsetospeed(&tio, speed);

    /*  x |= M;      // 置位（打开）
        x &= ~M;     // 清位（关闭）
        x &  M;      // 测试*/
    /* 8N1：8 数据位、无校验、1 停止位 */
    tio.c_cflag |= (CLOCAL | CREAD);
    tio.c_cflag &= ~CSTOPB; //1 个停止位
    tio.c_cflag &= ~PARENB; //无校验
    tio.c_cflag &= ~CSIZE;  //先清掉数据位掩码
    tio.c_cflag |= CS8;     //8 数据位

    /* 阻塞读：至少 1 字节才返回 */
    tio.c_cc[VMIN] = 1;
    tio.c_cc[VTIME] = 0;

    if(tcsetattr(fd,TCSANOW,&tio) < 0) {
        close(fd);
        return -1;
    }
    
    return fd;
}

#ifndef __SERIAL_H
#define __SERIAL_H

#include <termios.h>

/*
 * 打开串口并配置为 raw 模式（8N1、无回显、无行缓冲）。
 * 返回 fd，失败返回 -1（errno 由 open/tcgetattr/tcsetattr 设置）。
 */
int serial_open(const char *dev, speed_t speed);

#endif
#include "log.h"

#include <stdarg.h>
#include <stdio.h>
#include <time.h>

void log_msg(const char *fmt, ...)
{
    char ts[32];
    time_t now = time(NULL);
    struct tm tm;
    //把时间戳拆成结构体
    localtime_r(&now, &tm);
    // 把结构体按格式写成字符串
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S",&tm);

    fprintf(stderr, "[%s] ", ts);

    //实现可变参数函数
    va_list ap;                                 //一个“参数游标”，指向可变参数列表
    va_start(ap, fmt);                          //初始化游标：从 fmt 之后的第一个参数开始
    vfprintf(stderr, fmt, ap);   //按 fmt 的格式，从 ap 里逐个取参数，输出
    va_end(ap);                                 //清理游标（必须调用）    

    fputc('\n', stderr);
    fflush(stderr);//把缓冲区里的数据立刻写出去
}

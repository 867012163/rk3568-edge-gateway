#ifndef __LOG_H
#define __LOG_H

/* 带时间戳的日志，输出到 stderr，立即刷新 */
void log_msg(const char *fmt, ...);

#endif
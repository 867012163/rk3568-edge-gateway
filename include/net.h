#ifndef __NET_H
#define __NET_H

/*
 * 创建 TCP 监听套接字：监听 0.0.0.0:port。
 * 返回 fd，失败返回 -1。
 */
int tcp_listen(int port);

#endif
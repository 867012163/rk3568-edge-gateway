#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <string.h>
#include <sys/select.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/epoll.h>
#include <fcntl.h>

#include <netinet/in.h>
#include <arpa/inet.h>

#include "log.h"
#include "net.h"
#include "serial.h"
#include "modbus_master.h"

#define BUF_SIZE 4096
#define REG_MAX  16
#define MAX_CLIENTS 16

struct client {
    int fd;
    char outbuf[4096];
    size_t out_len;   // 已装入缓冲的总长度（写位置）
    size_t out_off;   // 已经发出去的长度（读位置）
};

static struct client g_clients[MAX_CLIENTS];
static volatile sig_atomic_t g_stop = 0;

typedef struct {
    uint8_t addr;
    uint16_t start;
    uint16_t count;
} slave_cfg_t;

static const slave_cfg_t g_slaves[] = {
    {1,0,10},
    {2,0,10},
};

#define SLAVE_COUNT (sizeof(g_slaves) / sizeof(g_slaves[0]))

typedef struct {
    uint8_t addr;
    int count;
    int valid;
    uint16_t regs[REG_MAX];
} slave_data_t;

static slave_data_t g_data[SLAVE_COUNT];
static pthread_mutex_t g_data_mtx = PTHREAD_MUTEX_INITIALIZER;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

/*说明如何使用*/
static void usage(const char *prog)
{
    fprintf(stderr, "usage:%s [-s serial_dev] [-p port]\n",prog);
    fprintf(stderr, "  -s  serial device (default /dev/ttyUSB0)\n");
    fprintf(stderr, "  -p  tcp listen port (default 8888)\n");
}

static int format_snapshot(char *buf, size_t size)
{
    size_t off = 0;

    pthread_mutex_lock(&g_data_mtx);
    for(size_t i = 0; i < SLAVE_COUNT; i++){
        if(!g_data[i].valid) continue;
        for(int j = 0; j < g_data[i].count; j++){
            int w = snprintf(buf + off, size - off,"slave=%u reg=%u val=%u\n",
                             (unsigned)g_data[i].addr,
                             (unsigned)j,
                             (unsigned)g_data[i].regs[j]);
            if(w < 0 || (size_t)w >= size - off) break;
            off += (size_t)w;
        }    
    }
    pthread_mutex_unlock(&g_data_mtx);

    return (int)off;
}

static void client_remove(int epfd, int *slot)
{
    if(*slot < 0) return;

    epoll_ctl(epfd,EPOLL_CTL_DEL, *slot,NULL);
    close(*slot);
    *slot = -1;
}

static void client_queue(int epfd, struct client *c, const char *data, size_t len)
{
    if(c->fd < 0) return;

    if(c->out_off > 0 && c->out_len == c->out_off) {
        c->out_off = 0;
        c->out_len = 0;
    }

      /* 若前面有已发数据，先把剩余数据挪到开头 */
    if (c->out_off > 0) {
        size_t remaining = c->out_len - c->out_off;
        if (remaining > 0)
            memmove(c->outbuf, c->outbuf + c->out_off, remaining);
        c->out_len = remaining;
        c->out_off = 0;
    }

    if (c->out_len + len > sizeof(c->outbuf)) {
        log_msg("client buf full, drop");
        return;
    }

    memcpy(c->outbuf + c->out_len,data,len);
    c->out_len += len;

    struct epoll_event ev;
    memset(&ev,0,sizeof(ev));
    ev.events = EPOLLIN | EPOLLOUT;
    ev.data.fd = c->fd;
    epoll_ctl(epfd, EPOLL_CTL_MOD, c->fd,&ev);
}

static void client_flush(int epfd, struct client *c)
{
    while(c->out_off < c->out_len) {
        ssize_t n = write(c->fd, c->outbuf + c->out_off,c->out_len - c->out_off);
        if(n > 0) {
            c->out_off += (size_t)n;
        } else if(n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return;
        } else if(n < 0 && errno == EINTR) {
            continue;
        } else {
            client_remove(epfd, &c->fd);
            return;
        }
    }

    c->out_off = 0;
    c->out_len = 0;

    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.events = EPOLLIN;
    ev.data.fd = c->fd;
    epoll_ctl(epfd, EPOLL_CTL_MOD, c->fd, &ev);
}

static void *poll_thread(void *arg)
{
    int sfd = *(int *)arg;
    uint16_t regs[REG_MAX];

    while(!g_stop){
        for(size_t i = 0; i < SLAVE_COUNT && !g_stop; i++){
            int n = modbus_master_read(sfd,g_slaves[i].addr,0x03,g_slaves[i].start,g_slaves[i].count,regs,REG_MAX);
            pthread_mutex_lock(&g_data_mtx);
            g_data[i].addr = g_slaves[i].addr;
            g_data[i].valid = (n > 0);
            g_data[i].count = (n > 0) ? n : 0;
            if(n > 0)
                memcpy(g_data[i].regs,regs,(size_t)n * sizeof(uint16_t));
            pthread_mutex_unlock(&g_data_mtx);

            if(n <= 0)
                log_msg("slave %u poll failed: %d",(unsigned)g_slaves[i].addr,n);
        }
        sleep(1);
    }
    return NULL;
}

int main(int argc, char **argv)
{
    const char *dev = "/dev/ttyUSB0";
    int port = 8888;
    int opt;
    
    while((opt = getopt(argc,argv,"s:p:h")) != -1) {
        switch(opt) {
            case 's':
                dev = optarg;
                break;
            case 'p':
                port = atoi(optarg);
                break;
            case 'h':
                usage(argv[0]);
                return 0;
            default:
                usage(argv[0]);
                return 1;
        }

    }

    signal(SIGINT, on_signal);
    signal(SIGTERM,on_signal);
    /* 对端已关闭时 write 返回 EPIPE，而不是直接杀死进程 */
    signal(SIGPIPE,SIG_IGN);
    
    int sfd = serial_open(dev, B115200);
    if(sfd < 0) {
        log_msg("open serial %s failed: %s", dev, strerror(errno));
        return 1;
    }
    log_msg("serial %s opened",dev);

    int lfd = tcp_listen(port);
    if(lfd < 0) {
        log_msg("listen on port %d failed: %s", port, strerror(errno));
        close(sfd);
        return 1;
    }
    log_msg("listening on 0.0.0.0:%d",port);

    pthread_t poll_tid;
    if(pthread_create(&poll_tid,NULL,poll_thread,&sfd) != 0) {
        log_msg("create poll thread failed");
        close(sfd);
        close(lfd);
        return 1;
    }

    for(int i = 0; i < MAX_CLIENTS; i++)
    {
        g_clients[i].fd = -1;
    }

    int epfd = epoll_create1(0);
    if(epfd < 0) {
        log_msg("epoll_create1 failed: %s",strerror(errno));
        close(sfd);
        close(lfd);
        return 1;
    }
    struct epoll_event ev, events[MAX_CLIENTS + 1];
    memset(&ev,0,sizeof(ev));
    ev.events = EPOLLIN;
    ev.data.fd = lfd;
    if(epoll_ctl(epfd, EPOLL_CTL_ADD, lfd, &ev) < 0) {
        log_msg("epoll_ctl add lfd failed: %s",strerror(errno));
        close(epfd);
        close(sfd);
        close(lfd);
        return 1;
    }

    while(!g_stop) {
        int n = epoll_wait(epfd,events,MAX_CLIENTS + 1, 500);
        if(n < 0) {
            if(errno == EINTR) continue;
            break;
        }

        for(int i = 0; i < n; i++) {
            int fd = events[i].data.fd;

            if (fd != lfd && (events[i].events & (EPOLLERR | EPOLLHUP))) {
            for (int j = 0; j < MAX_CLIENTS; j++) {
                if (g_clients[j].fd == fd) {
                    log_msg("client hangup/error");
                    client_remove(epfd, &g_clients[j].fd);
                    break;
                }
            }
            continue;
            }

            if(fd == lfd) {
                struct sockaddr_in peer;
                socklen_t plen = sizeof(peer);

               int c = accept(lfd, (struct sockaddr *)&peer, &plen);
                if(c < 0) {
                    if(errno == EINTR) continue;
                    log_msg("accept failed: %s", strerror(errno));
                    continue;
                }

                int flags = fcntl(c, F_GETFL, 0);
                fcntl(c, F_SETFL, flags | O_NONBLOCK);
               /* 找空闲槽位 */
                int slot = -1;
                for(int i = 0; i < MAX_CLIENTS; i++) {
                    if(g_clients[i].fd < 0) {
                        slot = i;
                        break;
                    }
                }

                if(slot < 0) {
                    log_msg("too many clients, reject");
                    close(c);
                    continue;
                }

                g_clients[slot].fd = c;

                struct epoll_event cev;
                memset(&cev, 0, sizeof(cev));
                cev.events = EPOLLIN;
                cev.data.fd = c;

                if(epoll_ctl(epfd,EPOLL_CTL_ADD,c,&cev) < 0) {
                    log_msg("epoll add client failed: %s", strerror(errno));
                    close(c);
                    g_clients[slot].fd = -1;
                    continue;
                }

                log_msg("client connected: %s:%d",inet_ntoa(peer.sin_addr),ntohs(peer.sin_port));
            } else {
                int idx = -1;
                for (int j = 0; j < MAX_CLIENTS; j++) {
                    if (g_clients[j].fd == fd) {
                        idx = j;
                        break;
                    }
                }
                if (idx < 0)
                    continue;

                /* 可写事件：把发送缓冲里的数据发出去 */
                if (events[i].events & EPOLLOUT) {
                    client_flush(epfd, &g_clients[idx]);
                    if (g_clients[idx].fd < 0)
                        continue;   /* flush 出错，已经关掉了 */
                }

                if (!(events[i].events & EPOLLIN))
                    continue;

                char buf[256];
                ssize_t r = read(fd, buf, sizeof(buf));

                if (r > 0) {
                    /* 丢弃客户端发来的数据 */
                } else if (r == 0) {
                    log_msg("client disconnected");
                    client_remove(epfd, &g_clients[idx].fd);
                } else if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
                    log_msg("client read failed: %s", strerror(errno));
                    client_remove(epfd, &g_clients[idx].fd);
                }
            }
        }

        char out[BUF_SIZE];
        int len = format_snapshot(out, sizeof(out));
        if(len > 0) {
            for(int i = 0; i < MAX_CLIENTS; i++) {
                if(g_clients[i].fd < 0) continue;

                client_queue(epfd, &g_clients[i], out, len);
            }
        }
        
    }   
    
    log_msg("shutting down");
    pthread_join(poll_tid,NULL);

    for(int i = 0; i < MAX_CLIENTS; i++) {
        if(g_clients[i].fd >= 0)
            close(g_clients[i].fd);
    }
    close(epfd);
    close(sfd);
    close(lfd);

    return 0;
}
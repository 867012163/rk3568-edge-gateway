#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <string.h>
#include <sys/select.h>
#include <unistd.h>
#include <pthread.h>

#include <netinet/in.h>
#include <arpa/inet.h>

#include "log.h"
#include "net.h"
#include "serial.h"
#include "modbus_master.h"

#define BUF_SIZE 4096
#define REG_MAX  16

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

static int write_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;

    while(off < len) {
        ssize_t n = write(fd, buf + off, len - off);
        if(n < 0) {
            if(errno == EINTR) //系统调用被信号打断了
                continue;
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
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

    int cfd = -1; /*当前客户端，-1 表示没有*/
    char buf[BUF_SIZE];

    while(!g_stop) {
        fd_set rfds;

        FD_ZERO(&rfds);
        FD_SET(lfd, &rfds);

        int maxfd = lfd;
        if(cfd >= 0) {
            FD_SET(cfd, &rfds);
            if(cfd > maxfd)
                maxfd = cfd;
        }

        struct timeval tv = {0,500000}; /* 0.5秒 */
        int n = select(maxfd + 1, &rfds, NULL,NULL,&tv);
        if(n < 0) {
            if(errno == EINTR)
                continue;
            log_msg("select failed: %s", strerror(errno));
            break;
        }

        /* 1. 新连接 */
        if(FD_ISSET(lfd, &rfds)){
            struct sockaddr_in peer;
            socklen_t plen = sizeof(peer);
            int fd = accept(lfd, (struct sockaddr *)&peer,&plen);

            if(fd >= 0){
                if(cfd >= 0) {
                    log_msg("reject %s:%d: already connected",
                            inet_ntoa(peer.sin_addr),ntohs(peer.sin_port));
                    close(fd);
                } else {
                    cfd = fd;
                    log_msg("client connected: %s:%d",
                    inet_ntoa(peer.sin_addr),ntohs(peer.sin_port));
                }
            }
        }

        /* 2. 客户端断开检测（读掉客户端发来的数据，不处理） */
        if(cfd >= 0 && FD_ISSET(cfd,&rfds)){
            char tmp[256];
            ssize_t r = read(cfd,tmp,sizeof(tmp));
            if(r <= 0) {
                log_msg("client disconnected");
                close(cfd);
                cfd = -1;
            } 
        }

        /* 3. 定时把采集快照发给客户端 */
        if(cfd >= 0){
            char out[BUF_SIZE];
            int len = format_snapshot(out, sizeof(out));
            if(len > 0 && write_all(cfd, out, (size_t)len) < 0){
                log_msg("write to client failed: %s", strerror(errno));
                close(cfd);
                cfd = -1;
            }
        }
    }   
    
    log_msg("shutting down");
    pthread_join(poll_tid,NULL);
    if(cfd >= 0)
        close(cfd);
    close(sfd);
    close(lfd);

    return 0;
}
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <string.h>
#include <sys/select.h>
#include <unistd.h>

#include <netinet/in.h>
#include <arpa/inet.h>

#include "log.h"
#include "net.h"
#include "serial.h"
#include "modbus_master.h"

#define BUF_SIZE 4096
static volatile sig_atomic_t g_stop = 0;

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

    int cfd = -1; /*当前客户端，-1 表示没有*/
    char buf[BUF_SIZE];

    while(!g_stop) {
        fd_set rfds;

        FD_ZERO(&rfds);
        FD_SET(lfd, &rfds);
        FD_SET(sfd, &rfds);

        int maxfd = lfd > sfd ? lfd : sfd;
        if(cfd >= 0) {
            FD_SET(cfd, &rfds);
            if(cfd > maxfd)
                maxfd = cfd;
        }

        int n = select(maxfd + 1, &rfds, NULL,NULL,NULL);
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

        /* 2. 串口 -> TCP */
        if(FD_ISSET(sfd, &rfds)){
            ssize_t r = read(sfd,buf,sizeof(buf));

            if(r > 0){
                if(cfd >= 0 && write_all(cfd, buf, (size_t)r) < 0){
                    log_msg("write to client failed: %s",strerror(errno));
                    close(cfd);
                    cfd = -1;
                }
            } else if(r == 0) {
                log_msg("serial hangup");
            } else if(errno != EINTR) {
                log_msg("read serial failed: %s",strerror(errno));
            }
            
        }

        /* 3. TCP -> 串口 */
        if(cfd >= 0 && FD_ISSET(cfd,&rfds)){
            ssize_t r = read(cfd,buf,sizeof(buf));

            if(r > 0){
                if(write_all(sfd,buf,(size_t)r) < 0)
                {
                    log_msg("write to serial failed: %s", strerror(errno));
                    close(cfd);
                    cfd = -1;
                }
            } else if(r == 0) {
                log_msg("client disconnected");
                close(cfd);
                cfd = -1;
            } else if(errno != EINTR) {
                log_msg("read client failed: %s",strerror(errno));
                close(cfd);
                cfd = -1;
            }
        }
    }   
    
    log_msg("shutting down");
    if(cfd >= 0)
        close(cfd);
    close(sfd);
    close(lfd);

    return 0;
}
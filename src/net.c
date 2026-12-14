#include "net.h"

#include <arpa/inet.h>
#include <asm-generic/socket.h>
#include <netinet/in.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int tcp_listen(int port)
{
    int fd = socket(AF_INET,SOCK_STREAM,0);
    if(fd < 0)
        return -1;

    int on = 1;
    setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&on,sizeof(on));

    struct sockaddr_in addr;
    memset(&addr,0,sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);

    if(bind(fd,(struct sockaddr *)&addr,sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    if(listen(fd,4) < 0){
        close(fd);
        return -1;
    }

    return fd;
}
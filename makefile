CC      ?= gcc
CROSS   ?= aarch64-linux-gnu-gcc
CFLAGS  ?= -Wall -Wextra -O2 -g -Iinclude -pthread
SRCS     = src/main.c src/serial.c src/net.c src/log.c src/modbus.c src/modbus_master.c\
			src/config.c
OBJS     = $(SRCS:.c=.o)

all: gateway

gateway: $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

gateway_arm: $(SRCS)
	$(CROSS) $(CFLAGS) -static -o $@ $(SRCS)

clean:
	rm -f $(OBJS) gateway gateway_arm

.PHONY: all clean